# embedded-linux-bringup

A small Linux system for the BeagleBone Black, built with Buildroot, and a
kernel module that shows BME280 readings as files.

Uses Buildroot 2024.02, Linux 6.6 and U-Boot 2023.10.

## Wiring

| BME280 | BeagleBone Black |
| --- | --- |
| VCC | P9_3 (3.3 V) |
| GND | P9_1 |
| SCL | P9_19 |
| SDA | P9_20 |

The serial console is on J1 at 115200 baud. Use a 3.3 V cable.

## Build

On Ubuntu, in a path with no spaces:

```
sudo apt install build-essential git file wget cpio unzip rsync bc libncurses-dev
git clone -b 2024.02 https://gitlab.com/buildroot.org/buildroot.git
cd buildroot
make BR2_EXTERNAL=../embedded-linux-bringup bbb_defconfig
make
```

Use `bbb_trim_defconfig` for a smaller image that boots faster.

Write it to the card. Check the device name with `lsblk` first.

```
sudo dd if=output/images/sdcard.img of=/dev/sdX bs=4M conv=fsync
```

Hold S2 while plugging in the power. Log in as `root`, no password.

## Use

```
cd /sys/bus/i2c/devices/2-0076
cat temperature pressure humidity
```

Units are 0.001 °C, Pa and 0.001 %RH.

More notes are in `docs/`.

## Author

Jayam Srivastava
