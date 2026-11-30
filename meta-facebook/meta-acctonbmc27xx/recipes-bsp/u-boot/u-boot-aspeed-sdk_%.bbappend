FILESEXTRAPATHS:prepend := "${THISDIR}/files:"


SRC_URI:append:acctonbmc27xx = " \
    file://0001-ARM-dts-add-Facebook-acctonbmc27xx.patch \
    file://0002-ARM64-Aspeed2700-add-a-config-for-WDTA-timer-reload-.patch \
    file://acctonbmc27xx.cfg \
    file://u-boot-env-ast2700-spi.txt \
"

do_compile:prepend:acctonbmc27xx() {
    printf ' %s\n' "${OPENBMC_VERSION}" > "${S}/.scmversion"
    printf ' %s\n' "${OPENBMC_VERSION}" > "${B}/.scmversion"
}

# Build the initial SPI-NOR environment image.  This supplies the console
# settings on a freshly programmed/reset environment instead of relying on
# U-Boot's compiled-in defaults alone.
UBOOT_ENV_SIZE:acctonbmc27xx = "0x10000"
UBOOT_ENV:acctonbmc27xx = "u-boot-env"
UBOOT_ENV_SUFFIX:acctonbmc27xx = "bin"
UBOOT_ENV_TXT:acctonbmc27xx = "u-boot-env-ast2700-spi.txt"
