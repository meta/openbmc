SUMMARY = "Utilities for phosphor-modbus devices"
DESCRIPTION = "Device utilities for phosphor-modbus, including blackbox \
  collection, task status, compressed diagnostics, and cleanup."
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"

inherit systemd

SRC_URI = " \
  file://modbus-blackbox \
  file://modbus-blackbox-collect \
  file://modbus-blackbox@.service \
"

S = "${UNPACKDIR}"

# dreport provides the compression tools selected by its configuration.
RDEPENDS:${PN} = " \
  bash coreutils util-linux-flock \
  phosphor-modbus tar \
  phosphor-debug-collector-dreport phosphor-debug-collector-scripts \
"

# Instances are started per task by modbus-blackbox, never at boot.
SYSTEMD_SERVICE:${PN} = "modbus-blackbox@.service"
SYSTEMD_AUTO_ENABLE:${PN} = "disable"

do_install() {
  install -d ${D}${bindir}
  install -m 0755 ${UNPACKDIR}/modbus-blackbox ${D}${bindir}/modbus-blackbox

  install -d ${D}${libexecdir}
  install -m 0755 ${UNPACKDIR}/modbus-blackbox-collect \
    ${D}${libexecdir}/modbus-blackbox-collect

  install -d ${D}${systemd_system_unitdir}
  install -m 0644 ${UNPACKDIR}/modbus-blackbox@.service \
    ${D}${systemd_system_unitdir}/modbus-blackbox@.service
}
