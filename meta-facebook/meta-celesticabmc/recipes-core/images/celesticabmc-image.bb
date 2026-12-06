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

require recipes-core/images/fboss-lite-image.inc

IMAGE_INSTALL += " \
    host-recovery \
    ssd-mond \
    leakage-mond \
    apml  \
    postcode-mond \
    fbmc-snapshot \
    ssifd \
    phosphor-objmgr \
    phosphor-settings-manager \
    phosphor-state-manager \
    phosphor-state-manager-bmc \
    phosphor-state-manager-chassis \
    phosphor-state-manager-host \
    phosphor-logging \
    wedge-power-status \
    amd-cpu-manager \
    nftables \
    nftables-rules \
    iptables \
    eth0.4092-ip-fix \
    amd-ras \
    libgpiod-tools \
    "
