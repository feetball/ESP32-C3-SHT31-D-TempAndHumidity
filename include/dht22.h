#ifndef __DHT22_H__
#define __DHT22_H__

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// DHT22 / AM2302 bit-banged configuration (matches hardware wiring for this project)
#ifndef DHT22_GPIO
#define DHT22_GPIO 3            // data pin; override with -DDHT22_GPIO=n
#endif

/**
 * @brief Prepare the DHT22 data pin for bit-banged use.
 *
 * Restores DHT22_GPIO to plain-GPIO function (gpio_reset_pin) — required on
 * the ESP32-C3 since some pins default to a JTAG/other alternate function —
 * and sets it as an input. Safe to call more than once before the first
 * dht22_read() call.
 */
esp_err_t dht22_init(void);

/**
 * @brief Perform a bit-banged temperature/humidity read from a DHT22/AM2302.
 *
 * Drives the start signal, decodes the 40-bit response (humidity, temperature,
 * checksum), and validates the checksum before converting. Retries internally
 * on timeout/checksum failure, waiting for the sensor to recover between
 * attempts.
 *
 * @param temperature_c  Output: temperature in degrees Celsius.
 * @param humidity_rh    Output: relative humidity in percent.
 * @return true on success (checksum valid), false otherwise.
 */
bool dht22_read(float *temperature_c, float *humidity_rh);

#ifdef __cplusplus
}
#endif

#endif // __DHT22_H__
