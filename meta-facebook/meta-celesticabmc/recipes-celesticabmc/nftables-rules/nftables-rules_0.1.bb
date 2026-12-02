SUMMARY = "Celestica BMC nftables rules"
DESCRIPTION = "Installs default nftables rules configuration for Celestica BMC"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = "file://main.nft"

S = "${UNPACKDIR}"

RDEPENDS:${PN} = "nftables"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -d ${D}${sysconfdir}/nftables/rules
    install -m 0644 ${UNPACKDIR}/main.nft ${D}${sysconfdir}/nftables/rules/main.nft
}

FILES:${PN} += "${sysconfdir}/nftables/rules/main.nft"
