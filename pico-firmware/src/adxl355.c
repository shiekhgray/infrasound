#include "adxl355.h"

#include <stdio.h>

#include "hardware/spi.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"

// Register addresses (datasheet register map)
#define REG_DEVID_AD   0x00u
#define REG_DEVID_MST  0x01u
#define REG_PARTID     0x02u
#define REG_REVID      0x03u
#define REG_STATUS     0x04u
#define REG_XDATA3     0x08u // burst-read start: XDATA3/2/1, YDATA3/2/1, ZDATA3/2/1 (9 bytes)
#define REG_FILTER     0x28u
#define REG_INT_MAP    0x2Au
#define REG_RANGE      0x2Cu
#define REG_POWER_CTL  0x2Du
#define REG_RESET      0x2Fu

#define SPI_READ_BIT  0x01u
#define SPI_WRITE_BIT 0x00u

// FILTER register: bits[3:0] ODR/LPF select, bits[6:4] HPF corner (left at
// 0 = HPF off). 0x05 = 125Hz per the ODR_LPF enum ordering (4000, 2000,
// 1000, 500, 250, 125, ...).
#define FILTER_ODR_125HZ 0x05u

// RANGE register: bits[1:0] = range select (01 = +/-2g), bits[7:6] must stay
// at their reset pattern (10) per datasheet — write the full reset value
// with only the range field meaningful, rather than guessing the upper bits.
#define RANGE_2G_VALUE 0x81u

// POWER_CTL: 0x00 = measurement mode, temp on, DRDY output enabled
// (ADXL355_MEAS_TEMP_ON_DRDY_ON). Reset default is 0x01 (standby).
#define POWER_CTL_MEASURE 0x00u

#define RESET_CODE 0x52u

// Factory part ID, fixed value per datasheet — distinguishes ADXL355 (0xED)
// from the pin-compatible ADXL359 (0xE9).
#define EXPECTED_PARTID 0xEDu

static volatile bool drdy_flag = false;

void adxl355_gpio_irq_handler(uint gpio, uint32_t events) {
    if (gpio == ADXL355_PIN_DRDY) {
        drdy_flag = true;
    }
}

static inline void cs_select(void) {
    gpio_put(ADXL355_PIN_CS, 0);
}

static inline void cs_deselect(void) {
    gpio_put(ADXL355_PIN_CS, 1);
}

// Command byte = (register address << 1) | R/W bit — confirmed against
// Analog Devices' own no-OS driver source, not guessed from the datasheet
// prose (see infrasound_prd.md ADXL355 wiring section for why this mattered).
static void adxl355_write_reg(uint8_t reg, uint8_t value) {
    uint8_t buf[2] = { (uint8_t)((reg << 1) | SPI_WRITE_BIT), value };
    cs_select();
    spi_write_blocking(spi1, buf, 2);
    cs_deselect();
}

static uint8_t adxl355_read_reg(uint8_t reg) {
    uint8_t cmd = (uint8_t)((reg << 1) | SPI_READ_BIT);
    uint8_t value = 0;
    cs_select();
    spi_write_blocking(spi1, &cmd, 1);
    spi_read_blocking(spi1, 0x00, &value, 1);
    cs_deselect();
    return value;
}

void adxl355_init(void) {
    spi_init(spi1, ADXL355_SPI_HZ);
    spi_set_format(spi1, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);

    gpio_set_function(ADXL355_PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(ADXL355_PIN_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(ADXL355_PIN_MISO, GPIO_FUNC_SPI);

    // CS must be actively driven (not floating), per the PRD wiring note,
    // so the chip stays locked in SPI mode instead of falling back to I2C.
    gpio_init(ADXL355_PIN_CS);
    gpio_set_dir(ADXL355_PIN_CS, GPIO_OUT);
    cs_deselect();

    gpio_init(ADXL355_PIN_DRDY);
    gpio_set_dir(ADXL355_PIN_DRDY, GPIO_IN);
    // Callback registration (shared across all pins) and the IO_IRQ_BANK0
    // NVIC enable are main.c's job — see ads1256_gpio_irq_handler doc comment
    // in ads1256.h.
    gpio_set_irq_enabled(ADXL355_PIN_DRDY, GPIO_IRQ_EDGE_RISE, true);

    sleep_ms(10); // power-up settle margin

    adxl355_write_reg(REG_RESET, RESET_CODE);
    sleep_ms(1);

    adxl355_write_reg(REG_RANGE, RANGE_2G_VALUE);
    adxl355_write_reg(REG_FILTER, FILTER_ODR_125HZ);
    adxl355_write_reg(REG_POWER_CTL, POWER_CTL_MEASURE);

    drdy_flag = false;
}

bool adxl355_drdy_ready(void) {
    return drdy_flag;
}

void adxl355_clear_drdy_flag(void) {
    drdy_flag = false;
}

static int32_t sign_extend_20(uint32_t raw20) {
    if (raw20 & 0x80000u) {
        return (int32_t)(raw20 | 0xFFF00000u);
    }
    return (int32_t)raw20;
}

void adxl355_read_xyz(int32_t *x, int32_t *y, int32_t *z) {
    uint8_t cmd = (uint8_t)((REG_XDATA3 << 1) | SPI_READ_BIT);
    uint8_t rx[9] = { 0 };

    cs_select();
    spi_write_blocking(spi1, &cmd, 1);
    spi_read_blocking(spi1, 0x00, rx, 9);
    cs_deselect();

    // Each axis: 3 bytes big-endian, top 20 bits are data, bottom 4 are
    // padding (datasheet burst-read format).
    uint32_t xraw = (((uint32_t)rx[0] << 16) | ((uint32_t)rx[1] << 8) | rx[2]) >> 4;
    uint32_t yraw = (((uint32_t)rx[3] << 16) | ((uint32_t)rx[4] << 8) | rx[5]) >> 4;
    uint32_t zraw = (((uint32_t)rx[6] << 16) | ((uint32_t)rx[7] << 8) | rx[8]) >> 4;

    *x = sign_extend_20(xraw);
    *y = sign_extend_20(yraw);
    *z = sign_extend_20(zraw);
}

void adxl355_diag_dump(void) {
    uint8_t devid_ad = adxl355_read_reg(REG_DEVID_AD);
    uint8_t devid_mst = adxl355_read_reg(REG_DEVID_MST);
    uint8_t partid = adxl355_read_reg(REG_PARTID);
    uint8_t revid = adxl355_read_reg(REG_REVID);
    printf("adxl355 diag: DEVID_AD=0x%02x DEVID_MST=0x%02x PARTID=0x%02x REVID=0x%02x (expect DEVID_AD=0xad DEVID_MST=0x1d PARTID=0x%02x)\n",
           devid_ad, devid_mst, partid, revid, (unsigned)EXPECTED_PARTID);
}
