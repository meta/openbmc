# Copyright 2026-present Facebook. All Rights Reserved.

SUMMARY = "Nvidia NSM Utility Tool"
PR = "r1"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://${COREBASE}/meta/files/common-licenses/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

S = "${UNPACKDIR}/sources"

LOCAL_URI += " \
    file://nv-devmode \
    "

RDEPENDS:${PN} += " bash"

SYSTEMD_PACKAGES = "${PN}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${UNPACKDIR}/nv-devmode ${D}${bindir}/nv-devmode
}
