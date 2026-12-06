# Apache License 2.0
# Copyright (c) 2020, Advanced Micro Devices, Inc.
# All rights reserved.
# github.com/AMDESE/amd-bmc-ras.git;
# 96358998d5e83d968332885112166a6dbfd21c74 Commits on Nov 5, 2025

SUMMARY = "AMD RAS application to handle RAS errors from BMC"
DESCRIPTION = "The applications harvests and handles the RAS errors from the processor"

LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=86d3f3a95c324c9479bd8986968f4327"

FILESEXTRAPATHS:prepend := "${THISDIR}/files:${THISDIR}:"
inherit meson
inherit pkgconfig
inherit systemd

def get_service(d):
    return "com.amd.crashdump.service"
SYSTEMD_SERVICE:${PN} = "${@get_service(d)}"

# SRC_URI = "git://github.com/AMDESE/amd-bmc-ras.git;branch=main;protocol=https \
#           file://com.amd.crashdump.conf \
#          "
# SRCREV = "${AUTOREV}"

SRC_URI = " \
    file://amd-ras \
    file://com.amd.crashdump.conf \
"
PV = "0.1-9635899"
S = "${UNPACKDIR}/amd-ras"

DEPENDS += "\
    apml \
    i2c-tools \
    phosphor-dbus-interfaces \
    phosphor-logging \
    libgpiod \
    boost \
    sdbusplus \
    nlohmann-json \
"
CXXFLAGS:append = " -DFRG_POC"
do_install:append() {
    install -d ${D}${datadir}/dbus-1/system.d

    if [ -f "${UNPACKDIR}/com.amd.crashdump.conf" ]; then
        install -m 0644 ${UNPACKDIR}/com.amd.crashdump.conf ${D}${datadir}/dbus-1/system.d/
    else
        install -m 0644 ${WORKDIR}/com.amd.crashdump.conf ${D}${datadir}/dbus-1/system.d/
    fi
}

FILES:${PN} += "\
    ${systemd_unitdir}/system/com.amd.crashdump.service \
    ${datadir}/dbus-1/system.d/com.amd.crashdump.conf \
"
