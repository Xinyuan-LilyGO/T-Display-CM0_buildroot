################################################################################
#
# lvgl-phone-gesture
#
################################################################################

LVGL_PHONE_GESTURE_VERSION = 1.0.0
LVGL_PHONE_GESTURE_SITE = $(realpath $(BR2_EXTERNAL_LVGL_PHONE_GESTURE_PATH)/../..)
LVGL_PHONE_GESTURE_SITE_METHOD = local
LVGL_PHONE_GESTURE_LICENSE = MIT
LVGL_PHONE_GESTURE_LICENSE_FILES = LICENSE
LVGL_PHONE_GESTURE_CONF_OPTS = -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF

define LVGL_PHONE_GESTURE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/buildroot-build/lvgl-phone-gesture $(TARGET_DIR)/usr/bin/lvgl-phone-gesture
endef

define LVGL_PHONE_GESTURE_INSTALL_INIT_SYSTEMD
	$(INSTALL) -D -m 0644 $(LVGL_PHONE_GESTURE_PKGDIR)/lvgl-phone-gesture.service $(TARGET_DIR)/usr/lib/systemd/system/lvgl-phone-gesture.service
	$(INSTALL) -d $(TARGET_DIR)/usr/lib/systemd/system/multi-user.target.wants
	ln -sf ../lvgl-phone-gesture.service $(TARGET_DIR)/usr/lib/systemd/system/multi-user.target.wants/lvgl-phone-gesture.service
endef

$(eval $(cmake-package))
