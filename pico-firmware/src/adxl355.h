#ifndef ADXL355_H
#define ADXL355_H

#include <stdint.h>
#include <stdbool.h>

#include "pico/types.h"

// Pin mapping — Pico SPI1, dedicated to the ADXL355. See infrasound_prd.md,
// "ADXL355 breakout" wiring section, for the full rationale (kept on a
// separate SPI peripheral from the ADS1256 since the two sample at
// different, unsynchronized rates with independent DRDY signals).
#define ADXL355_PIN_SCK   10
#define ADXL355_PIN_MOSI  11
#define ADXL355_PIN_MISO  12
#define ADXL355_PIN_CS    13
#define ADXL355_PIN_DRDY  14

// SPI mode 0 per datasheet, up to 10MHz supported — 1MHz leaves comfortable
// margin during bring-up, same rationale as the ADS1256 driver.
#define ADXL355_SPI_HZ 1000000u

void adxl355_init(void);
bool adxl355_drdy_ready(void);
void adxl355_clear_drdy_flag(void);

// See ads1256_gpio_irq_handler's doc comment (ads1256.h) — main.c owns the
// one shared GPIO IRQ callback registration and dispatches to both drivers.
void adxl355_gpio_irq_handler(uint gpio, uint32_t events);

// Raw 20-bit signed accelerometer counts (sign-extended into int32_t), one
// per axis. 3.9ug/LSB at the +/-2g range configured in adxl355_init().
void adxl355_read_xyz(int32_t *x, int32_t *y, int32_t *z);

// DIAGNOSTIC: prints DEVID_AD/DEVID_MST/PARTID/REVID readback — confirms the
// chip identifies itself correctly over SPI before trusting sample data.
void adxl355_diag_dump(void);

#endif
