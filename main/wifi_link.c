#include "wifi_link.h"

#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "board_config.h"
#include "cJSON.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "flight_state.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"

static const char *TAG = "wifi_link";

#define NO_PILOT          (-1)
#define WARN_DURATION_US  (2 * 1000 * 1000)
#define RATE_WINDOW_US    (1000 * 1000)

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

static httpd_handle_t server;
static esp_netif_t *ap_netif;

// Pilot session. Touched by the httpd task and the Wi-Fi event task, so every
// field is only accessed while holding `pilot_lock`.
static portMUX_TYPE pilot_lock = portMUX_INITIALIZER_UNLOCKED;
static int pilot_fd = NO_PILOT;
static uint32_t pilot_ip;      // IPv4 of the pilot (network byte order), 0 if unknown.
static bool pilot_prev_arm;    // Last arm switch level seen from the pilot.
static bool pilot_has_seq;
static double pilot_last_seq;
static bool telemetry_pending; // A telemetry_work item is queued and not yet run.

// Only used from the httpd task (WebSocket handler and queued telemetry work).
static const char *warn_text = "";
static int64_t warn_until_us;
static uint32_t rate_count;
static int64_t rate_window_start_us;
static uint32_t packet_rate;

static void set_warning(const char *text)
{
    warn_text = text;
    warn_until_us = esp_timer_get_time() + WARN_DURATION_US;
}

static void clear_pilot_locked(void)
{
    pilot_fd = NO_PILOT;
    pilot_ip = 0;
    pilot_prev_arm = true;
    pilot_has_seq = false;
    pilot_last_seq = 0.0;
}

static uint32_t peer_ipv4(int fd)
{
    struct sockaddr_storage address;
    socklen_t length = sizeof(address);
    if (getpeername(fd, (struct sockaddr *)&address, &length) != 0) {
        return 0;
    }
    if (address.ss_family == AF_INET) {
        return ((struct sockaddr_in *)&address)->sin_addr.s_addr;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// HTTP: GET /

static esp_err_t index_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    // EMBED_TXTFILES appends a NUL terminator that must not be sent.
    return httpd_resp_send(req, index_html_start,
                           index_html_end - index_html_start - 1);
}

// ---------------------------------------------------------------------------
// WebSocket: /ws

static void send_text(httpd_req_t *req, const char *text)
{
    httpd_ws_frame_t frame = {
        .type = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)text,
        .len = strlen(text),
    };
    httpd_ws_send_frame(req, &frame);
}

static void ws_open(httpd_req_t *req)
{
    const int fd = httpd_req_to_sockfd(req);
    flight_telemetry_t telemetry;
    flight_state_get_telemetry(esp_timer_get_time(), &telemetry);
    const bool pilot_stale = telemetry.phone_link_age_ms > LINK_TIMEOUT_MS;

    int replaced_fd = NO_PILOT;
    bool accepted = false;
    portENTER_CRITICAL(&pilot_lock);
    if (pilot_fd == NO_PILOT || pilot_fd == fd || pilot_stale) {
        if (pilot_fd != NO_PILOT && pilot_fd != fd) {
            replaced_fd = pilot_fd;
        }
        clear_pilot_locked();
        pilot_fd = fd;
        accepted = true;
    }
    portEXIT_CRITICAL(&pilot_lock);

    if (!accepted) {
        ESP_LOGW(TAG, "WebSocket fd %d rejected: a pilot is already connected", fd);
        send_text(req, "{\"busy\":1}");
        httpd_sess_trigger_close(server, fd);
        return;
    }

    const uint32_t ip = peer_ipv4(fd);
    portENTER_CRITICAL(&pilot_lock);
    if (pilot_fd == fd) {
        pilot_ip = ip;
    }
    portEXIT_CRITICAL(&pilot_lock);

    if (replaced_fd != NO_PILOT) {
        // The old pilot went silent; it can no longer hold the link.
        ESP_LOGW(TAG, "Stale pilot fd %d replaced by fd %d", replaced_fd, fd);
        flight_state_link_closed(FLIGHT_SOURCE_PHONE);
        httpd_sess_trigger_close(server, replaced_fd);
    }
    ESP_LOGI(TAG, "Pilot connected (fd %d)", fd);
}

