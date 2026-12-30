#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
typedef struct { char name[24]; uint32_t len, kind, key; int32_t rssi; } AirItem;
extern QueueHandle_t air_found;
extern volatile bool air_wanted;
extern volatile uint32_t air_state;
void air_begin(void);
