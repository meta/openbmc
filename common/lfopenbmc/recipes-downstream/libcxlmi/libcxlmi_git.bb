SUMMARY = "CXL Management Interface library"
DESCRIPTION = "Library for sending CXL CCI and FM-API commands over MCTP"
HOMEPAGE = "https://github.com/computexpresslink/libcxlmi"
LICENSE = "LGPL-2.1-or-later"
LIC_FILES_CHKSUM = "file://LICENSE;md5=7ebbbbd13a95276357fa2e9e5ce8d321"

DEPENDS = "dbus"

SRC_URI = "git://github.com/computexpresslink/libcxlmi.git;branch=main;protocol=https"
SRCREV = "b0d14c815aa88429f9b887e6e7ad3daaf2fe7570"
PV = "0.0.1+git"

inherit meson pkgconfig

EXTRA_OEMESON = "-Dtests=false -Dlibdbus=enabled -Dmctpd=codeconstruct"

# The library has no soversion, so ship libcxlmi.so in the runtime package.
FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/libcxlmi.so"
INSANE_SKIP:${PN} += "dev-so"
