# University of Illinois/NCSA Open Source License
#
# Copyright (c) 2020, Advanced Micro Devices, Inc.
# All rights reserved.
# github.com/amd/esmi_oob_library.git
# 6b9afd421f466e71fcf85fe30dcbb4901ed9ae91 Commits on Nov 9, 2026

SUMMARY = "APML Library"
DESCRIPTION = "APML Library"

LICENSE = "NCSA"
LIC_FILES_CHKSUM = "file://License.txt;md5=a53f186511a093774907861d15f7014c"

# SRC_URI = "git://github.com/amd/esmi_oob_library.git;branch=master;protocol=https"
# SRCREV = "${AUTOREV}"

SRC_URI = "file://apml"
PV = "5.11.3-6b9afd4"
S = "${UNPACKDIR}/apml"
inherit pkgconfig cmake
# Specify any options you want to pass to cmake using EXTRA_OECMAKE:
EXTRA_OECMAKE = ""
CFLAGS:append = " -DFIRERANGE_CPU"
do_install:append() {
    install -d ${D}${includedir}/linux
    install -m 0644 ${S}/include/linux/amd-apml.h ${D}${includedir}/linux/
    install -m 0644 ${S}/include/esmi_oob/apml.h ${D}${includedir}/
}