static bool read_number(const cJSON *root, const char *name, double low,
                        double high, double *value)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble) ||
        item->valuedouble < low || item->valuedouble > high) {
        return false;
    }
    *value = item->valuedouble;
    return true;
}

typedef enum {
    ESC_CAL_STEP_NONE = 0,
    ESC_CAL_STEP_START,
    ESC_CAL_STEP_CONFIRM,
    ESC_CAL_STEP_DONE,
} esc_cal_step_t;

static esc_cal_step_t parse_esc_cal_step(const cJSON *root)
{
    const cJSON *step = cJSON_GetObjectItemCaseSensitive(root, "step");
    if (!cJSON_IsString(step)) {
        return ESC_CAL_STEP_NONE;
    }
    if (strcmp(step->valuestring, "start") == 0) {
        return ESC_CAL_STEP_START;
    }
    if (strcmp(step->valuestring, "confirm") == 0) {
        return ESC_CAL_STEP_CONFIRM;
    }
    if (strcmp(step->valuestring, "done") == 0) {
        return ESC_CAL_STEP_DONE;
    }
    return ESC_CAL_STEP_NONE;
}

static void handle_esc_cal_step(esc_cal_step_t step)
{
    esp_err_t result;
    switch (step) {
    case ESC_CAL_STEP_START:
        result = flight_state_request_esc_cal(FLIGHT_SOURCE_PHONE);
        if (result == ESP_OK) {
            ESP_LOGW(TAG, "ESC calibration started from phone");
        } else if (result == ESP_ERR_NOT_ALLOWED) {
            set_warning("calibration refused: motors armed this boot, reboot first");
            ESP_LOGW(TAG, "ESC calibration refused: armed since boot");
        } else {
            set_warning("calibration refused: disarm and set throttle to 0");
            ESP_LOGW(TAG, "ESC calibration refused: %s", esp_err_to_name(result));
        }
        break;
    case ESC_CAL_STEP_CONFIRM:
        if (flight_state_confirm_esc_cal(FLIGHT_SOURCE_PHONE) != ESP_OK) {
            set_warning("no calibration waiting for SET MIN");
        }
        break;
    case ESC_CAL_STEP_DONE:
        flight_state_request_disarm(FLIGHT_SOURCE_PHONE);
        break;
    default:
        break;
    }
}

