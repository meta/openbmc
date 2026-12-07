FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-storage-Use-contained_by-association-for-Drive-chass.patch \
"
