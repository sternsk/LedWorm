#include "sleep_manager.h"
#include "led_effects.h"
#include "esp_sleep.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <ctime>

namespace {
constexpr const char *TAG = "sleep_manager";
constexpr const char *NVS_NAMESPACE = "ledworm_slp";
constexpr const char *NVS_KEY = "schedule";
struct stored_schedule_t {
    uint8_t count;
    sleep_interval_t entries[SLEEP_SCHEDULE_MAX_ENTRIES];
};
stored_schedule_t schedule = {};
portMUX_TYPE schedule_mux = portMUX_INITIALIZER_UNLOCKED;

bool valid_interval(const sleep_interval_t &entry) {
    return entry.sleep_hour < 24 && entry.sleep_minute < 60 &&
           entry.wake_hour < 24 && entry.wake_minute < 60 &&
           (entry.sleep_hour != entry.wake_hour || entry.sleep_minute != entry.wake_minute);
}

bool interval_bounds(const tm &today, const sleep_interval_t &entry, int day_offset,
                     time_t &start, time_t &end) {
    tm start_tm = today;
    start_tm.tm_mday += day_offset;
    start_tm.tm_hour = entry.sleep_hour;
    start_tm.tm_min = entry.sleep_minute;
    start_tm.tm_sec = 0;
    start_tm.tm_isdst = -1;
    start = mktime(&start_tm);
    if (start == time_t(-1)) return false;

    tm end_tm = start_tm;
    end_tm.tm_hour = entry.wake_hour;
    end_tm.tm_min = entry.wake_minute;
    if (entry.wake_hour * 60 + entry.wake_minute <=
        entry.sleep_hour * 60 + entry.sleep_minute) end_tm.tm_mday += 1;
    end_tm.tm_isdst = -1;
    end = mktime(&end_tm);
    return end != time_t(-1) && end > start;
}

bool next_sleep(time_t now, time_t &wake_at) {
    tm local_now;
    if (!localtime_r(&now, &local_now)) return false;
    stored_schedule_t snapshot;
    portENTER_CRITICAL(&schedule_mux);
    snapshot = schedule;
    portEXIT_CRITICAL(&schedule_mux);

    tm today = local_now;
    today.tm_hour = today.tm_min = today.tm_sec = 0;
    today.tm_isdst = -1;
    if (mktime(&today) == time_t(-1)) return false;

    time_t earliest_start = time_t(-1);
    time_t earliest_wake = time_t(-1);
    time_t active_wake = time_t(-1);
    for (uint8_t i = 0; i < snapshot.count; ++i) {
        const auto &entry = snapshot.entries[i];
        for (int offset = -1; offset <= 2; ++offset) {
            time_t start, end;
            if (!interval_bounds(today, entry, offset, start, end)) continue;
            if (start <= now && now < end) {
                if (active_wake == time_t(-1) || end > active_wake) active_wake = end;
                continue;
            }
            if (start > now && (earliest_start == time_t(-1) || start < earliest_start)) {
                earliest_start = start;
                earliest_wake = end;
            }
        }
    }
    if (active_wake != time_t(-1)) {
        wake_at = active_wake;
        return true;
    }
    if (earliest_start == time_t(-1)) return false;
    wake_at = earliest_wake;
    return true;
}

void sleep_task(void *) {
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(15000));
        const time_t now = time(nullptr);
        if (now < 1704067200) continue; // Wait for a plausible SNTP/system clock.
        time_t wake_at;
        if (!next_sleep(now, wake_at)) continue;

        // If a sleep interval is active now, next_sleep returns its end. Otherwise,
        // wait until the next configured start without busy polling.
        tm local_now;
        if (!localtime_r(&now, &local_now)) continue;
        // Find whether any configured interval currently contains the local time.
        stored_schedule_t snapshot;
        portENTER_CRITICAL(&schedule_mux);
        snapshot = schedule;
        portEXIT_CRITICAL(&schedule_mux);
        tm today = local_now;
        today.tm_hour = today.tm_min = today.tm_sec = 0;
        today.tm_isdst = -1;
        mktime(&today);
        bool active = false;
        for (uint8_t i = 0; i < snapshot.count; ++i) {
            for (int offset = -1; offset <= 0; ++offset) {
                time_t start, end;
                if (interval_bounds(today, snapshot.entries[i], offset, start, end) &&
                    start <= now && now < end) active = true;
            }
        }
        if (!active) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        const uint64_t remaining_seconds = static_cast<uint64_t>(wake_at - now);
        if (remaining_seconds == 0) continue;
        ESP_LOGI(TAG, "Deep Sleep bis zur Aufwachzeit");
        clear_leds_for_sleep();
        ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(remaining_seconds * 1000000ULL));
        esp_deep_sleep_start();
    }
}
}

esp_err_t sleep_manager_start() {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        size_t size = sizeof(schedule);
        stored_schedule_t loaded = {};
        if (nvs_get_blob(handle, NVS_KEY, &loaded, &size) == ESP_OK &&
            size == sizeof(loaded) && loaded.count <= SLEEP_SCHEDULE_MAX_ENTRIES) {
            bool valid = true;
            for (uint8_t i = 0; i < loaded.count; ++i)
                valid = valid && valid_interval(loaded.entries[i]);
            if (valid) schedule = loaded;
        }
        nvs_close(handle);
    } else if (err != ESP_ERR_NVS_NOT_FOUND && err != ESP_ERR_NVS_INVALID_NAME) {
        return err;
    }
    return xTaskCreate(sleep_task, "sleep_task", 3072, nullptr, 6, nullptr) == pdPASS
               ? ESP_OK : ESP_ERR_NO_MEM;
}

bool sleep_manager_set_schedule(const sleep_interval_t *entries, uint8_t count) {
    if (count > SLEEP_SCHEDULE_MAX_ENTRIES || (count && !entries)) return false;
    for (uint8_t i = 0; i < count; ++i)
        if (!valid_interval(entries[i])) return false;

    stored_schedule_t updated = {};
    updated.count = count;
    for (uint8_t i = 0; i < count; ++i) updated.entries[i] = entries[i];

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return false;
    err = nvs_set_blob(handle, NVS_KEY, &updated, sizeof(updated));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if (err != ESP_OK) return false;

    portENTER_CRITICAL(&schedule_mux);
    schedule = updated;
    portEXIT_CRITICAL(&schedule_mux);
    return true;
}

uint8_t sleep_manager_get_schedule(sleep_interval_t *entries, uint8_t capacity) {
    portENTER_CRITICAL(&schedule_mux);
    const uint8_t count = schedule.count;
    const uint8_t copy_count = std::min(count, capacity);
    if (entries) for (uint8_t i = 0; i < copy_count; ++i) entries[i] = schedule.entries[i];
    portEXIT_CRITICAL(&schedule_mux);
    return count;
}