static void handle_pilot_packet(const cJSON *root)
{
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(root, "cmd");
    const char *cmd_name = cJSON_IsString(cmd) ? cmd->valuestring : NULL;

    // KILL is honoured before any other validation.
    if (cmd_name != NULL && strcmp(cmd_name, "kill") == 0) {
        flight_state_request_disarm(FLIGHT_SOURCE_PHONE);
        ESP_LOGW(TAG, "KILL from phone");
        return;
    }

    double seq;
    double throttle;
    double roll;
    double pitch;
    double yaw;
    double arm;
    if (!read_number(root, "seq", 0.0, 9007199254740991.0, &seq) ||
        !read_number(root, "t", 0.0, 1.0, &throttle) ||
        !read_number(root, "r", -1.0, 1.0, &roll) ||
        !read_number(root, "p", -1.0, 1.0, &pitch) ||
        !read_number(root, "y", -1.0, 1.0, &yaw) ||
        !read_number(root, "arm", 0.0, 1.0, &arm) || (arm != 0.0 && arm != 1.0)) {
        return;  // Invalid: ignored, link timer not refreshed.
    }

    flight_command_t command = flight_state_idle_command();
    command.throttle = (float)throttle * BENCH_THROTTLE_LIMIT;
    command.roll = (float)roll;
    command.pitch = (float)pitch;
    command.yaw = (float)yaw;

    esc_cal_step_t cal_step = ESC_CAL_STEP_NONE;
    if (cmd_name != NULL && strcmp(cmd_name, "esc_calib") == 0) {
        cal_step = parse_esc_cal_step(root);
        if (cal_step == ESC_CAL_STEP_NONE) {
            return;
        }
        if (cal_step == ESC_CAL_STEP_START && command.throttle > ARM_THROTTLE_MAX) {
            set_warning("calibration needs throttle at 0");
            return;
        }
    } else if (cmd_name != NULL) {
        double motor;
        double value;
        if (strcmp(cmd_name, "motor_test") != 0 ||
            !read_number(root, "m", 1.0, MOTOR_COUNT, &motor) ||
            motor != floor(motor) ||
            !read_number(root, "v", 0.0, MOTOR_TEST_LIMIT, &value)) {
            return;
        }
        if (command.throttle > ARM_THROTTLE_MAX) {
            set_warning("motor test needs throttle at 0");
            return;
        }
        command.test_motor = (int8_t)(motor - 1.0);
        command.test_value = (float)value;
    }

    bool fresh = false;
    portENTER_CRITICAL(&pilot_lock);
    if (!pilot_has_seq || seq > pilot_last_seq) {
        pilot_has_seq = true;
        pilot_last_seq = seq;
        fresh = true;
    }
    portEXIT_CRITICAL(&pilot_lock);
    if (!fresh) {
        return;  // Duplicate or out-of-order packet.
    }

    const esp_err_t result = flight_state_submit_command(FLIGHT_SOURCE_PHONE, &command);
    if (result == ESP_ERR_INVALID_STATE) {
        flight_state_note_link(FLIGHT_SOURCE_PHONE);
        set_warning("serial console has control");
    } else if (result != ESP_OK) {
        return;
    }
    ++rate_count;

    const bool arm_on = arm == 1.0;
    bool previous;
    portENTER_CRITICAL(&pilot_lock);
    previous = pilot_prev_arm;
    pilot_prev_arm = arm_on;
    portEXIT_CRITICAL(&pilot_lock);

    if (arm_on && !previous) {
        if (flight_state_request_arm(FLIGHT_SOURCE_PHONE) == ESP_OK) {
            ESP_LOGI(TAG, "ARMED from phone");
        } else {
            flight_telemetry_t telemetry;
            flight_state_get_telemetry(esp_timer_get_time(), &telemetry);
            set_warning(telemetry.state == FLIGHT_STATE_ARMED
                            ? "arm refused: already armed by another link"
                        : telemetry.state == FLIGHT_STATE_ESC_CAL
                            ? "arm refused: ESC calibration running"
                            : "arm refused: throttle must be 0");
            ESP_LOGW(TAG, "Arm from phone refused");
        }
    } else if (!arm_on && previous) {
        flight_state_release_arm(FLIGHT_SOURCE_PHONE);
    }

    handle_esc_cal_step(cal_step);
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        ws_open(req);  // Handshake just completed.
        return ESP_OK;
    }

    httpd_ws_frame_t frame = {0};
    esp_err_t result = httpd_ws_recv_frame(req, &frame, 0);
    if (result != ESP_OK) {
        return result;
    }
    if (frame.len > WS_MAX_FRAME_BYTES) {
        ESP_LOGW(TAG, "Frame too large (%u bytes), closing", (unsigned)frame.len);
        return ESP_FAIL;  // httpd closes the socket.
    }

    uint8_t buffer[WS_MAX_FRAME_BYTES + 1];
    frame.payload = buffer;
    if (frame.len > 0) {
        result = httpd_ws_recv_frame(req, &frame, frame.len);
        if (result != ESP_OK) {
            return result;
        }
    }
    buffer[frame.len] = '\0';

    const int fd = httpd_req_to_sockfd(req);
    portENTER_CRITICAL(&pilot_lock);
    const bool is_pilot = fd == pilot_fd;
    portEXIT_CRITICAL(&pilot_lock);
    if (!is_pilot || frame.type != HTTPD_WS_TYPE_TEXT) {
        return ESP_OK;
    }

    cJSON *root = cJSON_ParseWithLength((const char *)buffer, frame.len);
    if (root != NULL) {
        if (cJSON_IsObject(root)) {
            handle_pilot_packet(root);
        }
        cJSON_Delete(root);
    }
    return ESP_OK;
}

