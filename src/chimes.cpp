#include "chimes.h"

#ifdef MATRIX_LAYOUT_21X16

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace {
constexpr uint32_t IMPULS_DAUER_MS = 30;
constexpr gpio_num_t CHIME_GPIOS[] = {GPIO_NUM_16, GPIO_NUM_17, GPIO_NUM_18};
QueueHandle_t chime_queue = nullptr;

// Hilfsfunktion fuer einen kurzen, sicheren Anschlag.
void schlage_stab(gpio_num_t gpio_num) {
    gpio_set_level(gpio_num, 1);
    vTaskDelay(pdMS_TO_TICKS(IMPULS_DAUER_MS));
    gpio_set_level(gpio_num, 0);
}

void chime_task(void *) {
    uint8_t chime;
    while (true) {
        if (xQueueReceive(chime_queue, &chime, portMAX_DELAY) == pdTRUE)
            schlage_stab(CHIME_GPIOS[chime - 1]);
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

#else

esp_err_t chimes_init() { return ESP_OK; }
bool chimes_available() { return false; }
bool chimes_play(uint8_t) { return false; }

#endif
