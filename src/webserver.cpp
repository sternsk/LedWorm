//webserver.cpp
#include "webserver.h"
#include "player_manager.h"
#include "globals.h"
#include "wifi_manager.h"
#include "led_effects.h"
#include "chimes.h"
#include "sleep_manager.h"
#include "poem_store.h"
#include "esp_wifi.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <cstdlib>
#include <cmath>
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h" // JSON Parsing
#include "nvs.h"

static const char *TAG = "WEB_SERVER";
// Quotes and backslashes can each need one additional byte in JSON.
constexpr size_t MAX_WS_FRAME_SIZE = 768;
constexpr const char *SETTINGS_NAMESPACE = "ledworm_ui";
static esp_err_t send_ws_json(httpd_req_t *req, const char *json);

static esp_err_t send_sleep_schedule(httpd_req_t *req) {
    sleep_interval_t entries[SLEEP_SCHEDULE_MAX_ENTRIES] = {};
    const uint8_t count = sleep_manager_get_schedule(entries, SLEEP_SCHEDULE_MAX_ENTRIES);
    cJSON *root = cJSON_CreateObject();
    cJSON *array = cJSON_CreateArray();
    if (!root || !array) { cJSON_Delete(root); cJSON_Delete(array); return ESP_ERR_NO_MEM; }
    cJSON_AddStringToObject(root, "type", "sleep_schedule_state");
    cJSON_AddItemToObject(root, "entries", array);
    for (uint8_t i = 0; i < count && i < SLEEP_SCHEDULE_MAX_ENTRIES; ++i) {
        cJSON *entry = cJSON_CreateObject();
        if (!entry) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
        char sleep_time[6], wake_time[6];
        snprintf(sleep_time, sizeof(sleep_time), "%02u:%02u", entries[i].sleep_hour,
                 entries[i].sleep_minute);
        snprintf(wake_time, sizeof(wake_time), "%02u:%02u", entries[i].wake_hour,
                 entries[i].wake_minute);
        cJSON_AddStringToObject(entry, "sleep", sleep_time);
        cJSON_AddStringToObject(entry, "wake", wake_time);
        cJSON_AddItemToArray(array, entry);
    }
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) return ESP_ERR_NO_MEM;
    const esp_err_t result = send_ws_json(req, json);
    cJSON_free(json);
    return result;
}

static bool parse_clock_time(const cJSON *value, uint8_t &hour, uint8_t &minute) {
    if (!cJSON_IsString(value) || strlen(value->valuestring) != 5 ||
        value->valuestring[2] != ':') return false;
    const char *text = value->valuestring;
    if (text[0] < '0' || text[0] > '9' || text[1] < '0' || text[1] > '9' ||
        text[3] < '0' || text[3] > '9' || text[4] < '0' || text[4] > '9') return false;
    hour = uint8_t((text[0] - '0') * 10 + text[1] - '0');
    minute = uint8_t((text[3] - '0') * 10 + text[4] - '0');
    return hour < 24 && minute < 60;
}

static esp_err_t save_poem_settings(bool enabled, int index) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(handle, "poem_on", enabled ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_i32(handle, "poem_idx", index);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

static esp_err_t send_poem_settings(httpd_req_t *req) {
    uint8_t enabled = 0;
    int32_t index = -1;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(SETTINGS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        nvs_get_u8(handle, "poem_on", &enabled);
        nvs_get_i32(handle, "poem_idx", &index);
        nvs_close(handle);
    } else if (err != ESP_ERR_NVS_NOT_FOUND) return err;
    char json[96];
    snprintf(json, sizeof(json), "{\"type\":\"poem_settings\",\"enabled\":%s,\"index\":%ld}",
             enabled ? "true" : "false", static_cast<long>(index));
    return send_ws_json(req, json);
}

extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[]   asm("_binary_index_html_end");

// Maximale Anzahl der HTTP-Sessions merken
static size_t max_open_sockets = 0;

static esp_err_t image_upload_handler(httpd_req_t *req) {
    constexpr size_t frame_size = MATRIX_CELL_COUNT * 3;
    if (req->content_len != frame_size) {
        char message[64];
        snprintf(message, sizeof(message), "Expected a %ux%u RGB image",
                 unsigned(MATRIX_WIDTH), unsigned(MATRIX_HEIGHT));
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, message);
    }
    uint8_t frame[frame_size];
    size_t received = 0;
    while (received < frame_size) {
        const int result = httpd_req_recv(req, reinterpret_cast<char *>(frame + received),
                                          frame_size - received);
        if (result == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (result <= 0) return ESP_FAIL;
        received += size_t(result);
    }
    if (!set_uploaded_image(frame, sizeof(frame))) return ESP_FAIL;
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, "{\"displaying\":true}");
}

