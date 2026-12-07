#pragma once

#include "esp_err.h"
#include <stdint.h>

constexpr uint8_t SLEEP_SCHEDULE_MAX_ENTRIES = 8;
struct sleep_interval_t {
    uint8_t sleep_hour;
    uint8_t sleep_minute;
    uint8_t wake_hour;
    uint8_t wake_minute;
};

esp_err_t sleep_manager_start();
bool sleep_manager_set_schedule(const sleep_interval_t *entries, uint8_t count);
uint8_t sleep_manager_get_schedule(sleep_interval_t *entries, uint8_t capacity);
