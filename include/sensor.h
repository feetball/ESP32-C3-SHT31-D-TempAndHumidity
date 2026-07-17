#ifndef __SENSOR_H__
#define __SENSOR_H__

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Which physical sensor driver is currently selected.
typedef enum {
    SENSOR_TYPE_NONE = 0,
    SENSOR_TYPE_SHT31,
    SENSOR_TYPE_DHT22,
} sensor_type_t;

/**
 * @brief Detect and initialize the available temperature/humidity sensor.
 *
 * Unless overridden at compile time with -DSENSOR_FORCE_SHT31 or
 * -DSENSOR_FORCE_DHT22, this probes I2C for an SHT31-D at SHT31_I2C_ADDR;
 * if none answers, it falls back to a bit-banged DHT22/AM2302 on
 * DHT22_GPIO.
 *
 * @return The sensor type selected for subsequent sensor_read() calls.
 */
sensor_type_t sensor_init(void);

/**
 * @brief Get the sensor type selected by the last sensor_init() call.
 */
sensor_type_t sensor_get_type(void);

/**
 * @brief Human-readable name of the selected sensor: "SHT31", "DHT22", or "none".
 */
const char *sensor_type_name(void);

/**
 * @brief Read temperature/humidity from the selected sensor.
 *
 * Dispatches to the driver chosen by sensor_init(). Returns false (with a
 * warning logged) if sensor_init() has not yet selected a sensor.
 *
 * @param temperature_c  Output: temperature in degrees Celsius.
 * @param humidity_rh    Output: relative humidity in percent.
 * @return true on success, false otherwise.
 */
bool sensor_read(float *temperature_c, float *humidity_rh);

#ifdef __cplusplus
}
#endif

#endif // __SENSOR_H__
