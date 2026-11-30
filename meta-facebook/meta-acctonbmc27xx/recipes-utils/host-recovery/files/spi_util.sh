#!/bin/sh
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

#shellcheck disable=SC1091
#shellcheck disable=SC2086
. /usr/local/bin/openbmc-utils.sh

#
# Background:
# The current design utilizes the CPLD as a temporary SPI multiplexer
# for both the IOB-FPGA and BIOS flashes.
#
# This necessitates the BMC to configure the CPLD to route the SPI lines
# to the desired device before accessing it.
#
# An alternative approach would be to leverage the CPLD
# to manage the chip select lines (CS lines) for both SPI devices.
#
# This would enable the BMC to see both the IOB flash and BIOS flash concurrently,
# eliminating the need for continual CPLD configuration.
#
# Here's an example of how CS lines could be assigned:
#
# SPI0CS0: IOB_FLASH
# SPI0CS1: BIOS_FLASH
#
# This option is not currently pursued due to several challenges:
#
# a. Kernel Driver Limitation: The existing Aspeed driver integrated
#    within the Linux kernel version 6.6 cannot read properly from devices connected to CS1.
# b. Driver Maintenance Burden: While Aspeed offers updated drivers that address this limitation,
#    incorporating them into OpenBMC-Linux necessitates backporting numerous patches,
#    which requires ongoing maintenance.
# c. Mainstream Kernel Integration Status: These updated drivers are not yet part of the standard Linux kernel,
#    introducing additional risk associated with implementing these changes.
#
# Summary:
#
# Therefore, the system adopts the same design principle employed in previous platforms,
#  which involves the CPLD acting as an SPI mux for selecting between the IOB flash and BIOS flash.
#

SPI0_MASTER="14010000.spi"
ASPEED_SMC_DRIVER_DIR="/sys/bus/platform/drivers/spi-aspeed-smc"

#
# Both come_cpld and scm_cpld are needed to select/deselect chips.
#
COMECPLD_I2C_BUS=13
COMECPLD_I2C_ADDR=0x1f
SCMCPLD_I2C_BUS=12
SCMCPLD_I2C_ADDR=0x35

#
# The chipselect and mtd labels assigned to IOB and BIOS.
#
IOB_MTD_LABEL="host-flash"
BIOS_MTD_LABEL="host-flash"

PID_FILE="/var/run/spi_util.pid"

export_spi_sel() {
    setup_gpio SPI_MUX_SEL   GPIOB6 out 0 > /dev/null
    setup_gpio IOB_FLASH_SEL GPIOL4 out 0 > /dev/null
}

unexport_spi_sel() {
    gpio_unexport IOB_FLASH_SEL > /dev/null
    gpio_unexport SPI_MUX_SEL > /dev/null
}

export_i2c_en() {
    setup_gpio BMC_I2C13_EN GPIOL0 out 0 > /dev/null
    setup_gpio BMC_I2C12_EN GPIOA1 out 0 > /dev/null
}

unexport_i2c_en() {
    gpio_unexport BMC_I2C13_EN > /dev/null
    gpio_unexport BMC_I2C12_EN > /dev/null
}

enable_cpld_access() {
    echo "Enable access of COME and SCM CPLDs.."

    export_i2c_en
    gpio_set_value BMC_I2C13_EN 1
    gpio_set_value BMC_I2C12_EN 1
}

disable_cpld_access() {
    echo "Disable access of COME and SCM CPLDs.."

    gpio_set_value BMC_I2C13_EN 0
    gpio_set_value BMC_I2C12_EN 0
    unexport_i2c_en
}

