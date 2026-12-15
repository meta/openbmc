#!/bin/bash
#
# Copyright (c) Meta Platforms, Inc. and affiliates. (http://www.meta.com)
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
#

# shellcheck disable=SC1091
# shellcheck disable=SC2235
. /usr/local/bin/openbmc-utils.sh

trap handle_signal INT TERM QUIT

# mdio prints in the format
# "Write to PHY 0x12.0x0, value is 0x9a00"
# "Read from PHY 0x12.0x1, value is 0x4e09"
MDIO_READ_PATTERN_DETECT="^Read .* value is 0x[a-fA-F0-9]*$"
MDIO_READ_PATTERN_EXTRACT="^Read .* value is (0x[a-fA-F0-9]*)$"

# Global variable to stack tabs for formatting
tab=""

# Global 1 registers, through oob-mdio-util.sh's port addressing (device
# 0x10 + port, so "port" 11 is Global 1 at 0x1B).
G1_PORT=11
G1_STATS_OP=0x1d
G1_STATS_HI=0x1e
G1_STATS_LO=0x1f
STATS_BUSY=0x8000
# Stats operations, as in Linux mv88e6xxx (mv88e6320_g1_stats_snapshot): the
# port's counters are captured (port + 1 in bits 9:5), then read one at a
# time. Neither clears the counters.
STATS_CAPTURE_PORT=0xdc00
STATS_READ_CAPTURED=0xcc00
# in_fcs_err: frames received by the port with a bad FCS
STAT_IN_FCS_ERR=0x1d

usage() {
    echo "Read 88E6321 (oob switch) port status registers"
    echo ""
    echo "# To dump all port status"
    echo "oob-status.sh"
    echo "# To dump port status for ports in 0, 1, 2, 3, 4, 5, 6"
    echo "oob-status.sh [Port(s)]"
    echo "# To print only link status"
    echo "oob-status.sh link_status [Port(s)]"
    echo "# To print only link speed"
    echo "oob-status.sh link_speed [Port(s)]"
    echo "# To print link status, speed and RX FCS errors, one line per port"
    echo "oob-status.sh all [Port(s)]"
    echo ""
    echo "Example:"
    echo ""
    echo "oob-status.sh link_status 0 3"
    echo "Link Status:"
    echo "	Port 0: Link Up"
    echo "	Port 3: Link Up"

}

handle_signal() {
    echo "Exiting because of signal" >&2
    exit 1
}

check_sts_args() {
    # Convert arguments to port numbers
    local port
    ret="$*"
    if [ $# -lt 1 ]; then
       # No arguments: do all ports
       ret="0 1 2 3 4 5 6"
    else
        for port in "$@"; do
            if [ "$port" -lt 0 ] || [ "$port" -gt 6 ]; then
                echo "Invalid port $port"
                exit 1
            fi
        done
    fi
    echo "$ret"
}

do_read_lnksts() {
    local result ports port val
    ports="$*"

    printf "%sLink status:\n" "$tab"
    tab="	$tab"

    for port in $ports; do
        port=${port^^}
        result=$(oob-mdio-util.sh read "$port" 0x0 \
            | grep -e "$MDIO_READ_PATTERN_DETECT" \
            | sed -E "s/$MDIO_READ_PATTERN_EXTRACT/\1/")
        val=$(( (result >> 11) & 0x1 ))
        case "$val" in
            0)
                link_state="Link Down"
                ;;
            1)
                link_state="Link Up  "
                ;;
        esac
        printf "%sPort: %s - %s\n" "$tab" "$port" "$link_state"
    done
    tab=${tab:1}
}

