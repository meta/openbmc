FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://nvme_device.json \
    file://0001-configuration-schema-extend-MCTP-target-members.patch \
    file://0002-configuration-schema-mctp-target-add-powerstate-prop.patch \
    file://0003-configurations-santabarbara-add-MB-ADI-VR-sensors.patch \
    file://0004-fru-device-fix-redundant-rescans-on-dbus-property-ch.patch \
    file://0005-nvme-device-Add-NVMe-MI-inventory-daemon.patch \
    file://0006-configurations-sandisk-Add-SN861-NVMe-support.patch \
    file://0007-configuration-schema-add-CCIDevice.patch \
"

PACKAGECONFIG:append = " nvme-device"
PACKAGECONFIG[nvme-device] = "-Dnvme-device=true, -Dnvme-device=false, i2c-tools"
SYSTEMD_SERVICE:nvme-device = " xyz.openbmc_project.NvmeDevice.service"
EXTRA_ENTITY_MANAGER_PACKAGES:append = " \
    ${@bb.utils.contains('PACKAGECONFIG', 'nvme-device', 'nvme-device', '', d)} \
    "
FILES:nvme-device = "${bindir}/nvme-device ${datadir}/${BPN}/nvme_device.json"
RRECOMMENDS:${PN}:append = " \
    ${@bb.utils.contains('PACKAGECONFIG', 'nvme-device', 'nvme-device', '', d)} \
    "

do_install:append() {
    rm -f ${D}${datadir}/${PN}/configurations/mtjade.json
    rm -f ${D}${datadir}/${PN}/configurations/mtjefferson_*.json
    rm -f ${D}${datadir}/${PN}/configurations/mtmitchell_*.json
    install -D ${UNPACKDIR}/nvme_device.json ${D}${datadir}/${BPN}/nvme_device.json
}