cleanup_spi() {
    echo "Restore environment.."
    # select muxing FLASH to normal mode
    # BMC GPIO: IOB_FLASH
    #              to (X) IOB_FPGA    0
    #                 ( ) BMC_SPI1    1
    gpio_set_value IOB_FLASH_SEL 0
    # BMC GPIO: BIOS_FLASH
    #               to (X) NetLake CPU 0
    #                  ( ) BMC_SPI1    1
    gpio_set_value SPI_MUX_SEL 0
    # COME CPLD: BIOS_FLASH_CS0
    #               to ( ) BMC_SPI1_CS1 0x7
    #                  ( ) BMC_SPI1_CS0 0x5
    #                  (X) SPI_PCH_CS0 0x4
    #                  ( ) SPI_PCH_CS1 0x6
    unexport_spi_sel

    i2cset -f -y "$COMECPLD_I2C_BUS" "$COMECPLD_I2C_ADDR" 0xa 0x4

    disable_cpld_access

    rm -rf /tmp/.spi_util*
    rm -f "$PID_FILE"
}

check_duplicate_process() {
    exec 2>"$PID_FILE"
    if ! flock -n 2; then
        echo "Another instance is running. Exiting!!"
        exit 1
    fi
}

select_iob_flash() {
    echo "Select IOB_FPGA flash.."

    # SCM CPLD: BMC_SPI1
    #              to (X) IOB_FPGA   0
    #                 ( ) COME_BIOS  1
    #                 ( ) PRoT       2
    i2cset -f -y "$SCMCPLD_I2C_BUS" "$SCMCPLD_I2C_ADDR" 0x34 0x0

    # BMC GPIO: IOB_FLASH
    #              to ( ) IOB_FPGA 0
    #                 (X) BMC_SPI1 1
    gpio_set_value IOB_FLASH_SEL 1
}

select_bios_flash() {
    echo "Select BIOS flash.."

    # SCM CPLD: BMC_SPI1
    #              to ( ) IOB_FPGA   0
    #                 (X) COME_BIOS  1
    #                 ( ) PRoT       2
    i2cset -f -y "$SCMCPLD_I2C_BUS" "$SCMCPLD_I2C_ADDR" 0x34 0x1

    # BMC GPIO: BIOS_FLASH
    #              to ( ) NetLake CPU 0
    #                 (X) BMC_SPI1    1
    gpio_set_value SPI_MUX_SEL 1

    # COME CPLD: BIOS_FLASH_CS0
    #               to ( ) BMC_SPI1_CS1 0x7
    #                  (X) BMC_SPI1_CS0 0x5
    #                  ( ) SPI_PCH_CS0 0x4
    #                  ( ) SPI_PCH_CS1 0x6
    i2cset -f -y "$COMECPLD_I2C_BUS" "$COMECPLD_I2C_ADDR" 0xa 0x5
}

cpu_power_off() {
    echo "Power off CPU.."

    val=$(i2cget -f -y "$SCMCPLD_I2C_BUS" "$SCMCPLD_I2C_ADDR" 0x15)
    val=$((val & ~(0x1 << 1)))
    i2cset -f -y "$SCMCPLD_I2C_BUS" "$SCMCPLD_I2C_ADDR" 0x15 "$val"

    # Hold power button pin low for 6 seconds to trigger CPU power-off.
    sleep 6

    val=$(i2cget -f -y "$SCMCPLD_I2C_BUS" "$SCMCPLD_I2C_ADDR" 0x15)
    val=$((val | (0x1 << 1)))
    i2cset -f -y "$SCMCPLD_I2C_BUS" "$SCMCPLD_I2C_ADDR" 0x15 "$val"
}

probe_flashes() {
    echo "Probe flashes.."

    echo "$SPI0_MASTER" > "${ASPEED_SMC_DRIVER_DIR}/unbind"
    sleep 1

    echo "$SPI0_MASTER" > "${ASPEED_SMC_DRIVER_DIR}/bind"
    sleep 1
}

flash_mtd_read() {
    mtd_idx="$1"
    file="$2"

    echo "Read /dev/mtd${mtd_idx} to $file..."
    flashrom -p linux_mtd:dev="$mtd_idx" -r "$file"
}

