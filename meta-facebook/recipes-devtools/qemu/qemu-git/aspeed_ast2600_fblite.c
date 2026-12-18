/*
 * Facebook BMC-Lite (AST2620) BMC machines
 *
 * The BMC-Lite platforms share one SoC, flash, NIC and U-Boot
 * configuration; they differ only in the console UART and in which EEPROMs
 * and CPLDs sit on the BMC I2C buses. The I2C devices follow each
 * platform's setup_i2c.sh and wedge-eeprom eeprom.json in
 * meta-facebook/meta-<platform>.
 *
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/arm/aspeed.h"
#include "hw/arm/aspeed_soc.h"
#include "hw/nvram/eeprom_at24c.h"
#include "hw/sensor/tmp105.h"

#define FBLITE_BMC_HW_STRAP1    0x00000000
#define FBLITE_BMC_HW_STRAP2    0x00000000
#define FBLITE_BMC_RAM_SIZE     (2 * GiB)

/*
 * Meta EEPROM v5/v6 images. Each carries the BMC MAC that the QEMU `start`
 * script gives the guest NIC (00:11:11:11:11:11), so eth0_mac_fixup leaves
 * the interface alone.
 */
static const uint8_t fblite_tahan_chassis[] = {
    0xfb, 0xfb, 0x06, 0xff, 0x01, 0x0a, 0x54, 0x41, 0x48, 0x41, 0x4e, 0x38,
    0x30, 0x30, 0x42, 0x43, 0x02, 0x08, 0x32, 0x30, 0x30, 0x30, 0x30, 0x30,
    0x30, 0x30, 0x03, 0x08, 0x51, 0x45, 0x4d, 0x55, 0x30, 0x30, 0x30, 0x30,
    0x04, 0x0c, 0x51, 0x45, 0x4d, 0x55, 0x2d, 0x50, 0x43, 0x42, 0x41, 0x30,
    0x30, 0x31, 0x05, 0x0c, 0x51, 0x45, 0x4d, 0x55, 0x2d, 0x50, 0x43, 0x42,
    0x30, 0x30, 0x30, 0x31, 0x06, 0x0d, 0x51, 0x45, 0x4d, 0x55, 0x2d, 0x4f,
    0x44, 0x4d, 0x2d, 0x50, 0x43, 0x42, 0x41, 0x07, 0x0d, 0x51, 0x45, 0x4d,
    0x55, 0x4f, 0x44, 0x4d, 0x53, 0x4e, 0x30, 0x30, 0x30, 0x31, 0x08, 0x01,
    0x02, 0x09, 0x01, 0x01, 0x0a, 0x01, 0x00, 0x0b, 0x0d, 0x51, 0x45, 0x4d,
    0x55, 0x53, 0x4e, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x31, 0x0c, 0x04,
    0x51, 0x45, 0x4d, 0x55, 0x0d, 0x08, 0x32, 0x30, 0x32, 0x36, 0x31, 0x31,
    0x33, 0x30, 0x0e, 0x04, 0x51, 0x45, 0x4d, 0x55, 0x0f, 0x04, 0x51, 0x45,
    0x4d, 0x55, 0x10, 0x07, 0x43, 0x48, 0x41, 0x53, 0x53, 0x49, 0x53, 0x11,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x01, 0x12, 0x08, 0x00,
    0x11, 0x11, 0x11, 0x11, 0x11, 0x00, 0x01, 0x13, 0x08, 0x02, 0x00, 0x00,
    0x00, 0x20, 0x00, 0x00, 0x01, 0xfa, 0x02, 0x39, 0x81,
};

static I2CBus *fblite_i2c(AspeedMachineState *bmc, int bus)
{
    return aspeed_i2c_get_bus(&bmc->soc->i2c, bus);
}

static void fblite_eeprom(AspeedMachineState *bmc, int bus, uint8_t addr,
                          uint32_t size, const uint8_t *data, size_t len)
{
    at24c_eeprom_init_rom(fblite_i2c(bmc, bus), addr, size, data, len);
}

/* CPLDs are register files; a blank EEPROM lets their drivers bind. */
static void fblite_cpld(AspeedMachineState *bmc, int bus, uint8_t addr)
{
    at24c_eeprom_init(fblite_i2c(bmc, bus), addr, 256);
}

/* COMe FRU EEPROM and inlet/outlet sensors on bus 0. */
static void fblite_come_init(AspeedMachineState *bmc)
{
    at24c_eeprom_init(fblite_i2c(bmc, 0), 0x56, 16 * KiB);
    i2c_slave_create_simple(fblite_i2c(bmc, 0), TYPE_TMP105, 0x48);
    i2c_slave_create_simple(fblite_i2c(bmc, 0), TYPE_TMP105, 0x4a);
}

static void tahan_bmc_i2c_init(AspeedMachineState *bmc)
{
    fblite_cpld(bmc, 1, 0x35);  /* SCM CPLD */
    fblite_cpld(bmc, 12, 0x60); /* PWR CPLD */
    fblite_eeprom(bmc, 3, 0x56, 8 * KiB, fblite_tahan_chassis,
                  sizeof(fblite_tahan_chassis));
    fblite_come_init(bmc);
}

static void fblite_bmc_class_init(ObjectClass *oc, const char *desc, int uart,
                                  void (*i2c_init)(AspeedMachineState *bmc))
{
    MachineClass *mc = MACHINE_CLASS(oc);
    AspeedMachineClass *amc = ASPEED_MACHINE_CLASS(oc);

    mc->desc          = desc;
    amc->soc_name     = "ast2600-a3";
    amc->hw_strap1    = FBLITE_BMC_HW_STRAP1;
    amc->hw_strap2    = FBLITE_BMC_HW_STRAP2;
    amc->fmc_model    = "mx66l1g45g";
    amc->spi_model    = "mx66l1g45g";
    amc->num_cs       = 2;
    amc->macs_mask    = ASPEED_MAC3_ON;
    amc->uart_default = uart;
    amc->i2c_init     = i2c_init;
    mc->default_ram_size = FBLITE_BMC_RAM_SIZE;
    aspeed_machine_class_init_cpus_defaults(mc);
}

/* uart is the console: UART1 (ttyS0) on fblite-r1 boards. */
#define FBLITE_MACHINE(board, desc, uart)                                   \
    static void aspeed_machine_##board##_class_init(ObjectClass *oc,        \
                                                    const void *data)       \
    {                                                                       \
        fblite_bmc_class_init(oc, desc, uart, board##_bmc_i2c_init);        \
    }

FBLITE_MACHINE(tahan, "Facebook Tahan BMC (Cortex-A7)",
               ASPEED_DEV_UART1)

#define FBLITE_TYPE(board)                                                  \
    {                                                                       \
        .name          = MACHINE_TYPE_NAME(#board "-bmc"),                  \
        .parent        = TYPE_ASPEED_MACHINE,                               \
        .class_init    = aspeed_machine_##board##_class_init,               \
    }

static const TypeInfo aspeed_ast2600_fblite_types[] = {
    FBLITE_TYPE(tahan),
};

DEFINE_TYPES(aspeed_ast2600_fblite_types)
