#pragma once

#include "esp_err.h"
#include <stddef.h>

constexpr size_t POEM_TITLE_MAX_LENGTH = 160;
constexpr size_t POEM_TITLE_MAX_COUNT = 32;

esp_err_t poem_store_add(const char *title);
esp_err_t poem_store_load(char titles[POEM_TITLE_MAX_COUNT][POEM_TITLE_MAX_LENGTH + 1],
                          size_t &count);
