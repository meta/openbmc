FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

require u-boot-version-override.inc

SRC_URI:append:openbmc-fb-lf = " \
    file://0100-ARM-uboot-dts-add-facebook-common-dts.patch \
    file://0500-ram-aspeed-ast2700-fix-the-DRAM-size-with-ECC-enable.patch \
    file://wdta-timer.cfg \
"