flash_mtd_erase() {
    mtd_idx="$1"

    echo "Erase /dev/mtd$mtd_idx.."
    flashrom -p linux_mtd:dev="$mtd_idx" -E
}

expand_image_file() {
    mtd_idx=$1
    file=$2

    flashsize=$(flashrom -p linux_mtd:dev=$mtd_idx | grep -i kB |
                xargs echo | cut -d '(' -f 2 | cut -d ' ' -f 0)
    targetsize=$((flashsize * 1024))
    filesize=$(stat -c%s $file)
    add_size=$((targetsize - filesize))

    if [ "$add_size" -gt 0 ]; then
        echo "Append $add_size bytes to $file.."
        dd if=/dev/zero bs="$add_size" count=1 | tr "\000" "\377" >> "$file"
    fi
}

flash_mtd_write() {
    mtd_idx=$1
    file=$2
    tmpfile="/tmp/.spi_util_image.tmp"

    echo "Copy $file to $tmpfile.."
    cp "$file" "$tmpfile"

    expand_image_file "$mtd_idx" "$tmpfile"

    echo "Write $tmpfile to /dev/mtd$mtd_idx.."
    flashrom -p linux_mtd:dev="$mtd_idx" -w "$tmpfile"
}

do_flash_io() {
    action=$1
    device=$2
    file=$3
    mtd_label=""

    enable_cpld_access
    export_spi_sel

    # Select the right flash chip
    case "$device" in
        "IOB_FPGA")
            select_iob_flash
            mtd_label="${IOB_MTD_LABEL}"
        ;;

        "COME_BIOS")
            cpu_power_off
            select_bios_flash
            mtd_label="${BIOS_MTD_LABEL}"
        ;;

        *)
            echo "Error: unsupported device <$device>!"
            exit 1
        ;;
    esac

    # Force re-probe flashes
    probe_flashes
    mtd=$(mtd_lookup_by_name "$mtd_label")
    mtd_idx=$(echo "$mtd" | sed -e 's/mtd//')
    if [ -z "$mtd_idx" ]; then
        echo "Error: unable to find <$mtd_label> mtd partition!"
        exit 1
    fi

    # Read/write/erase the flash chip
    case "$action" in
        "read")
            if [ -z "$file" ]; then
                echo "Error: <pathname> is mandatory for $action!"
                exit 1
            fi
            flash_mtd_read "$mtd_idx" "$file"
        ;;

        "write")
            if [ ! -f "$file" ]; then
                echo "Error: <$file> does not exist or is a special file"
                exit 1
            fi
            flash_mtd_write "$mtd_idx" "$file"
        ;;

        "erase")
            flash_mtd_erase "$mtd_idx"
        ;;

        *)
            echo "Error: operation <$action> is not supported!"
            exit 1
        ;;
    esac
}

usage() {
    program="$1"

    echo "Usage:"
    echo "  $program <op> <spi> <spi device> <file>"
    echo "    <op>          : read, write, erase"
    echo "    <spi>         : spi0"
    echo "    <spi0 device> : IOB_FPGA, COME_BIOS"
    echo ""
    echo "Examples:"
    echo "  $program read spi0 IOB_FPGA iofpga.bit"
    echo ""
}

#
# Main entry starts here
#
check_duplicate_process

if [ "$1" = "-h" ] || [ "$1" = "--help" ]; then
    usage "$0"
    exit 0
fi

if [ "$#" -ne 4 ] && [ "$#" -ne 5 ]; then
    echo "Error: invalid command line arguments!"
    usage "$0"
    exit 1
fi

action="$1"
spi_bus="$2"
device="$3"
image_file="$4"

if [ "$spi_bus" != "spi0" ]; then
    echo "Error: invalid spi bus: $spi_bus!"
    exit 1
fi

trap cleanup_spi INT TERM QUIT EXIT

do_flash_io "$action" "$device" "$image_file"
