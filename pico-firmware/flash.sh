#!/bin/sh
# Flash infrasound_pico.uf2 to a Pico in BOOTSEL mode (mounted as RPI-RP2).
# Put the Pico in BOOTSEL mode first: hold BOOTSEL, plug in/reset, release.
set -e

UF2="$(dirname "$0")/build/infrasound_pico.uf2"
MOUNT=/mnt/rpi-rp2
DEV=/dev/disk/by-label/RPI-RP2

if [ ! -f "$UF2" ]; then
    echo "error: $UF2 not found — build first (see README.md)" >&2
    exit 1
fi

# The block device's /dev/sdX letter isn't stable — it depends on what else
# is plugged in. The by-label symlink is: the Pico's BOOTSEL firmware always
# formats its virtual mass storage device with the label RPI-RP2.
if [ ! -e "$DEV" ]; then
    echo "error: $DEV not found — is the Pico in BOOTSEL mode? (hold BOOTSEL, plug in/reset, release)" >&2
    exit 1
fi

sudo mkdir -p "$MOUNT"
sudo mount "$DEV" "$MOUNT"
sudo cp "$UF2" "$MOUNT/"
sync

echo "Flashed. Pico will auto-reboot and unmount RPI-RP2."
