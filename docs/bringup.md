# Bring-up

One change at a time, saving the boot log after each.

The serial cable goes on J1: GND to pin 1, TX to pin 4, RX to pin 5. If the
BME280 breakout uses address `0x77`, change it in `board/bbb-bme280.dts`.

## Saving a boot log

On the PC, with the board off:

```
sudo apt install grabserial
mkdir -p logs
grabserial -d /dev/ttyUSB0 -b 115200 -t -m "U-Boot SPL" -q "bbb sensor board" -o logs/base.txt
```

Then power the board. Times start at the first U-Boot line and the log stops at
the login banner, so the last timestamp is the boot time. Do the same with the
trimmed image to compare.

## Steps

1. Boot the standard Debian image from beagleboard.org. If this fails, the
   problem is the board, cable or supply.
2. Boot the image from this repo.
3. Check that the sensor answers. `76` means it is there, `UU` means a driver
   already has it.

   ```
   rmmod bme280_sysfs
   i2cdetect -y -r 2
   ```

4. Load the empty module and look for its message.

   ```
   modprobe hello
   dmesg | tail -n 1
   rmmod hello
   ```

5. Load the sensor module and read the files.

   ```
   modprobe bme280_sysfs
   cat /sys/bus/i2c/devices/2-0076/temperature
   ```

6. Build `bbb_trim_defconfig` and time it again.

## Boot chain

| Stage | File | Job |
| --- | --- | --- |
| ROM | in the chip | finds `MLO` on the first FAT partition |
| SPL | `MLO` | sets up the DDR, loads U-Boot |
| U-Boot | `u-boot.img` | loads the kernel and devicetree, sets the command line |
| Kernel | `zImage`, `bbb-bme280.dtb` | starts drivers, mounts partition 2 |
| Init | BusyBox | runs `/etc/init.d`, mdev loads the module, login |

## Problems

**Nothing on the console.** Swap TX and RX. If U-Boot prints but the kernel does
not, check the console name. It has to be `ttyS0`; the `omap2plus` config still
says `ttyO2`, so the command line in `board/uboot.config` overrides it.

**The old system boots.** It started from eMMC. Hold S2 while connecting power,
a reset is not enough.

**The driver never loads.** Compare the two names:

```
cat /sys/bus/i2c/devices/2-0076/of_node/compatible
modinfo bme280_sysfs
```

**`chip id 0x58`.** The breakout has a BMP280, which has no humidity sensor.

**`invalid module format`.** The module was built for another kernel. Rebuild it
with `make bme280-sysfs-rebuild all`.

**`Loading Environment from FAT... ` prints a warning.** Normal on a new card,
there is no saved environment yet.
