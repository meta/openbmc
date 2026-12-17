# Copyright 2020-present Facebook. All Rights Reserved.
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

FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

LOCAL_URI += " \
    file://setup-fan.sh \
    file://setup-fsc-config.sh \
    file://FSC_GC2_DVT_default_zone0.fsc \
    file://FSC_GC2_Type5_DVT_v1_zone0.fsc \
    file://FSC_GC2_Type5_DVT_AVC_v1_config.json \
    file://FSC_GC2_Type5_DVT_DELTA_v1_config.json \
    file://FSC_GC2_Type5_DVT_NIDEC_v1_config.json \
    file://FSC_GC2_Type5_DVT_SUNON_v1_config.json \
    file://FSC_GC2_Type7_DVT_v1_zone0.fsc \
    file://FSC_GC2_Type7_DVT_AVC_v1_config.json \
    file://FSC_GC2_Type7_DVT_DELTA_v1_config.json \
    file://FSC_GC2_Type7_DVT_NIDEC_v1_config.json \
    file://FSC_GC2_Type7_DVT_SUNON_v1_config.json \
    file://fsc_board.py \
    file://set_default_fan_table.py \
    "

FSC_CONFIG += "FSC_GC2_Type5_DVT_AVC_v1_config.json \
               FSC_GC2_Type5_DVT_DELTA_v1_config.json \
               FSC_GC2_Type5_DVT_NIDEC_v1_config.json \
               FSC_GC2_Type5_DVT_SUNON_v1_config.json \
               FSC_GC2_Type7_DVT_AVC_v1_config.json \
               FSC_GC2_Type7_DVT_DELTA_v1_config.json \
               FSC_GC2_Type7_DVT_NIDEC_v1_config.json \
               FSC_GC2_Type7_DVT_SUNON_v1_config.json \
              "

FSC_ZONE_CONFIG += "FSC_GC2_DVT_default_zone0.fsc \
                    FSC_GC2_Type5_DVT_v1_zone0.fsc \
                    FSC_GC2_Type7_DVT_v1_zone0.fsc \
                   "

FSC_BIN_FILES += "setup-fsc-config.sh \
                  set_default_fan_table.py \
                 "

FSC_INIT_FILE += "setup-fan.sh"
