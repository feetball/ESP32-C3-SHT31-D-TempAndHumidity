#include "sensor.h"
#include "sht31.h"
#include "dht22.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "SENSOR";
static sensor_type_t s_sensor_type = SENSOR_TYPE_NONE;

#define SHT31_PROBE_ATTEMPTS 3
#define SHT31_PROBE_RETRY_DELAY_MS 50

sensor_type_t sensor_init(void) {
#if defined(SENSOR_FORCE_SHT31)
    sht31_init();
    s_sensor_type = SENSOR_TYPE_SHT31;
    ESP_LOGI(TAG, "Sensor forced to SHT31 (SDA=%d, SCL=%d)", SHT31_SDA_GPIO, SHT31_SCL_GPIO);
#elif defined(SENSOR_FORCE_DHT22)
    dht22_init();
    s_sensor_type = SENSOR_TYPE_DHT22;
    ESP_LOGI(TAG, "Sensor forced to DHT22 (GPIO=%d)", DHT22_GPIO);
#else
    sht31_init();

    bool found = false;
    for (int attempt = 0; attempt < SHT31_PROBE_ATTEMPTS; attempt++) {
        if (sht31_probe()) {
            found = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(SHT31_PROBE_RETRY_DELAY_MS));
    }

    if (found) {
        s_sensor_type = SENSOR_TYPE_SHT31;
        ESP_LOGI(TAG, "Detected SHT31 on I2C (SDA=%d, SCL=%d)", SHT31_SDA_GPIO, SHT31_SCL_GPIO);
    } else {
        ESP_LOGW(TAG, "No SHT31 answered on I2C, assuming DHT22 on GPIO%d", DHT22_GPIO);
        dht22_init();
        s_sensor_type = SENSOR_TYPE_DHT22;
    }
#endif

    return s_sensor_type;
}

sensor_type_t sensor_get_type(void) {
    return s_sensor_type;
}

const char *sensor_type_name(void) {
    switch (s_sensor_type) {
        case SENSOR_TYPE_SHT31:
            return "SHT31";
        case SENSOR_TYPE_DHT22:
            return "DHT22";
        default:
            return "none";
    }
}

bool sensor_read(float *temperature_c, float *humidity_rh) {
    switch (s_sensor_type) {
        case SENSOR_TYPE_SHT31:
            return sht31_read(temperature_c, humidity_rh);
        case SENSOR_TYPE_DHT22:
            return dht22_read(temperature_c, humidity_rh);
        default:
            ESP_LOGW(TAG, "sensor_read called before sensor_init selected a sensor");
            return false;
    }
}