static esp_err_t image_clear_handler(httpd_req_t *req) {
    clear_uploaded_image();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, "{\"displaying\":false}");
}

static esp_err_t reset_wifi_handler(httpd_req_t *req) {
    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) != ESP_OK || mode != WIFI_MODE_STA) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "WLAN-Reset ist im Offline-Spiel nicht verfuegbar");
    }
    // Require an explicit same-origin GUI request, not a cross-site form POST.
    char confirmation[8] = {};
    if (httpd_req_get_hdr_value_str(req, "X-LedWorm-Reset", confirmation,
                                   sizeof(confirmation)) != ESP_OK ||
        strcmp(confirmation, "confirm") != 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bestaetigung fehlt");
    }
    if (wifi_manager_reset() != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "WLAN konnte nicht zurueckgesetzt werden");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, "{\"reset\":true}");
}

static esp_err_t select_wifi_handler(httpd_req_t *req) {
    if (wifi_manager_select_wifi() != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                  "WLAN-Auswahl nur im Offline-Spiel verfuegbar");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, "{\"setup\":true}");
}

// Only the requesting socket receives its own authoritative player snapshot.
static esp_err_t send_player_state(httpd_req_t *req) {
    player_state_t state;
    if (!getPlayerState(httpd_req_to_sockfd(req), state)) return ESP_FAIL;
    wifi_mode_t mode;
    const bool can_reset_wifi = esp_wifi_get_mode(&mode) == ESP_OK && mode == WIFI_MODE_STA;
    char json[540];
    int length = snprintf(json, sizeof(json),
        "{\"type\":\"player_state\",\"id\":%lu,\"x\":%.3f,\"y\":%.3f,"
        "\"length\":%u,\"brightness\":%u,\"count\":%u,\"score\":%lu,"
        "\"can_reset_wifi\":%s,\"clock_enabled\":%s,\"snowflake_enabled\":%s,"
        "\"alarm_enabled\":%s,\"alarm_hour\":%u,\"alarm_minute\":%u,"
        "\"marquee_speed\":%u,\"matrix_width\":%u,\"matrix_height\":%u,"
        "\"chimes_available\":%s,\"custom_melody_available\":%s,"
        "\"custom_melody_hourly\":%s}",
        static_cast<unsigned long>(state.player_id), state.x, state.y,
        unsigned(state.length), unsigned(state.brightness), unsigned(state.active_players),
        static_cast<unsigned long>(state.score),
        can_reset_wifi ? "true" : "false", state.clock_enabled ? "true" : "false",
        state.snowflake_enabled ? "true" : "false",
        state.alarm_enabled ? "true" : "false", unsigned(state.alarm_hour),
        unsigned(state.alarm_minute), unsigned(state.marquee_speed),
        unsigned(MATRIX_WIDTH), unsigned(MATRIX_HEIGHT),
        chimes_available() ? "true" : "false",
        chimes_custom_melody_available() ? "true" : "false",
        chimes_custom_hourly() ? "true" : "false");
    if (length < 0 || size_t(length) >= sizeof(json)) return ESP_FAIL;
    httpd_ws_frame_t frame = {};
    frame.type = HTTPD_WS_TYPE_TEXT;
    frame.payload = reinterpret_cast<uint8_t *>(json);
    frame.len = length;
    return httpd_ws_send_frame(req, &frame);
}

static esp_err_t send_ws_json(httpd_req_t *req, const char *json) {
    httpd_ws_frame_t frame = {};
    frame.type = HTTPD_WS_TYPE_TEXT;
    frame.payload = reinterpret_cast<uint8_t *>(const_cast<char *>(json));
    frame.len = strlen(json);
    return httpd_ws_send_frame(req, &frame);
}

