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
constexpr gpio_num_t CHIME_GPIOS[] = {GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42};
constexpr uint8_t PLAY_DEFAULT_MELODY = 4;
constexpr uint8_t PLAY_CUSTOM_MELODY = 5;
constexpr chime_note_t DEFAULT_MELODY[] = {
    {1, 400}, {2, 400}, {3, 600}, {3, 300}, {2, 300}, {1, 300}, {3, 0}
};
const char *TAG = "CHIMES";
QueueHandle_t chime_queue = nullptr;
time_t last_chimed_hour = -1;
portMUX_TYPE melody_mux = portMUX_INITIALIZER_UNLOCKED;
chime_note_t custom_melody[CHIME_MELODY_MAX_NOTES] = {};
uint8_t custom_melody_count = 0;
bool use_custom_hourly = false;

// Hilfsfunktion fuer einen kurzen, sicheren Anschlag.
void schlage_stab(gpio_num_t gpio_num) {
    gpio_set_level(gpio_num, 1);
    vTaskDelay(pdMS_TO_TICKS(IMPULS_DAUER_MS));
    gpio_set_level(gpio_num, 0);
}

void play_notes(const chime_note_t *notes, uint8_t count) {
    ESP_LOGI(TAG, "Spiele Melodie mit %u Toenen", unsigned(count));
    for (uint8_t i = 0; i < count; ++i) {
        schlage_stab(CHIME_GPIOS[notes[i].chime - 1]);
        if (notes[i].delay_ms) vTaskDelay(pdMS_TO_TICKS(notes[i].delay_ms));
    }
}

void chime_task(void *) {
    uint8_t command;
    while (true) {
        if (xQueueReceive(chime_queue, &command, portMAX_DELAY) != pdTRUE) continue;
        if (command >= 1 && command <= 3) {
            schlage_stab(CHIME_GPIOS[command - 1]);
            continue;
        }
        if (command == PLAY_DEFAULT_MELODY) {
            play_notes(DEFAULT_MELODY, sizeof(DEFAULT_MELODY) / sizeof(DEFAULT_MELODY[0]));
        } else if (command == PLAY_CUSTOM_MELODY) {
            chime_note_t notes[CHIME_MELODY_MAX_NOTES];
            uint8_t count;
            portENTER_CRITICAL(&melody_mux);
            count = custom_melody_count;
            for (uint8_t i = 0; i < count; ++i) notes[i] = custom_melody[i];
            portEXIT_CRITICAL(&melody_mux);
            if (count) play_notes(notes, count);
        }
    }
}
}

esp_err_t chimes_init() {
    const uint64_t pin_mask = (1ULL << GPIO_NUM_40) | (1ULL << GPIO_NUM_41) |
                              (1ULL << GPIO_NUM_42);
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

bool chimes_set_custom_melody(const chime_note_t *notes, uint8_t count) {
    if (!chime_queue || !notes || count == 0 || count > CHIME_MELODY_MAX_NOTES) return false;
    for (uint8_t i = 0; i < count; ++i)
        if (notes[i].chime < 1 || notes[i].chime > 3 || notes[i].delay_ms > 5000) return false;
    portENTER_CRITICAL(&melody_mux);
    for (uint8_t i = 0; i < count; ++i) custom_melody[i] = notes[i];
    custom_melody_count = count;
    portEXIT_CRITICAL(&melody_mux);
    return true;
}

bool chimes_play_custom_melody() {
    if (!chimes_custom_melody_available()) return false;
    const uint8_t command = PLAY_CUSTOM_MELODY;
    return xQueueSend(chime_queue, &command, 0) == pdTRUE;
}

bool chimes_custom_melody_available() {
    portENTER_CRITICAL(&melody_mux);
    const bool available = custom_melody_count != 0;
    portEXIT_CRITICAL(&melody_mux);
    return available;
}

bool chimes_set_custom_hourly(bool enabled) {
    if (!chime_queue || (enabled && !chimes_custom_melody_available())) return false;
    portENTER_CRITICAL(&melody_mux);
    use_custom_hourly = enabled;
    portEXIT_CRITICAL(&melody_mux);
    return true;
}

bool chimes_custom_hourly() {
    portENTER_CRITICAL(&melody_mux);
    const bool enabled = use_custom_hourly && custom_melody_count != 0;
    portEXIT_CRITICAL(&melody_mux);
    return enabled;
}

void chimes_clock_tick(bool clock_active, uint8_t minute, uint8_t second) {
    if (!chime_queue || !clock_active || minute != 0 || second != 0) return;
    const time_t epoch_hour = time(nullptr) / 3600;
    if (epoch_hour == last_chimed_hour) return;
    const uint8_t command = chimes_custom_hourly() ? PLAY_CUSTOM_MELODY : PLAY_DEFAULT_MELODY;
    if (xQueueSend(chime_queue, &command, 0) == pdTRUE) last_chimed_hour = epoch_hour;
}

#else

esp_err_t chimes_init() { return ESP_OK; }
bool chimes_available() { return false; }
bool chimes_play(uint8_t) { return false; }
bool chimes_set_custom_melody(const chime_note_t *, uint8_t) { return false; }
bool chimes_play_custom_melody() { return false; }
bool chimes_custom_melody_available() { return false; }
bool chimes_set_custom_hourly(bool) { return false; }
bool chimes_custom_hourly() { return false; }
void chimes_clock_tick(bool, uint8_t, uint8_t) {}

#endif
