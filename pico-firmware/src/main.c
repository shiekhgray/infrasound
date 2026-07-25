#include <stdio.h>

#include "hardware/irq.h"
#include "pico/stdlib.h"

#include "ads1256.h"
#include "adxl355.h"
#include "frame.h"

// PRD build order steps 1-2 complete: ADS1256 (geophone) and ADXL355
// (accelerometer) both running, DRDY-interrupt timed reads for each,
// streamed over USB CDC using the fixed-size binary frame format (frame.h)
// — resolves the PRD's "Pico<->SBC serial packet format" open question.
//
// The two devices' DRDY interrupts share one GPIO IRQ callback (an RP2040
// SDK constraint — see ads1256_gpio_irq_handler's doc comment), dispatched
// here.
static void gpio_irq_dispatch(uint gpio, uint32_t events) {
    ads1256_gpio_irq_handler(gpio, events);
    adxl355_gpio_irq_handler(gpio, events);
}

// putchar_raw(), not printf()/putchar() — stdio's CR/LF translation (on by
// default) would corrupt any payload byte that happens to equal 0x0A.
static void frame_send(uint8_t source, uint32_t counter, const int32_t values[3]) {
    uint8_t buf[FRAME_SIZE];
    frame_encode(buf, source, counter, values);
    for (size_t i = 0; i < FRAME_SIZE; i++) {
        putchar_raw((char)buf[i]);
    }
}

int main(void) {
    stdio_init_all();
    sleep_ms(2000); // give the USB CDC host side time to enumerate before we send

    gpio_set_irq_callback(&gpio_irq_dispatch);
    irq_set_enabled(IO_IRQ_BANK0, true);

    ads1256_init();

    adxl355_init();
    adxl355_diag_dump();

    // One-shot marker so the host can detect a fresh Pico boot (power
    // cycle, watchdog reset, USB replug mid-session) and re-anchor its
    // wall-clock reference, instead of assuming the first bytes it happens
    // to see are sample zero.
    static const int32_t zero_payload[3] = {0, 0, 0};
    frame_send(FRAME_SOURCE_STREAM_START, 0, zero_payload);

    uint32_t geo_count = 0;
    uint32_t accel_count = 0;

    while (true) {
        if (ads1256_drdy_ready()) {
            ads1256_clear_drdy_flag();
            int32_t raw = ads1256_read();
            int32_t values[3] = {raw, 0, 0};
            frame_send(FRAME_SOURCE_GEOPHONE, geo_count++, values);
        }

        if (adxl355_drdy_ready()) {
            adxl355_clear_drdy_flag();
            int32_t x, y, z;
            adxl355_read_xyz(&x, &y, &z);
            int32_t values[3] = {x, y, z};
            frame_send(FRAME_SOURCE_ACCEL, accel_count++, values);
        }
    }
}
