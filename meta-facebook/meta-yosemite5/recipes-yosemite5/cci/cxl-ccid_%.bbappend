FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://dimm-map.json \
"

do_install:append() {
    install -d ${D}${datadir}/ccid
    install -m 0644 ${UNPACKDIR}/dimm-map.json ${D}${datadir}/ccid/dimm-map.json
}

FILES:${PN} += "${datadir}/ccid/dimm-map.json"
