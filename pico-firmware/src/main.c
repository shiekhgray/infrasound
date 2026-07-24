#include <stdio.h>

#include "hardware/irq.h"
#include "pico/stdlib.h"

#include "ads1256.h"
#include "adxl355.h"

// Bring-up milestone (PRD build order step 2): ADS1256 (geophone) and
// ADXL355 (accelerometer) both running, DRDY-interrupt timed reads for each,
// streamed as text lines over USB CDC for a bench sanity check. Binary frame
// format is later work (PRD "Pico<->SBC serial packet format" open
// question) — this is still bring-up, not the final output format.
//
// The two devices' DRDY interrupts share one GPIO IRQ callback (an RP2040
// SDK constraint — see ads1256_gpio_irq_handler's doc comment), dispatched
// here.
static void gpio_irq_dispatch(uint gpio, uint32_t events) {
    ads1256_gpio_irq_handler(gpio, events);
    adxl355_gpio_irq_handler(gpio, events);
}

int main(void) {
    stdio_init_all();
    sleep_ms(2000); // give the USB CDC host side time to enumerate before we print

    gpio_set_irq_callback(&gpio_irq_dispatch);
    irq_set_enabled(IO_IRQ_BANK0, true);

    ads1256_init();
    ads1256_diag_dump();

    adxl355_init();
    adxl355_diag_dump();

    uint32_t geo_count = 0;
    uint32_t accel_count = 0;

    while (true) {
        if (ads1256_drdy_ready()) {
            ads1256_clear_drdy_flag();
            int32_t raw = ads1256_read();
            printf("G,%lu,%ld\n", (unsigned long)geo_count++, (long)raw);
        }

        if (adxl355_drdy_ready()) {
            adxl355_clear_drdy_flag();
            int32_t x, y, z;
            adxl355_read_xyz(&x, &y, &z);
            printf("A,%lu,%ld,%ld,%ld\n", (unsigned long)accel_count++, (long)x, (long)y, (long)z);
        }
    }
}
