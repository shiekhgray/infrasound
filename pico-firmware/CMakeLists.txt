cmake_minimum_required(VERSION 3.13)

include(pico_sdk_import.cmake)

project(infrasound_pico C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

add_executable(infrasound_pico
    src/main.c
    src/ads1256.c
    src/adxl355.c
    src/frame.c
)

target_include_directories(infrasound_pico PRIVATE src)

# USB CDC carries the boot-time text diagnostics (ads1256_diag_dump /
# adxl355_diag_dump) followed by the binary frame stream (frame.h) — the two
# don't interleave since diagnostics only run once before sampling starts.
pico_enable_stdio_usb(infrasound_pico 1)
pico_enable_stdio_uart(infrasound_pico 0)

target_link_libraries(infrasound_pico
    pico_stdlib
    hardware_spi
    hardware_gpio
)

pico_add_extra_outputs(infrasound_pico)
