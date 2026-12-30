/* The C side of `extern service Hw`. Slices arrive as (wasm address, length). */
#pragma once
#include <stdint.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BLOOD_HOT IRAM_ATTR
#define STRIP_BYTES (368 * 16 * 2)
#define STRIP_COUNT 4

extern uint32_t hw_page[];
extern uint8_t hw_strips[STRIP_COUNT][STRIP_BYTES];
extern portMUX_TYPE hw_mux;

static inline __attribute__((always_inline)) uint32_t hw_reg_read(uint32_t a) { return *(volatile uint32_t *)a; }
static inline __attribute__((always_inline)) void hw_reg_write(uint32_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
static inline __attribute__((always_inline)) uint32_t hw_shared(void) { return (uint32_t)hw_page; }
static inline __attribute__((always_inline)) uint32_t hw_strip_addr(uint32_t i) { return (uint32_t)hw_strips[i & (STRIP_COUNT - 1)]; }
static inline __attribute__((always_inline)) void hw_lock(void) { portENTER_CRITICAL_SAFE(&hw_mux); }
static inline __attribute__((always_inline)) void hw_unlock(void) { portEXIT_CRITICAL_SAFE(&hw_mux); }
static inline __attribute__((always_inline)) uint32_t hw_micros(void) { return (uint32_t)esp_timer_get_time(); }
static inline void hw_delay_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }
uint32_t hw_dma_claim(void);
uint32_t hw_i2c_probe(uint32_t dev);
uint32_t hw_i2c_write(uint32_t dev, uint32_t reg, uint32_t value);
uint32_t hw_i2c_read(uint32_t dev, uint32_t reg, uint32_t out, uint32_t n);
void hw_log(uint32_t what, uint32_t n, uint32_t value);
