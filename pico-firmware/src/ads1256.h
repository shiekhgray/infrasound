#ifndef ADS1256_H
#define ADS1256_H

#include <stdint.h>
#include <stdbool.h>

#include "pico/types.h"

// Pin mapping — Pico SPI0, dedicated to the ADS1256. See infrasound_prd.md,
// "ADS1256 breakout" wiring section, for the full rationale.
#define ADS1256_PIN_SCK   18
#define ADS1256_PIN_MOSI  19
#define ADS1256_PIN_MISO  16
#define ADS1256_PIN_CS    17
#define ADS1256_PIN_DRDY  20

// ADS1256 max SCLK is CLKIN/4; the self-clocked internal oscillator runs
// ~7.68MHz, so 1MHz leaves comfortable margin during bring-up.
#define ADS1256_SPI_HZ 1000000u

// DRATE register value for 100 SPS with the self-clocked internal
// oscillator (datasheet Table 3 "Output Data Rate").
#define ADS1256_DRATE_100SPS 0x82u

// ADCON PGA[2:0] gain code: 0=1x 1=2x 2=4x 3=8x 4=16x 5=32x 6=64x.
// Bumped from 4x (code 2) to 64x (code 6) to check noise floor headroom now
// that real tap-test signal levels are known (~mV peaks against a ~100uV
// noise floor at 4x) — see infrasound_prd.md PGA gain open question.
#define ADS1256_PGA_GAIN_CODE 6u

void ads1256_init(void);
int32_t ads1256_read(void);
bool ads1256_drdy_ready(void);
void ads1256_clear_drdy_flag(void);

// GPIO IRQ dispatch: the RP2040 SDK's gpio_set_irq_enabled_with_callback()
// registers a single callback shared across ALL pins, not one per pin. Since
// both this driver and adxl355.c need a DRDY interrupt, main.c owns the one
// shared callback registration and fans out to each driver's handler here —
// checks internally whether `gpio` is its own pin before acting.
void ads1256_gpio_irq_handler(uint gpio, uint32_t events);

// DIAGNOSTIC: prints STATUS/MUX/ADCON/DRATE registers read back over SPI.
// Not part of the bring-up firmware's final API — used to tell apart "SPI
// isn't talking to the chip at all" from "SPI works but DRDY specifically
// isn't toggling."
void ads1256_diag_dump(void);

#endif
