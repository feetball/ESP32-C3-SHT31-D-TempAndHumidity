#include "dht22.h"
#include <stdint.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "DHT22";
static bool s_gpio_initialized = false;

#define DHT_TIMEOUT_US 1000

esp_err_t dht22_init(void) {
    if (s_gpio_initialized) {
        return ESP_OK;
    }

    // DHT22_GPIO may default to a JTAG/other alternate function on the
    // ESP32-C3; reclaim it as a plain GPIO or the DHT22 never sees the start
    // signal.
    gpio_reset_pin(DHT22_GPIO);
    gpio_set_direction(DHT22_GPIO, GPIO_MODE_INPUT);

    s_gpio_initialized = true;
    ESP_LOGI(TAG, "GPIO initialized (pin=%d)", DHT22_GPIO);
    return ESP_OK;
}

bool dht22_read(float *temperature_c, float *humidity_rh) {
    if (!s_gpio_initialized) {
        esp_err_t init_err = dht22_init();
        if (init_err != ESP_OK) {
            return false;
        }
    }

    const int max_attempts = 3;
    for (int attempt = 1; attempt <= max_attempts; ++attempt) {
        uint8_t data[5] = {0};
        uint8_t bit_count = 0;
        uint8_t byte_idx = 0;

        // Quick pull-up check: release line and sample — if it's stuck low it's
        // likely missing pull-up/wiring
        gpio_set_direction(DHT22_GPIO, GPIO_MODE_INPUT);
        bool line_high = false;
        for (int i = 0; i < 5; ++i) {
            if (gpio_get_level(DHT22_GPIO) == 1) { line_high = true; break; }
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (!line_high) {
            ESP_LOGW(TAG, "DHT22 data line held LOW — check pull-up and wiring (attempt %d/%d)", attempt, max_attempts);
            vTaskDelay(pdMS_TO_TICKS(2000)); // DHT22 needs ~2s to recover before it will answer again
            continue;
        }

        // Start signal (host pulls low for >=18ms)
        gpio_set_direction(DHT22_GPIO, GPIO_MODE_OUTPUT);
        gpio_set_level(DHT22_GPIO, 0);
        vTaskDelay(pdMS_TO_TICKS(20));
        gpio_set_level(DHT22_GPIO, 1);
        esp_rom_delay_us(40);
        gpio_set_direction(DHT22_GPIO, GPIO_MODE_INPUT);

        // Wait for sensor response: a LOW followed by a HIGH
        int timeout = DHT_TIMEOUT_US;
        while (gpio_get_level(DHT22_GPIO) == 1 && timeout--) esp_rom_delay_us(1);
        if (timeout <= 0) {
            ESP_LOGW(TAG, "DHT22: no response (initial low) on attempt %d/%d", attempt, max_attempts);
            vTaskDelay(pdMS_TO_TICKS(2000)); // DHT22 needs ~2s to recover before it will answer again
            continue;
        }

        timeout = DHT_TIMEOUT_US;
        while (gpio_get_level(DHT22_GPIO) == 0 && timeout--) esp_rom_delay_us(1);
        if (timeout <= 0) {
            ESP_LOGW(TAG, "DHT22: header low too long (attempt %d/%d)", attempt, max_attempts);
            vTaskDelay(pdMS_TO_TICKS(2000)); // DHT22 needs ~2s to recover before it will answer again
            continue;
        }

        timeout = DHT_TIMEOUT_US;
        while (gpio_get_level(DHT22_GPIO) == 1 && timeout--) esp_rom_delay_us(1);
        if (timeout <= 0) {
            ESP_LOGW(TAG, "DHT22: header high too long (attempt %d/%d)", attempt, max_attempts);
            vTaskDelay(pdMS_TO_TICKS(2000)); // DHT22 needs ~2s to recover before it will answer again
            continue;
        }

        // Read 40 bits
        bool bit_timed_out = false;
        for (int i = 0; i < 40; i++) {
            timeout = DHT_TIMEOUT_US;
            while (gpio_get_level(DHT22_GPIO) == 0 && timeout--) esp_rom_delay_us(1);
            if (timeout <= 0) { bit_timed_out = true; break; }

            esp_rom_delay_us(30);

            if (gpio_get_level(DHT22_GPIO) == 1) {
                data[byte_idx] |= (1 << (7 - bit_count));
            }

            bit_count++;
            if (bit_count >= 8) { bit_count = 0; byte_idx++; }

            timeout = DHT_TIMEOUT_US;
            while (gpio_get_level(DHT22_GPIO) == 1 && timeout--) esp_rom_delay_us(1);
            if (timeout <= 0) { bit_timed_out = true; break; }
        }

        if (bit_timed_out) {
            ESP_LOGW(TAG, "DHT22: bit timing timeout (attempt %d/%d)", attempt, max_attempts);
            vTaskDelay(pdMS_TO_TICKS(2000)); // DHT22 needs ~2s to recover before it will answer again
            continue;
        }

        // Verify checksum
        if (data[4] != ((data[0] + data[1] + data[2] + data[3]) & 0xFF)) {
            ESP_LOGW(TAG, "DHT22: checksum failed (got 0x%02x expected 0x%02x) on attempt %d/%d",
                     data[4], (uint8_t)((data[0] + data[1] + data[2] + data[3]) & 0xFF), attempt, max_attempts);
            vTaskDelay(pdMS_TO_TICKS(2000)); // DHT22 needs ~2s to recover before it will answer again
            continue;
        }

        // Success — decode
        *humidity_rh = ((data[0] << 8) | data[1]) / 10.0f;
        *temperature_c = (((data[2] & 0x7F) << 8) | data[3]) / 10.0f;
        if (data[2] & 0x80) *temperature_c *= -1;

        return true;
    }

    ESP_LOGW(TAG, "DHT22: all %d read attempts failed — check wiring/pull-up", max_attempts);
    return false;
}
