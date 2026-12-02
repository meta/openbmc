SUMMARY = "BMC MGMT1 IPv6 and Policy Route Management Tool"
DESCRIPTION = "Provides a CLI tool to manage IPv6 on eth0.4092 and a systemd service to restore it on boot."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = " \
    file://bmc_ip_program.py \
    file://eth0.4092-ip.service \
"

S = "${UNPACKDIR}"

inherit systemd

RDEPENDS:${PN} = "python3-core iproute2"

SYSTEMD_SERVICE:${PN} = "eth0.4092-ip.service"
SYSTEMD_AUTO_ENABLE = "enable"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -d ${D}${sbindir}
    install -m 0755 ${UNPACKDIR}/bmc_ip_program.py ${D}${sbindir}/bmc_ip_program

    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${UNPACKDIR}/eth0.4092-ip.service ${D}${systemd_system_unitdir}/
}

FILES:${PN} += "${sbindir}/bmc_ip_program"
FILES:${PN} += "${systemd_system_unitdir}/eth0.4092-ip.service"
