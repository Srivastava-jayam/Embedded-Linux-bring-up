HELLO_MOD_VERSION = 1.0
HELLO_MOD_SITE = $(BR2_EXTERNAL_BBB_PATH)/package/hello-mod/src
HELLO_MOD_SITE_METHOD = local
HELLO_MOD_LICENSE = GPL-2.0

$(eval $(kernel-module))
$(eval $(generic-package))
