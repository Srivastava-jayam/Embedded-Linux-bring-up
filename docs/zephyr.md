# Same sensor on Zephyr and Linux

Compared with the driver in `zephyr-sensor-node`. Both do the same thing to the
chip: check the ID, reset, load the calibration, then take one forced
measurement at x1 per reading. The compensation maths is the same too.

| | Zephyr | Linux |
| --- | --- | --- |
| Devicetree | compiled into C macros | read at boot from the `.dtb` |
| Matching | `DT_DRV_COMPAT` at build time | `of_match_table` at run time |
| Start | `init` function at a fixed level | `probe` when the device is found |
| Driver code | linked into the firmware | separate `.ko`, can be unloaded |
| Memory | static struct per device | `devm_kzalloc` in `probe` |
| I2C | `i2c_burst_read_dt` | `i2c_smbus_read_i2c_block_data` |
| Waiting | `k_msleep` | `usleep_range` |
| Two readers at once | left to the application | mutex in the driver |
| Reading a value | `sensor_sample_fetch`, `sensor_channel_get` | `cat` a file |
| Result | `struct sensor_value` | text |

On Zephyr one fetch gives all three values. Here every file read starts its own
measurement, so three `cat` calls are three samples about 10 ms apart or more.

Changing the address means a rebuild and flash on Zephyr. On Linux only the
`.dtb` on the boot partition changes.
