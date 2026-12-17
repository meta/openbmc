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
  fio \
  flashrom \
  ipmitool \
  kcsd \
  ssifd \
  libcpldupdate-dll-ioctl \
  fbmc-snapshot \
  "

remove_systemd_osc_context() {
  rm -f ${IMAGE_ROOTFS}${sysconfdir}/profile.d/80-systemd-osc-context.sh
  rm -f ${IMAGE_ROOTFS}${libdir}/systemd/profile.d/80-systemd-osc-context.sh
  # This prevents systemd from recreating the symlink at runtime
  rm -f ${IMAGE_ROOTFS}${libdir}/tmpfiles.d/20-systemd-osc-context.conf
}

ROOTFS_POSTPROCESS_COMMAND += "remove_systemd_osc_context${FB_IMGCMD_SEP} "
