FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-Control-Host-Add-SOCReset-interface.patch \
    "
