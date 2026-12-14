FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-oemcommands-pack-BtpprData-to-match-BIOS-layout.patch \
    file://0002-oemcommands-keep-boot-time-PPR-indexes-stable-across-SET_PPR.patch \
"
