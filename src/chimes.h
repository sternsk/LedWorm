#pragma once

#include "esp_err.h"
#include <stdint.h>

constexpr uint8_t CHIME_MELODY_MAX_NOTES = 16;
struct chime_note_t {
    uint8_t chime;
    uint16_t delay_ms;
};

esp_err_t chimes_init();
bool chimes_available();
bool chimes_play(uint8_t chime);
bool chimes_set_custom_melody(const chime_note_t *notes, uint8_t count);
bool chimes_play_custom_melody();
bool chimes_custom_melody_available();
bool chimes_set_custom_hourly(bool enabled);
bool chimes_custom_hourly();
void chimes_clock_tick(bool clock_active, uint8_t minute, uint8_t second);
