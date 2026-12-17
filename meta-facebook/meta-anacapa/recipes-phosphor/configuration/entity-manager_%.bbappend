FILESEXTRAPATHS:prepend := "${THISDIR}/entity-manager:"

SRC_URI:append = " \
    file://0001-configurations-revise-OPC-NIC-sensor-name.patch \
    file://0002-configuration-anacapa-Update-Mortaro-sensors-under-N.patch \
    file://0003-configurations-samsung-Add-PM9D3a-E1.S-naming.patch \
    file://0004-configurations-micron-Add-7600-E1.S-naming.patch \
    file://0005-configurations-sandisk-Add-SN861-E1.S-naming.patch \
    file://0006-configurations-micron-Add-7550-E1.S-naming.patch \
    file://0007-configurations-sandisk-Add-SN862-E1.S-naming.patch \
    file://0008-configurations-anacapa-align-FSC-inputs-with-NIC-sen.patch \
"
