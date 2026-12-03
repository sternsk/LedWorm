#include "poem_store.h"

#include "nvs.h"
#include <cstring>

namespace {
constexpr const char *NVS_NAMESPACE = "ledworm_poems";
constexpr const char *NVS_KEY = "titles";

struct poem_titles_blob_t {
    uint8_t count;
    char titles[POEM_TITLE_MAX_COUNT][POEM_TITLE_MAX_LENGTH + 1];
};

bool valid_title(const char *title, size_t &length) {
    if (!title) return false;
    length = strnlen(title, POEM_TITLE_MAX_LENGTH + 1);
    if (length == 0 || length > POEM_TITLE_MAX_LENGTH) return false;
    for (size_t i = 0; i < length; ++i)
        if (static_cast<unsigned char>(title[i]) < 0x20) return false;
    return true;
}
}

esp_err_t poem_store_load(char titles[POEM_TITLE_MAX_COUNT][POEM_TITLE_MAX_LENGTH + 1],
                          size_t &count) {
    count = 0;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;

    poem_titles_blob_t stored = {};
    size_t size = sizeof(stored);
    err = nvs_get_blob(handle, NVS_KEY, &stored, &size);
    nvs_close(handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    if (size != sizeof(stored) || stored.count > POEM_TITLE_MAX_COUNT)
        return ESP_ERR_INVALID_SIZE;

    for (size_t i = 0; i < stored.count; ++i) {
        if (!memchr(stored.titles[i], '\0', sizeof(stored.titles[i])))
            return ESP_ERR_INVALID_SIZE;
        memcpy(titles[i], stored.titles[i], sizeof(stored.titles[i]));
    }
    count = stored.count;
    return ESP_OK;
}

esp_err_t poem_store_add(const char *title) {
    size_t length;
    if (!valid_title(title, length)) return ESP_ERR_INVALID_ARG;

    poem_titles_blob_t stored = {};
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    size_t size = sizeof(stored);
    err = nvs_get_blob(handle, NVS_KEY, &stored, &size);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        stored = {};
        err = ESP_OK;
    } else if (err == ESP_OK && (size != sizeof(stored) || stored.count > POEM_TITLE_MAX_COUNT)) {
        err = ESP_ERR_INVALID_SIZE;
    }
    if (err != ESP_OK) {
        nvs_close(handle);
        return err;
    }

    for (size_t i = 0; i < stored.count; ++i) {
        if (!memchr(stored.titles[i], '\0', sizeof(stored.titles[i]))) {
            nvs_close(handle);
            return ESP_ERR_INVALID_SIZE;
        }
        if (strcmp(stored.titles[i], title) == 0) {
            nvs_close(handle);
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (stored.count >= POEM_TITLE_MAX_COUNT) {
        nvs_close(handle);
        return ESP_ERR_NO_MEM;
    }

    memcpy(stored.titles[stored.count], title, length);
    stored.titles[stored.count][length] = '\0';
    ++stored.count;
    err = nvs_set_blob(handle, NVS_KEY, &stored, sizeof(stored));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}
