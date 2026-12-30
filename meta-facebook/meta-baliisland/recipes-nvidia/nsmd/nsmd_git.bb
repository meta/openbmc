SUMMARY = "Nvidia System Management Tool (nsmtool)"
DESCRIPTION = "Nvidia System Management requester CLI tool for OpenBMC"

PR = "r1"
PV = "0.1+git${SRCPV}"

LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=86d3f3a95c324c9479bd8986968f4327"

inherit meson pkgconfig python3native

PROVIDES += "nsmtool"
RPROVIDES:${PN} += "nsmtool"

DEPENDS += " \
    cli11 \
    function2 \
    nlohmann-json \
    openssl \
    phosphor-dbus-interfaces \
    phosphor-logging \
    ${PYTHON_PN}-sdbus++-native \
    sdbusplus \
    sdeventplus \
    systemd \
"

EXTRA_OEMESON += " \
    -Daccelerator-dbus=disabled \
    -Denable-dot=enabled \
    -Denable-in-kernel-mctp=enabled \
    -Denable-netir-dump=disabled \
    -Dmockup-responder=disabled \
    -Dnvidia-manager-ready-csm=disabled \
    -Dreset-metrics=enabled \
    -Dshmem=disabled \
    -Dtests=disabled \
"

SRC_URI = " \
    file://SecurityCommon-common.hpp \
    file://libmctp-externals.h \
    git://github.com/NVIDIA/nsmd.git;protocol=https;branch=develop \
"
SRCREV = "08d21655b2d24c5104d1e398c5f45f2a7f07ba7b"

do_configure:prepend() {
    # Only build libnsm and nsmtool (skip services and nsmd daemon)
    sed -i "/subdir('services')/d; /subdir('nsmd')/d" "${S}/meson.build"

    cp "${UNPACKDIR}/libmctp-externals.h" "${S}/common/libmctp-externals.h"
    secdir="${S}/common/xyz/openbmc_project/Software/SecurityCommon"
    mkdir -p "${secdir}"
    cp "${UNPACKDIR}/SecurityCommon-common.hpp" "${secdir}/common.hpp"
}
