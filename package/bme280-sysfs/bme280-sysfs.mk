BME280_SYSFS_VERSION = 1.0
BME280_SYSFS_SITE = $(BR2_EXTERNAL_BBB_PATH)/package/bme280-sysfs/src
BME280_SYSFS_SITE_METHOD = local
BME280_SYSFS_LICENSE = GPL-2.0

$(eval $(kernel-module))
$(eval $(generic-package))
