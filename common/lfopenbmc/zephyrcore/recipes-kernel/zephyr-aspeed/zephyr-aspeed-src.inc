# Refer to meta-zephyr/meta-zephyr-core/recipes-kernel/zephyr-kernel/zephyr-kernel-src-x.x.x.inc
# creating this file

ZEPHYR_BRANCH = "main"
SRCREV_zephyr = "fbe7a22abedfb04820714736a8038bb6af8c9751"

SRC_URI_ZEPHYR = "git://github.com/zephyrproject-rtos/zephyr;protocol=https"

SRC_URI = "\
    ${SRC_URI_ZEPHYR};name=zephyr;branch=${ZEPHYR_BRANCH};destsuffix=${S}/zephyr \
"

ZEPHYR_MODULES = ""

# Override meta-zephyr default image naming
ZEPHYR_IMAGE_LINK_NAME = "${PN}"

INSANE_SKIP:${PN} += "arch"

INHIBIT_SYSROOT_STRIP = "1"
INHIBIT_PACKAGE_STRIP = "1"
INHIBIT_PACKAGE_DEBUG_SPLIT = "1"