// Called by httpd for every socket it closes (client gone, error, LRU purge).
static void session_closed(httpd_handle_t handle, int fd)
{
    (void)handle;
    bool was_pilot = false;
    portENTER_CRITICAL(&pilot_lock);
    if (fd == pilot_fd) {
        clear_pilot_locked();
        was_pilot = true;
    }
    portEXIT_CRITICAL(&pilot_lock);

    if (was_pilot) {
        flight_state_link_closed(FLIGHT_SOURCE_PHONE);
        ESP_LOGW(TAG, "Pilot WebSocket closed (fd %d)", fd);
    }
    close(fd);
}

// ---------------------------------------------------------------------------
// Telemetry

static void telemetry_work(void *arg)
{
    (void)arg;
    portENTER_CRITICAL(&pilot_lock);
    const int fd = pilot_fd;
    telemetry_pending = false;
    portEXIT_CRITICAL(&pilot_lock);
    if (fd == NO_PILOT ||
        httpd_ws_get_fd_info(server, fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
        return;
    }

    const int64_t now_us = esp_timer_get_time();
    if (now_us - rate_window_start_us >= RATE_WINDOW_US) {
        packet_rate = (uint32_t)((int64_t)rate_count * RATE_WINDOW_US /
                                 (now_us - rate_window_start_us));
        rate_count = 0;
        rate_window_start_us = now_us;
    }
    if (now_us > warn_until_us) {
        warn_text = "";
    }

    flight_telemetry_t telemetry;
    flight_state_get_telemetry(now_us, &telemetry);

    // A silent pilot is hidden or gone. Sending to a dead socket fills its
    // buffer and then blocks this (single) httpd task, so page loads stall.
    // A hidden page gets telemetry again as soon as it starts sending.
    if (telemetry.phone_link_age_ms > LINK_TIMEOUT_MS) {
        return;
    }

    char json[384];
    const int length = snprintf(
        json, sizeof(json),
        "{\"state\":\"%s\",\"fs\":\"%s\",\"owner\":\"%s\",\"link_ms\":%" PRIu32
        ",\"rate\":%" PRIu32 ",\"m\":[%.3f,%.3f,%.3f,%.3f],\"cal\":\"%s\""
        ",\"cal_s\":%" PRIu32 ",\"calok\":%d,\"warn\":\"%s\"}",
        flight_state_name(telemetry.state),
        flight_state_failsafe_name(telemetry.failsafe_reason),
        flight_state_source_name(telemetry.owner), telemetry.phone_link_age_ms,
        packet_rate, telemetry.outputs[0], telemetry.outputs[1],
        telemetry.outputs[2], telemetry.outputs[3],
        flight_state_esc_cal_name(telemetry.esc_cal_phase),
        (telemetry.esc_cal_remaining_ms + 999U) / 1000U,
        telemetry.esc_cal_allowed ? 1 : 0, warn_text);
    if (length <= 0 || length >= (int)sizeof(json)) {
        return;
    }

    httpd_ws_frame_t frame = {
        .type = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)json,
        .len = (size_t)length,
    };
    if (httpd_ws_send_frame_async(server, fd, &frame) != ESP_OK) {
        // close_fn (session_closed) clears the pilot and fails safe.
        ESP_LOGW(TAG, "Telemetry send failed, closing pilot fd %d", fd);
        httpd_sess_trigger_close(server, fd);
    }
}

static void telemetry_task(void *context)
{
    (void)context;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(TELEMETRY_PERIOD_MS));
        // Queue at most one item, so a slow send can't build a backlog.
        portENTER_CRITICAL(&pilot_lock);
        const bool queue = pilot_fd != NO_PILOT && !telemetry_pending;
        if (queue) {
            telemetry_pending = true;
        }
        portEXIT_CRITICAL(&pilot_lock);
        if (queue && httpd_queue_work(server, telemetry_work, NULL) != ESP_OK) {
            portENTER_CRITICAL(&pilot_lock);
            telemetry_pending = false;
            portEXIT_CRITICAL(&pilot_lock);
        }
    }
}

