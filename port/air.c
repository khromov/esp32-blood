/* Wi-Fi and Bluetooth scans. ESP-IDF's stacks do the radio; what they find goes to Blood through a queue. */
#include <string.h>
#include "air.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"

QueueHandle_t air_found;
volatile bool air_wanted;
volatile uint32_t air_state;
static volatile bool ble_ready;

static int on_adv(struct ble_gap_event *e, void *arg) {
  if (e->type != BLE_GAP_EVENT_DISC) return 0;
  struct ble_hs_adv_fields f;
  AirItem it = {.kind = 1, .rssi = e->disc.rssi};
  const uint8_t *a = e->disc.addr.val;
  it.key = a[0] | a[1] << 8 | a[2] << 16 | (uint32_t)a[3] << 24;
  if (!ble_hs_adv_parse_fields(&f, e->disc.data, e->disc.length_data) && f.name && f.name_len) {
    it.len = f.name_len < 24 ? f.name_len : 24;
    memcpy(it.name, f.name, it.len);
  } else {
    if (it.rssi < -78) return 0; /* far and nameless: not worth a row */
    it.len = snprintf(it.name, sizeof it.name, "nameless %02x%02x", a[1], a[0]);
  }
  xQueueSend(air_found, &it, 0);
  return 0;
}
static void on_sync(void) { ble_ready = true; }
static void host_task(void *arg) { nimble_port_run(); nimble_port_freertos_deinit(); }

/* Each radio stack wants some 50 to 65 KB of internal RAM. They take turns and give it back, so the synth and the
   picture keep theirs. */
static void scan_wifi(void) {
  static wifi_ap_record_t *ap;
  if (!ap) ap = heap_caps_malloc(32 * sizeof *ap, MALLOC_CAP_SPIRAM);
  wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
  wc.static_rx_buf_num = 4, wc.dynamic_rx_buf_num = 8, wc.ampdu_rx_enable = 0, wc.ampdu_tx_enable = 0; /* only scans */
  wc.nvs_enable = 0; /* no flash writes while the picture moves */
  esp_err_t e = esp_wifi_init(&wc);
  if (e != ESP_OK) { printf("air: wifi did not start (%x)\n", e); return; }
  esp_wifi_set_mode(WIFI_MODE_STA);
  uint16_t n = 32;
  const unsigned low = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if ((e = esp_wifi_start()) == ESP_OK && (e = esp_wifi_scan_start(NULL, true)) == ESP_OK) e = esp_wifi_scan_get_ap_records(&n, ap);
  esp_wifi_stop();
  esp_wifi_deinit();
  if (e != ESP_OK) n = 0;
  printf("air: %u networks (%x), internal heap %u during, %u after\n", n, e, low, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  for (int i = 0; i < n && air_wanted; i++) {
    AirItem it = {.kind = 0, .rssi = ap[i].rssi};
    it.key = ap[i].bssid[2] | ap[i].bssid[3] << 8 | ap[i].bssid[4] << 16 | (uint32_t)ap[i].bssid[5] << 24;
    it.len = strnlen((char *)ap[i].ssid, 24);
    memcpy(it.name, ap[i].ssid, it.len);
    if (!it.len) it.len = strlen(strcpy(it.name, "hidden"));
    xQueueSend(air_found, &it, pdMS_TO_TICKS(100));
    vTaskDelay(pdMS_TO_TICKS(70)); /* one at a time: each rings a bell */
  }
}

static void scan_ble(void) {
  ble_ready = false;
  if (nimble_port_init() != ESP_OK) { printf("air: bluetooth did not start\n"); return; }
  ble_hs_cfg.sync_cb = on_sync;
  nimble_port_freertos_init(host_task);
  for (int i = 0; i < 100 && !ble_ready; i++) vTaskDelay(pdMS_TO_TICKS(10));
  const unsigned low = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  struct ble_gap_disc_params p = {.itvl = 160, .window = 80, .passive = 0, .filter_duplicates = 1};
  const int e = ble_ready ? ble_gap_disc(BLE_OWN_ADDR_PUBLIC, 6000, &p, on_adv, NULL) : -1;
  for (int i = 0; i < 60 && air_wanted && !e; i++) vTaskDelay(pdMS_TO_TICKS(100));
  if (!e) ble_gap_disc_cancel();
  if (nimble_port_stop() == 0) nimble_port_deinit();
  printf("air: bluetooth scan %d, internal heap %u during, %u after\n", e, low, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

static void air_task(void *arg) {
  while (!air_wanted) vTaskDelay(pdMS_TO_TICKS(50));
  esp_err_t e = nvs_flash_init();
  if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) nvs_flash_erase(), nvs_flash_init();
  esp_event_loop_create_default();
  for (;;) {
    if (!air_wanted) { air_state = 0; vTaskDelay(pdMS_TO_TICKS(100)); continue; }
    air_state = 1;
    scan_wifi();
    if (!air_wanted) continue;
    air_state = 2;
    scan_ble();
  }
}

void air_begin(void) {
  air_found = xQueueCreate(24, sizeof(AirItem));
  xTaskCreatePinnedToCore(air_task, "air", 5120, NULL, 3, NULL, 0);
}
