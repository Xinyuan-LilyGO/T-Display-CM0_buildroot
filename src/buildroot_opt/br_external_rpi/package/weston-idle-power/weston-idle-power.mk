################################################################################
#
# weston-idle-power
#
################################################################################

WESTON_IDLE_POWER_VERSION = 1.0.0
WESTON_IDLE_POWER_SITE = $(BR2_EXTERNAL_CM0LITE_PATH)/package/weston-idle-power/src
WESTON_IDLE_POWER_SITE_METHOD = local
WESTON_IDLE_POWER_LICENSE = MIT
WESTON_IDLE_POWER_LICENSE_FILES = LICENSE
WESTON_IDLE_POWER_DEPENDENCIES = weston

$(eval $(meson-package))