static esp_err_t send_poem_titles(httpd_req_t *req) {
    char titles[POEM_TITLE_MAX_COUNT][POEM_TITLE_MAX_LENGTH + 1] = {};
    size_t count = 0;
    if (poem_store_load(titles, count) != ESP_OK) return ESP_FAIL;
    cJSON *root = cJSON_CreateObject();
    cJSON *array = cJSON_CreateArray();
    if (!root || !array) {
        cJSON_Delete(root);
        cJSON_Delete(array);
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddStringToObject(root, "type", "poem_titles");
    cJSON_AddItemToObject(root, "titles", array);
    for (size_t i = 0; i < count; ++i) cJSON_AddItemToArray(array, cJSON_CreateString(titles[i]));
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) return ESP_ERR_NO_MEM;
    const esp_err_t result = send_ws_json(req, json);
    cJSON_free(json);
    return result;
}

// URI Handler für die Website (GET /)
static esp_err_t get_index_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    // Berechne die Dateigröße anhand der Start- und End-Zeiger
    size_t index_html_len = index_html_end - index_html_start;

    // FALSCH war: httpd_resp_send(req, index_html, HTTPD_RESP_USE_STRLEN);
    // RICHTIG: Sende die im Flash eingebettete HTML-Datei über die Zeiger
    httpd_resp_send(req, (const char *)index_html_start, index_html_len);
    
    return ESP_OK;
}

