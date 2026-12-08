################################################################################
#
# rescue-key
#
################################################################################

RESCUE_KEY_VERSION = 1.0
RESCUE_KEY_SITE = $(BR2_EXTERNAL_RESCUE_PATH)/package/tools/rescue-key/src
RESCUE_KEY_SITE_METHOD = local

define RESCUE_KEY_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -std=gnu99 -Wall \
		-o $(@D)/rescue-key $(@D)/rescue-key.c
endef

define RESCUE_KEY_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/rescue-key $(TARGET_DIR)/usr/bin/rescue-key
endef

$(eval $(generic-package))
