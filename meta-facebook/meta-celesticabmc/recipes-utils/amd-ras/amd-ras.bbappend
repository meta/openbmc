FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

SRC_URI += " \
    file://com.amd.crashdump.service \
"
CXXFLAGS:append = " -DFBOSSLITE"
do_install:append() {
    install -d ${D}${systemd_system_unitdir}
    if [ -f "${UNPACKDIR}/com.amd.crashdump.service" ]; then
        install -m 0644 ${UNPACKDIR}/com.amd.crashdump.service ${D}${systemd_system_unitdir}/com.amd.crashdump.service
    else
        install -m 0644 ${WORKDIR}/com.amd.crashdump.service ${D}${systemd_system_unitdir}/com.amd.crashdump.service
    fi
}