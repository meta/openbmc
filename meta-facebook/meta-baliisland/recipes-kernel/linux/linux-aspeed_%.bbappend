FILESEXTRAPATHS:prepend := "${THISDIR}/linux-aspeed:"

SRC_URI:append = " \
    file://baliisland-local.cfg \
    file://0500-ARM-dts-aspeed-baliisland-DTS-create.patch \
    file://1001-ARM-dts-aspeed-baliisland-Add-SSIF-DTS-properties.patch \
    file://1002-ARM-dts-aspeed-baliisland-Add-CP2112-and-downstream-IOEXP.patch \
    file://1003-ARM-dts-aspeed-baliisland-enable-i2c-slave-timeout.patch \
    file://1004-mctp-usb-add-DSP0283-v1.2-protocol-2-support.patch \
    file://1005-ARM-dts-aspeed-baliisland-use-clock-frequency-for-I2.patch \
"
