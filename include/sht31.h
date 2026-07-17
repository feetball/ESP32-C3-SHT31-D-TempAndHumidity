#ifndef __SHT31_H__
#define __SHT31_H__

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// SHT31-D I2C configuration (matches hardware wiring for this project)
#define SHT31_I2C_PORT      I2C_NUM_0
#define SHT31_I2C_ADDR      0x44
#define SHT31_SDA_GPIO      6
#define SHT31_SCL_GPIO      7
#define SHT31_I2C_FREQ_HZ   100000

/**
 * @brief Initialize the I2C master bus used to talk to the SHT31-D.
 *
 * Safe to call once at startup before the first sht31_read() call.
 */
esp_err_t sht31_init(void);

/**
 * @brief Perform a single-shot, high-repeatability temperature/humidity read.
 *
 * Issues the clock-stretching high-repeatability measurement command (0x2C06),
 * reads back 6 bytes (temp MSB/LSB/CRC, humidity MSB/LSB/CRC), and validates
 * both CRC-8 checksums (polynomial 0x31, init 0xFF) before converting.
 *
 * @param temperature_c  Output: temperature in degrees Celsius.
 * @param humidity_rh    Output: relative humidity in percent.
 * @return true on success (both CRCs valid), false otherwise.
 */
bool sht31_read(float *temperature_c, float *humidity_rh);

/**
 * @brief Probe the I2C bus for a responding SHT31-D at SHT31_I2C_ADDR.
 *
 * Ensures I2C is initialized, then issues the read-status-register command
 * (0xF32D) and reads back 3 bytes (status MSB, status LSB, CRC), validating
 * the CRC-8 checksum. Intended for cheap sensor-presence detection at boot.
 *
 * @return true if the device answered and the CRC is valid, false otherwise.
 */
bool sht31_probe(void);

#ifdef __cplusplus
}
#endif

#endif // __SHT31_H__
