#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "sensor.h"

// Wi-Fi, InfluxDB, and OTA server settings live in include/secrets.h (gitignored).
// Copy include/secrets.h.example to include/secrets.h and fill in your values.
#include "secrets.h"

// DEVICE_NAME comes from platformio.ini: build_flags = -DDEVICE_NAME=\"...\"
#ifndef DEVICE_NAME
#error "DEVICE_NAME is not defined — set it in platformio.ini [env] build_flags"
#endif
#define MEASUREMENT DEVICE_NAME

#define VERSION_URL OTA_BASE_URL "/" DEVICE_NAME ".version"
#define FIRMWARE_URL OTA_BASE_URL "/" DEVICE_NAME ".bin"

#include "version.h" // single source-of-truth for CURRENT_VERSION (see include/version.h)

// Sensor configuration (SHT31-D or DHT22, auto-detected at boot)
#define SENSOR_READ_INTERVAL_MS 30000

// OTA configuration
#define OTA_CHECK_INTERVAL_MS 30000

static const char *TAG = "APP";
static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0

static char s_ip_str[16] = "0.0.0.0";
static int s_rssi = 0;
static volatile bool s_wifi_connected = false;
static volatile bool s_ota_in_progress = false;

// ---------------------------------------------------------------------------
// Wi-Fi
// ---------------------------------------------------------------------------
static void event_handler(void* arg, esp_event_base_t event_base,
                                int32_t event_id, void* event_data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_connected = false;
        esp_wifi_connect();
        ESP_LOGI(TAG, "retry to connect to the AP");
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
        ESP_LOGI(TAG, "got ip:" IPSTR, IP2STR(&event->ip_info.ip));
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&event->ip_info.ip));
        s_wifi_connected = true;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

void wifi_init_sta(void) {
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();

    /* Set DHCP hostname seen by the router/DHCP server to exactly DEVICE_NAME. */
    const char desired_hostname[] = DEVICE_NAME;
    esp_err_t hn_err = esp_netif_set_hostname(netif, desired_hostname);
    if (hn_err == ESP_OK) {
        ESP_LOGI(TAG, "DHCP hostname set to '%s'", desired_hostname);
    } else {
        ESP_LOGW(TAG, "Failed to set DHCP hostname to '%s' (%s). Router may ignore client hostnames or disallow duplicates.", desired_hostname, esp_err_to_name(hn_err));
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, &instance_got_ip));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
}

esp_err_t _http_event_handler(esp_http_client_event_t *evt) {
    return ESP_OK;
}

// ---------------------------------------------------------------------------
// InfluxDB
// ---------------------------------------------------------------------------
static void influx_post_line(const char *data) {
    esp_http_client_config_t config = {
        .url = INFLUX_URL,
        .event_handler = _http_event_handler,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Authorization", INFLUX_TOKEN);
    esp_http_client_set_post_field(client, data, strlen(data));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "InfluxDB Post Status: %d", esp_http_client_get_status_code(client));
    } else {
        ESP_LOGE(TAG, "InfluxDB Post Error: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
}

void post_to_influx(float temp_f, float humidity) {
    wifi_ap_record_t ap_info;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        s_rssi = ap_info.rssi;
    }

    char data[256];
    // Line protocol: measurement,tag=value field=value (schema matches the other WeatherSensors devices)
    snprintf(data, sizeof(data),
             "%s,device=%s temperature=%.1f,humidity=%.1f,ip=\"%s\",rssi=%d,firmware=\"%s\"",
             MEASUREMENT, DEVICE_NAME, temp_f, humidity, s_ip_str, s_rssi, CURRENT_VERSION);
    influx_post_line(data);
}

void post_fw_version(void) {
    char data[192];
    /* Also include the embedded image version (from the running partition) so logs show both
       - CURRENT_VERSION: the value from source
       - image_version: the version embedded in the running image (esp_app_desc)
    */
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_app_desc_t desc_buf;
    const char *image_ver = "unknown";
    if (running && esp_ota_get_partition_description(running, &desc_buf) == ESP_OK) {
        image_ver = desc_buf.version;
    }

    // Line protocol: measurement,tag=value field="string"
    snprintf(data, sizeof(data), "%s,type=fw source_version=\"%s\",image_version=\"%s\"", MEASUREMENT, CURRENT_VERSION, image_ver);

    ESP_LOGI(TAG, "Posting FW versions to InfluxDB: source=%s image=%s", CURRENT_VERSION, image_ver);
    influx_post_line(data);
}

