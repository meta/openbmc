# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This program file is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation; version 2 of the License.
#
# This program is distributed in the hope that it will be useful, but WITHOUT
# ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
# for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program in a file named COPYING; if not, write to the
# Free Software Foundation, Inc.,
# 51 Franklin Street, Fifth Floor,
# Boston, MA 02110-1301 USA
# https://github.com/amd/apml_modules
# 397b3ae19145fc96788637a566c65ea5e3f54148 Commits on Oct 30, 2026

SUMMARY = "apml modules drivers"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://COPYING;md5=12f884d2ae1ff87c09e5b7ccc2c4ca7e"
# SRC_URI = "git://github.com/amd/apml_modules.git;branch=master;protocol=https"
# SRCREV = "${AUTOREV}"

LOCAL_URI = " \
    file://apml-modules \
    "
inherit module kernel_extra_headers_export

PR = "r0"
PV = "0.1-397b3ae"

S = "${UNPACKDIR}/apml-modules"
EXTRA_OEMAKE:append = " KCFLAGS='-DFIRERANGE_CPU'"

DEPENDS += "kernel-module-i2c-dev-sysfs"
RDEPENDS:${PN} += "kernel-module-i2c-dev-sysfs"