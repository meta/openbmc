FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-host-state-Add-SOCReset-to-pulse-RSMRST.patch \
    file://host-socreset \
    file://host-socreset@.service \
    file://host-socreset.conf \
    "

do_install:append() {
    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${UNPACKDIR}/host-socreset@.service ${D}${systemd_system_unitdir}/

    install -d ${D}${libexecdir}/${PN}
    install -m 0755 ${UNPACKDIR}/host-socreset ${D}${libexecdir}/${PN}/

    install -d ${D}${sysconfdir}/default
    install -m 0644 ${UNPACKDIR}/host-socreset.conf ${D}${sysconfdir}/default/host-socreset
}