// ---------------------------------------------------------------------------
// OTA update check (version file + firmware bin on the file server)
// ---------------------------------------------------------------------------
static void check_for_ota_update(void) {
    if (!s_wifi_connected) {
        ESP_LOGW(TAG, "Skipping OTA check - no Wi-Fi");
        return;
    }

    esp_http_client_config_t config = {
        .url = VERSION_URL,
        .timeout_ms = 10000,
        .buffer_size = 1024,
        .buffer_size_tx = 1024,
        .user_agent = "ESP32-OTA-Client",
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA check: failed to open connection: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return;
    }

    int content_length = esp_http_client_fetch_headers(client);
    int status_code = esp_http_client_get_status_code(client);

    if (status_code == 200 && content_length > 0 && content_length < 100) {
        char version_buf[32] = {0};
        int read_len = esp_http_client_read_response(client, version_buf, sizeof(version_buf) - 1);

        if (read_len > 0) {
            version_buf[read_len] = '\0';

            // Trim whitespace
            char *start = version_buf;
            while (*start && (*start == ' ' || *start == '\t' || *start == '\n' || *start == '\r')) {
                start++;
            }
            char *end = start + strlen(start) - 1;
            while (end > start && (*end == '\n' || *end == '\r' || *end == ' ' || *end == '\t')) {
                *end = '\0';
                end--;
            }

            ESP_LOGI(TAG, "OTA check: server version [%s], current version [%s]", start, CURRENT_VERSION);

            if (strcmp(start, CURRENT_VERSION) != 0) {
                ESP_LOGI(TAG, "New firmware available! Starting OTA update from %s to %s...", CURRENT_VERSION, start);
                esp_http_client_close(client);
                esp_http_client_cleanup(client);

                if (s_ota_in_progress) {
                    ESP_LOGW(TAG, "OTA already in progress — skipping new OTA request");
                    return;
                }
                s_ota_in_progress = true;

                esp_http_client_config_t ota_config = {
                    .url = FIRMWARE_URL,
                    .timeout_ms = 30000,
                    .keep_alive_enable = true,
                    .buffer_size = 2048,
                    .buffer_size_tx = 2048,
                    .skip_cert_common_name_check = true,
                };

                esp_err_t ota_err = ESP_ERR_NOT_SUPPORTED;

                // Choose HTTP vs HTTPS OTA implementation based on URL scheme
                if (strncmp(FIRMWARE_URL, "https://", 8) == 0) {
                    esp_https_ota_config_t ota_cfg = {
                        .http_config = &ota_config,
                    };
                    ESP_LOGI(TAG, "Performing HTTPS OTA");
                    ota_err = esp_https_ota(&ota_cfg);
                } else if (strncmp(FIRMWARE_URL, "http://", 7) == 0) {
                    ESP_LOGI(TAG, "Performing HTTP OTA (manual downloader)");
                    const esp_partition_t *partition = esp_ota_get_next_update_partition(NULL);
                    if (!partition) {
                        ESP_LOGE(TAG, "No OTA partition available");
                        ota_err = ESP_ERR_NOT_FOUND;
                    } else {
                        esp_ota_handle_t ota_handle = 0;
                        esp_err_t r = esp_ota_begin(partition, OTA_SIZE_UNKNOWN, &ota_handle);
                        if (r != ESP_OK) {
                            ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(r));
                            ota_err = r;
                        } else {
                            ota_err = ESP_OK;

                            esp_http_client_handle_t fw_client = esp_http_client_init(&ota_config);
                            if (!fw_client) {
                                ESP_LOGE(TAG, "Failed to init firmware HTTP client");
                                ota_err = ESP_ERR_NO_MEM;
                            } else {
                                esp_err_t open_err = esp_http_client_open(fw_client, 0);
                                if (open_err != ESP_OK) {
                                    ESP_LOGE(TAG, "Firmware HTTP open failed: %s", esp_err_to_name(open_err));
                                    ota_err = open_err;
                                } else {
                                    (void)esp_http_client_fetch_headers(fw_client);
                                    int total_read = 0;
                                    char *buf = (char*)malloc(2048);
                                    if (!buf) {
                                        ESP_LOGE(TAG, "malloc failed for OTA buffer");
                                        ota_err = ESP_ERR_NO_MEM;
                                    } else {
                                        while (1) {
                                            int rlen = esp_http_client_read_response(fw_client, buf, 2048);
                                            if (rlen < 0) {
                                                ESP_LOGE(TAG, "http read error: %d", rlen);
                                                ota_err = ESP_FAIL;
                                                break;
                                            }
                                            if (rlen == 0) break; // done

                                            esp_err_t w = esp_ota_write(ota_handle, (const void*)buf, rlen);
                                            if (w != ESP_OK) {
                                                ESP_LOGE(TAG, "esp_ota_write failed: %s", esp_err_to_name(w));
                                                ota_err = w;
                                                break;
                                            }
                                            total_read += rlen;
                                        }
                                        free(buf);

                                        if (ota_err == ESP_OK) {
                                            esp_err_t e = esp_ota_end(ota_handle);
                                            if (e != ESP_OK) {
                                                ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(e));
                                                ota_err = e;
                                            } else {
                                                esp_err_t s = esp_ota_set_boot_partition(partition);
                                                if (s != ESP_OK) {
                                                    ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(s));
                                                    ota_err = s;
                                                } else {
                                                    ESP_LOGI(TAG, "Written %d bytes to partition %s", total_read, partition->label);
                                                }
                                            }
                                        } else {
                                            esp_ota_abort(ota_handle);
                                        }
                                    }
                                }

                                esp_http_client_close(fw_client);
                                esp_http_client_cleanup(fw_client);
                            }
                        }
                    }
                } else {
                    ESP_LOGE(TAG, "Unsupported OTA URL scheme");
                    ota_err = ESP_ERR_INVALID_ARG;
                }

                if (ota_err == ESP_OK) {
                    ESP_LOGI(TAG, "OTA successful! Rebooting...");
                    vTaskDelay(pdMS_TO_TICKS(1000));
                    esp_restart();
                } else {
                    ESP_LOGE(TAG, "OTA failed: %s (0x%x)", esp_err_to_name(ota_err), ota_err);
                    s_ota_in_progress = false;
                }
                return;
            } else {
                ESP_LOGI(TAG, "Firmware is up to date");
            }
        } else {
            ESP_LOGW(TAG, "OTA check: no data read from version file (read_len=%d)", read_len);
        }
    } else {
        ESP_LOGW(TAG, "OTA check: bad HTTP response: status=%d, length=%d", status_code, content_length);
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
}

