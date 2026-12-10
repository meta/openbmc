FILESEXTRAPATHS:prepend := "${THISDIR}/linux-aspeed:"
SRC_URI += " \
    file://1000-ARM-dts-aspeed-bletchley-enable-PWM-and-TACH-support.patch \
    file://bletchley-local.cfg \
"
