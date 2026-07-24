#include "ads1256.h"

#include <stdio.h>

#include "hardware/spi.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"

// Commands (datasheet Table 14)
#define CMD_WAKEUP  0x00u
#define CMD_RDATA   0x01u
#define CMD_RREG    0x10u
#define CMD_SDATAC  0x0Fu
#define CMD_WREG    0x50u
#define CMD_SELFCAL 0xF0u
#define CMD_RESET   0xFEu

// Register addresses (datasheet Table 15)
#define REG_STATUS 0x00u
#define REG_MUX    0x01u
#define REG_ADCON  0x02u
#define REG_DRATE  0x03u

static volatile bool drdy_flag = false;

void ads1256_gpio_irq_handler(uint gpio, uint32_t events) {
    if (gpio == ADS1256_PIN_DRDY) {
        drdy_flag = true;
    }
}

static inline void cs_select(void) {
    gpio_put(ADS1256_PIN_CS, 0);
}

static inline void cs_deselect(void) {
    gpio_put(ADS1256_PIN_CS, 1);
}

// t6/t11 (datasheet): min delay after a command/register write before the
// next SPI transaction, spec'd as 50 * t_CLKIN (~6.5us at the ~7.68MHz
// internal oscillator). Rounded up generously — not timing-critical outside
// of continuous-read mode, which this firmware doesn't use.
static inline void ads1256_command_delay(void) {
    sleep_us(10);
}

static void ads1256_send_command(uint8_t cmd) {
    cs_select();
    spi_write_blocking(spi0, &cmd, 1);
    cs_deselect();
    ads1256_command_delay();
}

static void ads1256_write_reg(uint8_t reg, uint8_t value) {
    uint8_t buf[3] = { (uint8_t)(CMD_WREG | reg), 0x00u, value };
    cs_select();
    spi_write_blocking(spi0, buf, 3);
    cs_deselect();
    ads1256_command_delay();
}

void ads1256_init(void) {
    spi_init(spi0, ADS1256_SPI_HZ);
    spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_1, SPI_MSB_FIRST);

    gpio_set_function(ADS1256_PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(ADS1256_PIN_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(ADS1256_PIN_MISO, GPIO_FUNC_SPI);

    // CS is driven manually rather than via SPI peripheral auto-CS, since the
    // ADS1256 sometimes needs it held low across back-to-back commands.
    gpio_init(ADS1256_PIN_CS);
    gpio_set_dir(ADS1256_PIN_CS, GPIO_OUT);
    cs_deselect();

    gpio_init(ADS1256_PIN_DRDY);
    gpio_set_dir(ADS1256_PIN_DRDY, GPIO_IN);
    gpio_pull_up(ADS1256_PIN_DRDY);
    // Callback registration (shared across all pins) and the IO_IRQ_BANK0
    // NVIC enable are main.c's job — see ads1256_gpio_irq_handler doc comment.
    gpio_set_irq_enabled(ADS1256_PIN_DRDY, GPIO_IRQ_EDGE_FALL, true);

    sleep_ms(50); // let the board's onboard regulator/reference settle after power-up

    ads1256_send_command(CMD_RESET);
    sleep_ms(1);
    ads1256_send_command(CMD_SDATAC); // ensure we're not left in continuous-read mode

    // MUX: AIN0 as AINP, AIN1 as AINN — geophone differential pair (PRD wiring section).
    ads1256_write_reg(REG_MUX, 0x01u);

    // ADCON: clock-out off, sensor-detect off, PGA gain from the compile-time constant.
    ads1256_write_reg(REG_ADCON, (uint8_t)(ADS1256_PGA_GAIN_CODE & 0x07u));

    ads1256_write_reg(REG_DRATE, (uint8_t)ADS1256_DRATE_100SPS);

    ads1256_send_command(CMD_SELFCAL);
    // Self-cal duration scales with the configured DRATE (100 SPS here = 10ms
    // per conversion cycle) — a short fixed sleep isn't enough margin at low
    // data rates. Wait for DRDY to actually go low (cal complete) instead,
    // with a generous timeout so a genuinely dead/miswired chip doesn't hang
    // boot forever.
    absolute_time_t selfcal_deadline = make_timeout_time_ms(2000);
    while (gpio_get(ADS1256_PIN_DRDY) != 0) {
        if (time_reached(selfcal_deadline)) {
            printf("ads1256_init: WARNING selfcal wait timed out after 2000ms, DRDY never went low\n");
            break;
        }
    }

    drdy_flag = false;
}

bool ads1256_drdy_ready(void) {
    return drdy_flag;
}

void ads1256_clear_drdy_flag(void) {
    drdy_flag = false;
}

static uint8_t ads1256_read_reg(uint8_t reg) {
    uint8_t cmd[2] = { (uint8_t)(CMD_RREG | reg), 0x00u };
    uint8_t value = 0xAAu;
    cs_select();
    spi_write_blocking(spi0, cmd, 2);
    ads1256_command_delay();
    spi_read_blocking(spi0, 0x00, &value, 1);
    cs_deselect();
    ads1256_command_delay();
    return value;
}

void ads1256_diag_dump(void) {
    uint8_t status = ads1256_read_reg(REG_STATUS);
    uint8_t mux = ads1256_read_reg(REG_MUX);
    uint8_t adcon = ads1256_read_reg(REG_ADCON);
    uint8_t drate = ads1256_read_reg(REG_DRATE);
    printf("diag: STATUS=0x%02x MUX=0x%02x ADCON=0x%02x DRATE=0x%02x (expect MUX=0x01 ADCON=0x%02x DRATE=0x%02x)\n",
           status, mux, adcon, drate, (unsigned)(ADS1256_PGA_GAIN_CODE & 0x07u), (unsigned)ADS1256_DRATE_100SPS);
    printf("diag: STATUS bit0 (DRDY mirror) = %d, factory ID nibble = 0x%x\n",
           status & 0x01, (status >> 4) & 0x0F);
}

int32_t ads1256_read(void) {
    uint8_t cmd = CMD_RDATA;
    uint8_t rx[3] = { 0 };

    cs_select();
    spi_write_blocking(spi0, &cmd, 1);
    ads1256_command_delay(); // t6: settle time before the ADC starts clocking data out
    spi_read_blocking(spi0, 0x00, rx, 3);
    cs_deselect();

    int32_t value = ((int32_t)rx[0] << 16) | ((int32_t)rx[1] << 8) | (int32_t)rx[2];
    if (value & 0x800000) {
        value |= (int32_t)0xFF000000u; // sign-extend 24-bit two's complement
    }
    return value;
}
