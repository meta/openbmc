FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-expose-count-metrics-in-chassis-Sensors.patch \
"
