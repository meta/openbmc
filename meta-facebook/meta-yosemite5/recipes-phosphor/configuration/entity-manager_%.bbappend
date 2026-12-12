FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-configurations-revise-CX7-NIC-configuration.patch \
    file://0002-configurations-revise-200G-BRCM-NIC-configuration.patch \
    file://0003-configurations-yosemite5-add-PowerState-to-MCTPI2CTa.patch \
    file://0004-configurations-yosemite5-add-Item.Drive-interface.patch \
    file://0005-configurations-yosemite5-add-ErrorRetryDelay-for-SSD.patch \
    file://0006-configurations-yosemite5-Add-CXL-CCI-device.patch \
"
