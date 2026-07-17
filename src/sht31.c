#include "sht31.h"
#include <string.h>
#include "driver/i2c.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "SHT31";
static bool s_i2c_initialized = false;

// SHT31-D command: single-shot, high repeatability, clock-stretching enabled.
#define SHT31_CMD_MEASURE_HIGHREP_STRETCH 0x2C06

// SHT31-D command: read status register.
#define SHT31_CMD_READ_STATUS 0xF32D

#define SHT31_I2C_TIMEOUT_MS 100

esp_err_t sht31_init(void) {
    if (s_i2c_initialized) {
        return ESP_OK;
    }

    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = SHT31_SDA_GPIO,
        .scl_io_num = SHT31_SCL_GPIO,
        // SHT31 breakout board has its own onboard pull-ups; enabling the
        // internal pull-ups too is harmless and adds a little margin.
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = SHT31_I2C_FREQ_HZ,
    };

    esp_err_t err = i2c_param_config(SHT31_I2C_PORT, &conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_param_config failed: %s", esp_err_to_name(err));
        return err;
    }

    err = i2c_driver_install(SHT31_I2C_PORT, conf.mode, 0, 0, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }

    s_i2c_initialized = true;
    ESP_LOGI(TAG, "I2C master initialized (SDA=%d, SCL=%d, %d Hz)", SHT31_SDA_GPIO, SHT31_SCL_GPIO, SHT31_I2C_FREQ_HZ);
    return ESP_OK;
}

// CRC-8 checksum used by the SHT3x family: polynomial 0x31, init 0xFF, no reflection, no final XOR.
static uint8_t sht31_crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 0x80) {
                crc = (uint8_t)((crc << 1) ^ 0x31);
            } else {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return crc;
}

bool sht31_read(float *temperature_c, float *humidity_rh) {
    if (!s_i2c_initialized) {
        esp_err_t init_err = sht31_init();
        if (init_err != ESP_OK) {
            return false;
        }
    }

    uint8_t cmd[2] = {
        (uint8_t)(SHT31_CMD_MEASURE_HIGHREP_STRETCH >> 8),
        (uint8_t)(SHT31_CMD_MEASURE_HIGHREP_STRETCH & 0xFF),
    };

    esp_err_t err = i2c_master_write_to_device(SHT31_I2C_PORT, SHT31_I2C_ADDR, cmd, sizeof(cmd),
                                                pdMS_TO_TICKS(SHT31_I2C_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SHT31: failed to write measurement command: %s", esp_err_to_name(err));
        return false;
    }

    // High-repeatability measurement can take up to ~15ms. The command above
    // uses clock stretching, but we still allow generous margin since the
    // ESP-IDF I2C driver's clock-stretch timeout can be conservative.
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t data[6] = {0};
    err = i2c_master_read_from_device(SHT31_I2C_PORT, SHT31_I2C_ADDR, data, sizeof(data),
                                       pdMS_TO_TICKS(SHT31_I2C_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SHT31: failed to read measurement data: %s", esp_err_to_name(err));
        return false;
    }

    // data[0..1] = temperature, data[2] = temperature CRC
    // data[3..4] = humidity, data[5] = humidity CRC
    uint8_t temp_crc = sht31_crc8(&data[0], 2);
    if (temp_crc != data[2]) {
        ESP_LOGW(TAG, "SHT31: temperature CRC mismatch (got 0x%02x expected 0x%02x)", data[2], temp_crc);
        return false;
    }

    uint8_t hum_crc = sht31_crc8(&data[3], 2);
    if (hum_crc != data[5]) {
        ESP_LOGW(TAG, "SHT31: humidity CRC mismatch (got 0x%02x expected 0x%02x)", data[5], hum_crc);
        return false;
    }

    uint16_t raw_temp = ((uint16_t)data[0] << 8) | data[1];
    uint16_t raw_hum = ((uint16_t)data[3] << 8) | data[4];

    *temperature_c = -45.0f + 175.0f * ((float)raw_temp / 65535.0f);
    *humidity_rh = 100.0f * ((float)raw_hum / 65535.0f);

    return true;
}

bool sht31_probe(void) {
    if (!s_i2c_initialized) {
        esp_err_t init_err = sht31_init();
        if (init_err != ESP_OK) {
            return false;
        }
    }

    uint8_t cmd[2] = {
        (uint8_t)(SHT31_CMD_READ_STATUS >> 8),
        (uint8_t)(SHT31_CMD_READ_STATUS & 0xFF),
    };

    esp_err_t err = i2c_master_write_to_device(SHT31_I2C_PORT, SHT31_I2C_ADDR, cmd, sizeof(cmd),
                                                pdMS_TO_TICKS(SHT31_I2C_TIMEOUT_MS));
    if (err != ESP_OK) {
        return false;
    }

    vTaskDelay(pdMS_TO_TICKS(5));

    uint8_t data[3] = {0};
    err = i2c_master_read_from_device(SHT31_I2C_PORT, SHT31_I2C_ADDR, data, sizeof(data),
                                       pdMS_TO_TICKS(SHT31_I2C_TIMEOUT_MS));
    if (err != ESP_OK) {
        return false;
    }

    uint8_t crc = sht31_crc8(&data[0], 2);
    if (crc != data[2]) {
        return false;
    }

    return true;
}
