#pragma once

#include "esp_err.h"
#include <stdint.h>

esp_err_t chimes_init();
bool chimes_available();
bool chimes_play(uint8_t chime);
void chimes_clock_tick(bool clock_active, uint8_t minute, uint8_t second);
