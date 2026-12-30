# Baliisland hardware limitation: four ConnectX-8 NICs share identical I2C
# address 0x32 across two PCA9548 muxes (4-0070 and 4-0075) on root bus i2c4.
# Drop generic nvidia/cx8_pcie_module.json on Baliisland so mctpreactor does
# not asynchronously claim mctpi2c41/47/50/56 (colliding on 0x32) and no
# duplicate NIC chassis objects are created alongside baliisland_nic.json.
do_install:append() {
    rm -f "${D}${datadir}/${PN}/configurations/nvidia/cx8_pcie_module.json"
}
