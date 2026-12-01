#include "chimes.h"

#ifdef MATRIX_LAYOUT_21X16

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include <time.h>

namespace {
constexpr uint32_t IMPULS_DAUER_MS = 30;
constexpr gpio_num_t CHIME_GPIOS[] = {GPIO_NUM_16, GPIO_NUM_17, GPIO_NUM_18};
constexpr uint8_t PLAY_MELODY = 4;
const char *TAG = "CHIMES";
QueueHandle_t chime_queue = nullptr;
time_t last_chimed_hour = -1;

// Hilfsfunktion fuer einen kurzen, sicheren Anschlag.
void schlage_stab(gpio_num_t gpio_num) {
    gpio_set_level(gpio_num, 1);
    vTaskDelay(pdMS_TO_TICKS(IMPULS_DAUER_MS));
    gpio_set_level(gpio_num, 0);
}

void chime_task(void *) {
    uint8_t command;
    while (true) {
        if (xQueueReceive(chime_queue, &command, portMAX_DELAY) != pdTRUE) continue;
        if (command >= 1 && command <= 3) {
            schlage_stab(CHIME_GPIOS[command - 1]);
            continue;
        }
        if (command != PLAY_MELODY) continue;

        schlage_stab(CHIME_GPIOS[0]);
        vTaskDelay(pdMS_TO_TICKS(400));
        schlage_stab(CHIME_GPIOS[1]);
        vTaskDelay(pdMS_TO_TICKS(400));
        schlage_stab(CHIME_GPIOS[2]);
        vTaskDelay(pdMS_TO_TICKS(600));

        ESP_LOGI(TAG, "Spiele Melodie...");
        schlage_stab(CHIME_GPIOS[2]);
        vTaskDelay(pdMS_TO_TICKS(300));
        schlage_stab(CHIME_GPIOS[1]);
        vTaskDelay(pdMS_TO_TICKS(300));
        schlage_stab(CHIME_GPIOS[0]);
        vTaskDelay(pdMS_TO_TICKS(300));
        schlage_stab(CHIME_GPIOS[2]);
    }
}
}

esp_err_t chimes_init() {
    const uint64_t pin_mask = (1ULL << GPIO_NUM_16) | (1ULL << GPIO_NUM_17) |
                              (1ULL << GPIO_NUM_18);
    gpio_config_t io_conf = {
        .pin_bit_mask = pin_mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    esp_err_t result = gpio_config(&io_conf);
    if (result != ESP_OK) return result;
    for (gpio_num_t gpio : CHIME_GPIOS) gpio_set_level(gpio, 0);

    chime_queue = xQueueCreate(6, sizeof(uint8_t));
    if (!chime_queue) return ESP_ERR_NO_MEM;
    if (xTaskCreate(chime_task, "chime_task", 2048, nullptr, 4, nullptr) != pdPASS) {
        vQueueDelete(chime_queue);
        chime_queue = nullptr;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool chimes_available() {
    return chime_queue != nullptr;
}

bool chimes_play(uint8_t chime) {
    return chime_queue && chime >= 1 && chime <= 3 &&
           xQueueSend(chime_queue, &chime, 0) == pdTRUE;
}

void chimes_clock_tick(bool clock_active, uint8_t minute, uint8_t second) {
    if (!chime_queue || !clock_active || minute != 0 || second != 0) return;
    const time_t epoch_hour = time(nullptr) / 3600;
    if (epoch_hour == last_chimed_hour) return;
    const uint8_t command = PLAY_MELODY;
    if (xQueueSend(chime_queue, &command, 0) == pdTRUE) last_chimed_hour = epoch_hour;
}

#else

esp_err_t chimes_init() { return ESP_OK; }
bool chimes_available() { return false; }
bool chimes_play(uint8_t) { return false; }
void chimes_clock_tick(bool, uint8_t, uint8_t) {}

#endif
