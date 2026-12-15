# aspeed-zephyr-project bootmcu
SRC_URI_ASPEED_ZEPHYR_PROJECT = "gitsm://github.com/AspeedTech-BMC/aspeed-zephyr-project;protocol=https"
ASPEED_ZEPHYR_PROJECT_BRANCH ??= "aspeed-dev-mainline"
ASPEED_ZEPHYR_PROJECT_NOBRANCH ??= "0"

SRCREV_app = "c39efb958ed4c19e60e2fb3505b6dd186388959d"

SRC_URI += "\
    ${SRC_URI_ASPEED_ZEPHYR_PROJECT};name=app;branch=${ASPEED_ZEPHYR_PROJECT_BRANCH};destsuffix=${S}/aspeed-zephyr-project;nobranch=${ASPEED_ZEPHYR_PROJECT_NOBRANCH} \
"

# Load the "mainline" module for building with upstream Zephyr.
ZEPHYR_MODULES:append = "\
${S}/aspeed-zephyr-project/mainline\;\
"
# Add the *_mainline.conf / *_mainline.overlay board files
EXTRA_OECMAKE:append = " -DFILE_SUFFIX=mainline"

ZEPHYR_SRC_DIR ??= "${S}/aspeed-zephyr-project/apps/mcu-runtime"