do_read_spdsts() {
    local result ports port val
    ports="$*"

    printf "%sLink speed:\n" "$tab"
    tab="	$tab"

    for port in $ports; do
        port=${port^^}
        result=$(oob-mdio-util.sh read "$port" 0x0 \
            | grep -e "$MDIO_READ_PATTERN_DETECT" \
            | sed -E "s/$MDIO_READ_PATTERN_EXTRACT/\1/")
        val=$(( (result >> 10) & 0x1 ))
        case "$val" in
            0)
                duplex="half-duplex"
                ;;
            1)
                duplex="full-duplex"
                ;;
        esac

        val=$(( (result >> 8) & 0x3 ))
        case "$val" in
            0)
                speed="10   Mb/s"
                ;;
            1)
                speed="100  Mb/s"
                ;;
            2)
                speed="1000 Mb/s"
                ;;
        esac
        printf "%sPort: %s - %s %s \n" "$tab" "$port" "$speed" "$duplex"
    done
    tab=${tab:1}
}

# $1: port, $2: register. Prints the value, or nothing if the read failed.
mdio_val() {
    oob-mdio-util.sh read "$1" "$2" \
        | sed -nE "s/$MDIO_READ_PATTERN_EXTRACT/\1/p"
}

# $1: Global 1 stats operation. Returns once the switch has completed it.
stats_op() {
    local val _
    oob-mdio-util.sh write "$G1_PORT" "$G1_STATS_OP" \
        "$(printf "0x%04x" "$1")" > /dev/null || return 1
    for _ in 1 2 3 4 5; do
        val=$(mdio_val "$G1_PORT" "$G1_STATS_OP")
        [ -n "$val" ] && [ $(( val & STATS_BUSY )) -eq 0 ] && return 0
    done
    return 1
}

# $1: port. Prints its in_fcs_err counter, or NA if it can't be read.
read_in_fcs_err() {
    local hi="" lo=""
    if stats_op $(( STATS_CAPTURE_PORT | (($1 + 1) << 5) )) &&
        stats_op $(( STATS_READ_CAPTURED | STAT_IN_FCS_ERR )); then
        hi=$(mdio_val "$G1_PORT" "$G1_STATS_HI")
        lo=$(mdio_val "$G1_PORT" "$G1_STATS_LO")
    fi
    if [ -n "$hi" ] && [ -n "$lo" ]; then
        echo $(( (hi << 16) | lo ))
    else
        echo NA
    fi
}

# "oob-status.sh all [Port(s)]": one line per port, e.g.
# port=0 status=up speed_mbps=1000 in_fcs_err=0
# speed_mbps is 0 when the link is down.
print_all() {
    local ports port val status speed fcs
    ports=$(check_sts_args "$@") || { echo "$ports" >&2; return 1; }
    for port in $ports; do
        val=$(mdio_val "$port" 0x0)  # Port Status
        if [ -z "$val" ]; then
            status=unknown; speed=NA
        elif [ $(( (val >> 11) & 0x1 )) -eq 1 ]; then
            status=up
            case $(( (val >> 8) & 0x3 )) in
                0) speed=10 ;;
                1) speed=100 ;;
                2) speed=1000 ;;
                *) speed=NA ;;
            esac
        else
            status=down; speed=0
        fi
        fcs=$(read_in_fcs_err "$port")
        printf "port=%s status=%s speed_mbps=%s in_fcs_err=%s\n" \
            "$port" "$status" "$speed" "$fcs"
    done
}

read_lnksts() {
    ports=$(check_sts_args "$@")
    do_read_lnksts "$ports"
}

read_spdsts() {
    ports=$(check_sts_args "$@")
    do_read_spdsts "$ports"
}

read_status() {
    ports=$(check_sts_args "$@")
    printf "%sStatus:\n" "$tab"
    tab="	$tab"
    do_read_lnksts "$ports"
    do_read_spdsts "$ports"
    tab=${tab:1}
}

# Only allow one instance of script to run at a time.
script=$(realpath "$0")
exec 100< "$script"
flock -n 100 || { echo "ERROR: $0 already running" && exit 1; }

command="$1"

case "$command" in
    link_status)
        shift
        read_lnksts "$@"
        ;;
    link_speed)
        shift
        read_spdsts "$@"
        ;;
    all)
        shift
        print_all "$@"
        ;;
    "--help")
        usage
        exit 1
        ;;
    *)
        read_status "$@"
        ;;
esac
