################################################################################
#
# weston-rotate-control
#
################################################################################

WESTON_ROTATE_CONTROL_VERSION = 1.0.0
WESTON_ROTATE_CONTROL_SITE = $(BR2_EXTERNAL_CM0LITE_PATH)/package/weston-rotate-control/src
WESTON_ROTATE_CONTROL_SITE_METHOD = local
WESTON_ROTATE_CONTROL_LICENSE = MIT
WESTON_ROTATE_CONTROL_LICENSE_FILES = LICENSE
WESTON_ROTATE_CONTROL_DEPENDENCIES = weston

$(eval $(meson-package))