// WebSocket Handler 
static esp_err_t ws_handler(httpd_req_t *req) {
    int client_fd = httpd_req_to_sockfd(req);

    if (req->method == HTTP_GET) {
        ESP_LOGI(TAG,
                 "WebSocket-Handshake erfolgreich, fd=%d",
                 client_fd);
        return addPlayer(client_fd) ? ESP_OK : ESP_FAIL;
    }

    httpd_ws_frame_t ws_pkt;
    uint8_t *buf = NULL;
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;

    // Ersten Aufruf machen, um die Länge des Buffers zu erfahren
    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Fehler beim Abrufen der Frame-Länge");
        return ret;
    }

    if (ws_pkt.len > MAX_WS_FRAME_SIZE) {
        ESP_LOGW(TAG, "WebSocket-Frame zu gross: %u Bytes", unsigned(ws_pkt.len));
        return ESP_ERR_INVALID_SIZE;
    }
    if (ws_pkt.type != HTTPD_WS_TYPE_TEXT) return ESP_FAIL;

    if (ws_pkt.len > 0) {
        buf = (uint8_t*)calloc(1, ws_pkt.len + 1);
        if (buf == NULL) return ESP_ERR_NO_MEM;
        ws_pkt.payload = buf;
        ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Fehler beim Empfangen des Frames");
            free(buf);
            return ret;
        }

        // JSON parsen
        cJSON *root = cJSON_Parse((const char*)buf);
        if (root) {
            cJSON *type = cJSON_GetObjectItem(root, "type");
            if (cJSON_IsString(type) && strcmp(type->valuestring, "joystick") == 0) {
                // Übergabe der Joystick-Werte an die identifizierte LedWorm-Instanz
                cJSON *x_item = cJSON_GetObjectItem(root, "x");
                cJSON *y_item = cJSON_GetObjectItem(root, "y");

                if (cJSON_IsNumber(x_item) &&
                    cJSON_IsNumber(y_item)) {
                        float x = static_cast<float>(x_item->valuedouble);
                        float y = static_cast<float>(y_item->valuedouble);

                // Joystickdaten dem richtigen Spieler zuordnen
                if (!updateJoystick(client_fd, x, y)) {
                    ESP_LOGW(TAG,
                            "Kein Joystick-update für fd=%d, x: %.2f, y: %.2f",
                            client_fd, x, y);
                }
            }
                
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "value") == 0) {
                const cJSON *value = cJSON_GetObjectItemCaseSensitive(root, "value");
                if (cJSON_IsNumber(value)) updateBrightness(client_fd, value->valuedouble);
                ret = send_player_state(req);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "state") == 0) {
                ret = send_player_state(req);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "ambient_color") == 0) {
                cJSON *hex_item = cJSON_GetObjectItemCaseSensitive(root, "hex");
                
                if (cJSON_IsString(hex_item) && (hex_item->valuestring != NULL)) {
                    const char *hex = hex_item->valuestring;
                    
                    // Prüfen, ob der String das korrekte Format hat (z.B. "#2ba16a" = 7 Zeichen)
                    if (hex[0] == '#' && strlen(hex) == 7) {
                        unsigned int r, g, b;
                        // sscanf liest die Hexadezimalwerte ab Zeichenposition 1 aus
                        if (sscanf(&hex[1], "%02x%02x%02x", &r, &g, &b) == 3) {
                            ambient_r = static_cast<uint8_t>(r);
                            ambient_g = static_cast<uint8_t>(g);
                            ambient_b = static_cast<uint8_t>(b);
                            
                            ESP_LOGD("SERVER", "Hintergrundbeleuchtung geändert auf R:%u G:%u B:%u", r, g, b);
                        }
                    }
                }
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "marquee_text") == 0) {
                const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "text");
                if (!cJSON_IsString(text) || !setMarqueeText(text->valuestring)) {
                    ESP_LOGW(TAG, "Ungültiger Lauftext von fd=%d", client_fd);
                }
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "poem_settings") == 0) {
                const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
                const cJSON *index = cJSON_GetObjectItemCaseSensitive(root, "index");
                if (!cJSON_IsBool(enabled) || !cJSON_IsNumber(index) || index->valuedouble < -1 ||
                    index->valuedouble > 255 || std::floor(index->valuedouble) != index->valuedouble ||
                    save_poem_settings(cJSON_IsTrue(enabled), index->valueint) != ESP_OK)
                    ESP_LOGW(TAG, "Ungueltige Weihnachtsgedichteinstellung von fd=%d", client_fd);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "marquee_speed") == 0) {
                const cJSON *speed = cJSON_GetObjectItemCaseSensitive(root, "speed");
                if (!cJSON_IsNumber(speed) || !setMarqueeSpeed(speed->valuedouble)) {
                    ESP_LOGW(TAG, "Ungueltige Lauftextgeschwindigkeit von fd=%d", client_fd);
                }
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "clock") == 0) {
                const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
                if (!cJSON_IsBool(enabled) || !setClockEnabled(cJSON_IsTrue(enabled))) {
                    ESP_LOGW(TAG, "Ungueltiger Uhrmodus von fd=%d", client_fd);
                }
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "snowflake") == 0) {
                const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
                const bool valid = cJSON_IsBool(enabled);
                const bool turn_on = valid && cJSON_IsTrue(enabled);
                if (!valid || !setSnowflakeEnabled(turn_on, esp_timer_get_time())) {
                    ESP_LOGW(TAG, "Ungueltiger Schneeflockenmodus von fd=%d", client_fd);
                } else if (turn_on) {
                    clear_uploaded_image();
                }
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "alarm") == 0) {
                const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
                const cJSON *hour = cJSON_GetObjectItemCaseSensitive(root, "hour");
                const cJSON *minute = cJSON_GetObjectItemCaseSensitive(root, "minute");
                const bool valid = cJSON_IsBool(enabled) && cJSON_IsNumber(hour) &&
                    cJSON_IsNumber(minute) && hour->valuedouble >= 0 && hour->valuedouble <= 23 &&
                    minute->valuedouble >= 0 && minute->valuedouble <= 59 &&
                    std::floor(hour->valuedouble) == hour->valuedouble &&
                    std::floor(minute->valuedouble) == minute->valuedouble;
                if (!valid || !setAlarm(cJSON_IsTrue(enabled), uint8_t(hour->valueint),
                                        uint8_t(minute->valueint))) {
                    ESP_LOGW(TAG, "Ungueltige Weckzeit von fd=%d", client_fd);
                }
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "sleep_schedule_get") == 0) {
                ret = send_sleep_schedule(req);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "sleep_schedule_set") == 0) {
                const cJSON *array = cJSON_GetObjectItemCaseSensitive(root, "entries");
                const int count = cJSON_IsArray(array) ? cJSON_GetArraySize(array) : -1;
                sleep_interval_t entries[SLEEP_SCHEDULE_MAX_ENTRIES] = {};
                bool valid = count >= 0 && count <= SLEEP_SCHEDULE_MAX_ENTRIES;
                for (int i = 0; valid && i < count; ++i) {
                    const cJSON *entry = cJSON_GetArrayItem(array, i);
                    valid = cJSON_IsObject(entry) &&
                        parse_clock_time(cJSON_GetObjectItemCaseSensitive(entry, "sleep"),
                                         entries[i].sleep_hour, entries[i].sleep_minute) &&
                        parse_clock_time(cJSON_GetObjectItemCaseSensitive(entry, "wake"),
                                         entries[i].wake_hour, entries[i].wake_minute) &&
                        (entries[i].sleep_hour != entries[i].wake_hour ||
                         entries[i].sleep_minute != entries[i].wake_minute);
                }
                if (!valid || !sleep_manager_set_schedule(entries, uint8_t(count))) {
                    ESP_LOGW(TAG, "Ungueltiger Schlafzeitplan von fd=%d", client_fd);
                    ret = send_ws_json(req, "{\"type\":\"sleep_schedule_error\"}");
                } else {
                    ret = send_sleep_schedule(req);
                }
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "chime") == 0) {
                const cJSON *chime = cJSON_GetObjectItemCaseSensitive(root, "chime");
                const bool valid = cJSON_IsNumber(chime) && chime->valuedouble >= 1 &&
                    chime->valuedouble <= 3 &&
                    std::floor(chime->valuedouble) == chime->valuedouble;
                if (!valid || !chimes_play(uint8_t(chime->valueint)))
                    ESP_LOGW(TAG, "Ungueltiger oder verworfener Klangstab von fd=%d", client_fd);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "chime_melody") == 0) {
                const cJSON *notes = cJSON_GetObjectItemCaseSensitive(root, "notes");
                const int count = cJSON_IsArray(notes) ? cJSON_GetArraySize(notes) : 0;
                chime_note_t melody[CHIME_MELODY_MAX_NOTES] = {};
                bool valid = count > 0 && count <= CHIME_MELODY_MAX_NOTES;
                for (int i = 0; valid && i < count; ++i) {
                    const cJSON *note = cJSON_GetArrayItem(notes, i);
                    const cJSON *chime = cJSON_GetObjectItemCaseSensitive(note, "chime");
                    const cJSON *delay = cJSON_GetObjectItemCaseSensitive(note, "delay");
                    valid = cJSON_IsNumber(chime) && cJSON_IsNumber(delay) &&
                        chime->valuedouble >= 1 && chime->valuedouble <= 3 &&
                        delay->valuedouble >= 0 && delay->valuedouble <= 5000 &&
                        std::floor(chime->valuedouble) == chime->valuedouble &&
                        std::floor(delay->valuedouble) == delay->valuedouble;
                    if (valid) melody[i] = {uint8_t(chime->valueint), uint16_t(delay->valueint)};
                }
                if (!valid || !chimes_set_custom_melody(melody, uint8_t(count)))
                    ESP_LOGW(TAG, "Ungueltige Klangstabmelodie von fd=%d", client_fd);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "chime_melody_play") == 0) {
                if (!chimes_play_custom_melody())
                    ESP_LOGW(TAG, "Klangstabmelodie konnte nicht gestartet werden, fd=%d", client_fd);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "chime_melody_hourly") == 0) {
                const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
                if (!cJSON_IsBool(enabled) || !chimes_set_custom_hourly(cJSON_IsTrue(enabled)))
                    ESP_LOGW(TAG, "Ungueltige Stundenmelodie von fd=%d", client_fd);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "poem_titles") == 0) {
                ret = send_poem_titles(req);
                if (ret == ESP_OK) ret = send_poem_settings(req);
            } else if (cJSON_IsString(type) && strcmp(type->valuestring, "poem_title_add") == 0) {
                const cJSON *title = cJSON_GetObjectItemCaseSensitive(root, "title");
                esp_err_t result = cJSON_IsString(title)
                    ? poem_store_add(title->valuestring) : ESP_ERR_INVALID_ARG;
                if (result == ESP_OK) {
                    cJSON *saved = cJSON_CreateObject();
                    if (!saved) ret = ESP_ERR_NO_MEM;
                    else {
                        cJSON_AddStringToObject(saved, "type", "poem_title_saved");
                        cJSON_AddStringToObject(saved, "title", title->valuestring);
                        char *json = cJSON_PrintUnformatted(saved);
                        cJSON_Delete(saved);
                        if (!json) ret = ESP_ERR_NO_MEM;
                        else {
                            ret = send_ws_json(req, json);
                            cJSON_free(json);
                        }
                    }
                } else {
                    cJSON *failure = cJSON_CreateObject();
                    if (!failure) ret = ESP_ERR_NO_MEM;
                    else {
                        cJSON_AddStringToObject(failure, "type", "poem_title_error");
                        cJSON_AddStringToObject(failure, "reason",
                            result == ESP_ERR_INVALID_STATE ? "duplicate" : "storage");
                        char *json = cJSON_PrintUnformatted(failure);
                        cJSON_Delete(failure);
                        if (!json) ret = ESP_ERR_NO_MEM;
                        else {
                            ret = send_ws_json(req, json);
                            cJSON_free(json);
                        }
                    }
                }
            }
            cJSON_Delete(root);
        }
        free(buf);
    }
    return ret;
}