// ---------------------------------------------------------------------------
// Wi-Fi

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id,
                               void *data)
{
    (void)arg;
    (void)base;
    if (id == WIFI_EVENT_AP_STACONNECTED) {
        const wifi_event_ap_staconnected_t *event = data;
        ESP_LOGI(TAG, "Station " MACSTR " joined", MAC2STR(event->mac));
        return;
    }
    if (id != WIFI_EVENT_AP_STADISCONNECTED) {
        return;
    }

    const wifi_event_ap_stadisconnected_t *event = data;
    ESP_LOGI(TAG, "Station " MACSTR " left", MAC2STR(event->mac));

    // If the pilot's phone dropped off Wi-Fi, fail safe now rather than
    // waiting for the link timeout. Unknown mapping: the timeout covers it.
    esp_netif_pair_mac_ip_t pair = {0};
    memcpy(pair.mac, event->mac, sizeof(pair.mac));
    if (esp_netif_dhcps_get_clients_by_mac(ap_netif, 1, &pair) != ESP_OK ||
        pair.ip.addr == 0) {
        return;
    }
    portENTER_CRITICAL(&pilot_lock);
    const bool was_pilot = pilot_fd != NO_PILOT && pilot_ip == pair.ip.addr;
    portEXIT_CRITICAL(&pilot_lock);
    if (was_pilot) {
        ESP_LOGW(TAG, "Pilot phone left the network");
        flight_state_link_closed(FLIGHT_SOURCE_PHONE);
    }
}

static esp_err_t start_access_point(void)
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES ||
        result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "NVS erase");
        result = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(result, TAG, "NVS init");

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    ap_netif = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE(ap_netif != NULL, ESP_FAIL, TAG, "AP netif");

    const wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_config), TAG, "Wi-Fi init");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   wifi_event_handler, NULL),
                        TAG, "Wi-Fi events");

    _Static_assert(sizeof(WIFI_AP_SSID) - 1 <= 32, "SSID too long");
    _Static_assert(sizeof(WIFI_AP_PASSWORD) - 1 >= 8 &&
                       sizeof(WIFI_AP_PASSWORD) - 1 <= 63,
                   "WPA2 password must be 8-63 characters");
    wifi_config_t config = {
        .ap = {
            .ssid_len = sizeof(WIFI_AP_SSID) - 1,
            .channel = WIFI_AP_CHANNEL,
            .max_connection = WIFI_AP_MAX_CONNECTIONS,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {.required = false},
        },
    };
    memcpy(config.ap.ssid, WIFI_AP_SSID, sizeof(WIFI_AP_SSID) - 1);
    memcpy(config.ap.password, WIFI_AP_PASSWORD, sizeof(WIFI_AP_PASSWORD) - 1);

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "Wi-Fi mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &config), TAG, "AP config");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Wi-Fi start");
    ESP_RETURN_ON_ERROR(esp_wifi_set_ps(WIFI_PS_NONE), TAG, "power save");
    return ESP_OK;
}

static esp_err_t start_web_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 0;
    config.stack_size = 6144;
    config.lru_purge_enable = true;
    config.close_fn = session_closed;
    config.send_wait_timeout = WEB_SEND_TIMEOUT_S;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &config), TAG, "HTTP server");

    const httpd_uri_t index_uri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = index_handler,
    };
    const httpd_uri_t ws_uri = {
        .uri = "/ws",
        .method = HTTP_GET,
        .handler = ws_handler,
        .is_websocket = true,
    };
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &index_uri), TAG, "GET /");
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &ws_uri), TAG, "/ws");
    return ESP_OK;
}

esp_err_t wifi_link_start(void)
{
    portENTER_CRITICAL(&pilot_lock);
    clear_pilot_locked();
    portEXIT_CRITICAL(&pilot_lock);
    rate_window_start_us = esp_timer_get_time();

    ESP_RETURN_ON_ERROR(start_access_point(), TAG, "access point");
    ESP_RETURN_ON_ERROR(start_web_server(), TAG, "web server");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(telemetry_task, "telemetry", 3072,
                                                NULL, 4, NULL, 0) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "telemetry task");

    ESP_LOGI(TAG, "Phone link up: join \"%s\", open http://192.168.4.1",
             WIFI_AP_SSID);
    return ESP_OK;
}
