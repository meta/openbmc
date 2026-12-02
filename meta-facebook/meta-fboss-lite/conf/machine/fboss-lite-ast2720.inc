#@TYPE: Machine
#@NAME: FBOSS-Lite
#@DESCRIPTION: Machine configuration for Facebook FBOSS-Lite

require conf/machine/include/ast2700.inc
require conf/machine/include/fb-fboss.inc
require conf/machine/include/mtd-ubifs.inc
require conf/machine/include/tpm2.inc

PREFERRED_PROVIDER_virtual/bootloader = "u-boot-aspeed-sdk"
PREFERRED_PROVIDER_u-boot = "u-boot-aspeed-sdk"
PREFERRED_VERSION_u-boot-aspeed-sdk = "v2023.10%"
PREFERRED_PROVIDER_u-boot-fw-utils = "libubootenv"

BBMASK:append = " common/lfopenbmc/zephyrcore/"

#
# Boot chain: BootMCU (Zephyr on RISC-V Ibex)
#
PREFERRED_PROVIDER_virtual/bootmcu = "zephyr-aspeed-bootmcu"
BOOTMCU_FW_BINARY = "ast2700-mcu-runtime.bin"
ZEPHYR_BOARD_BOOTMCU = "ast2700_evb/ast2700/bootmcu"

# Manifest stage-1 firmware
MACHINE_FEATURES:append = " ast-ssp ast-tsp"
MACHINEOVERRIDES .= ":ast-ssp:ast-tsp"
PREFERRED_PROVIDER_virtual/ssp = "zephyr-aspeed-ssp"
PREFERRED_PROVIDER_virtual/tsp = "zephyr-aspeed-tsp"
ZEPHYR_BOARD_SSP = "ast2700_evb/ast2700/ssp_tsp"
ZEPHYR_BOARD_TSP = "ast2700_evb/ast2700/tsp"

PREFERRED_VERSION_zephyr-sdk-native = "0.16.9"
PREFERRED_VERSION_zephyr-kernel ??= "3.7.0"

ZEPHYR_TOOLCHAIN_VARIANT = "zephyr"
CALIPTRA_MANIFEST_FLASH_IMAGE = "ast2700-manifest-flash.bin"

PREFERRED_VERSION_wedge-eeprom = "0.2"
PREFERRED_VERSION_libwedge-eeprom = "0.2"

EXTRA_IMAGE_FEATURES:append = " image-meta"

MACHINE_ESSENTIAL_EXTRA_RDEPENDS += "kernel-module-i2c-dev-sysfs"

IMAGE_CLASSES:append = " image_types_phosphor_aspeed_g7"