// Konfiguration des Servers
httpd_handle_t start_webserver(void) {
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    // Acht WebSockets plus Platz für den Abruf der Controller-Seite.
    config.max_open_sockets = MAX_PLAYERS + 2;
    // WebSocket JSON parsing/state replies use substantially more stack than
    // the default HTTP handlers, especially while multiple clients connect.
    config.stack_size = 16384;
    config.lru_purge_enable = true;
    config.close_fn = [](httpd_handle_t, int fd) {
        removePlayer(fd);
        close(fd);
    };

    ESP_LOGI(TAG, "Starte Server auf Port: '%d'", config.server_port);
    if (httpd_start(&server, &config) == ESP_OK) {
        
        // Route für Website
        httpd_uri_t index_uri = {
            .uri       = "/",
            .method    = HTTP_GET,
            .handler   = get_index_handler,
            .user_ctx  = NULL
        };
        httpd_register_uri_handler(server, &index_uri);
        httpd_uri_t play_uri = index_uri;
        play_uri.uri = "/play";
        httpd_register_uri_handler(server, &play_uri);

        httpd_uri_t reset_uri = {};
        reset_uri.uri = "/api/wifi/reset";
        reset_uri.method = HTTP_POST;
        reset_uri.handler = reset_wifi_handler;
        httpd_register_uri_handler(server, &reset_uri);
        httpd_uri_t selection_uri = {};
        selection_uri.uri = "/api/wifi/select";
        selection_uri.method = HTTP_POST;
        selection_uri.handler = select_wifi_handler;
        httpd_register_uri_handler(server, &selection_uri);

        httpd_uri_t image_uri = {};
        image_uri.uri = "/api/image";
        image_uri.method = HTTP_POST;
        image_uri.handler = image_upload_handler;
        httpd_register_uri_handler(server, &image_uri);
        httpd_uri_t image_clear_uri = image_uri;
        image_clear_uri.uri = "/api/image/clear";
        image_clear_uri.method = HTTP_POST;
        image_clear_uri.handler = image_clear_handler;
        httpd_register_uri_handler(server, &image_clear_uri);

        // Route für WebSocket
        httpd_uri_t ws_uri = {
            .uri        = "/ws",
            .method     = HTTP_GET,
            .handler    = ws_handler,
            .user_ctx   = NULL,
            .is_websocket = true
        };
        httpd_register_uri_handler(server, &ws_uri);

        max_open_sockets = config.max_open_sockets;
        
        return server;
    }

    ESP_LOGI(TAG, "Fehler beim Starten des Servers.");
    return NULL;
}


// Anzahl aktuell verbundener WebSocket-Clients ermitteln
size_t get_websocket_client_count(httpd_handle_t server)
{
    if (server == NULL || max_open_sockets == 0) {
        return 0;
    }

    int *client_fds = static_cast<int *>(
        calloc(max_open_sockets, sizeof(int))
    );

    if (client_fds == NULL) {
        return 0;
    }

    size_t count = max_open_sockets;

    esp_err_t ret = httpd_get_client_list(
        server, &count, client_fds
    );

    size_t ws_count = 0;

    if (ret == ESP_OK) {
        for (size_t i = 0; i < count; i++) {
            if (httpd_ws_get_fd_info(server, client_fds[i])
                    == HTTPD_WS_CLIENT_WEBSOCKET) {
                ws_count++;
            }
        }
    } else {
        ESP_LOGE(TAG, "Client-Liste konnte nicht gelesen werden");
    }

    free(client_fds);
    return ws_count;
}