static void ota_check_task(void *pvParameters) {
    while (1) {
        check_for_ota_update();
        vTaskDelay(pdMS_TO_TICKS(OTA_CHECK_INTERVAL_MS));
    }
}

void app_main() {
    nvs_flash_init();
    wifi_init_sta();

    // Wait for wifi
    xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT, pdFALSE, pdFALSE, portMAX_DELAY);

    post_fw_version();

    xTaskCreate(ota_check_task, "ota_check_task", 8192, NULL, 5, NULL);

    // Give the sensor time to settle after power-up (the DHT22 in particular
    // won't answer for ~2s after power-up) before probing for it.
    vTaskDelay(pdMS_TO_TICKS(2000));

    // Auto-detect the sensor (SHT31-D over I2C, else DHT22 bit-banged).
    sensor_init();
    ESP_LOGI(TAG, "Sensor detected: %s", sensor_type_name());

    while (1) {
        float t_c = 0.0f, humidity = 0.0f;
        if (sensor_read(&t_c, &humidity)) {
            float t_f = (t_c * 9.0f / 5.0f) + 32.0f;
            ESP_LOGI(TAG, "%s: %.1f F, %.1f %%RH", sensor_type_name(), t_f, humidity);
            post_to_influx(t_f, humidity);
        } else {
            ESP_LOGW(TAG, "Failed to read %s; skipping this cycle", sensor_type_name());
        }

        vTaskDelay(pdMS_TO_TICKS(SENSOR_READ_INTERVAL_MS));
    }
}
