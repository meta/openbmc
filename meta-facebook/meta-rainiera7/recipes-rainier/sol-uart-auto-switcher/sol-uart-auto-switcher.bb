SUMMARY = "Rainier A7 SOL UART routing policy and normal reset hooks"
DESCRIPTION = "Bash policy for automatic POST routing, saved-route restore, and default UART0 mode"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"

inherit systemd

SRC_URI = " \
    file://sol-uart-common.sh \
    file://sol-uart-auto-switcherctl \
    file://sol-uart-monitor \
    file://sol-uart-reset \
    file://default-config.json \
    file://sol-uart-auto-switcher.service \
"

S = "${UNPACKDIR}"
COMPATIBLE_MACHINE = "^rainiera7$"

RDEPENDS:${PN} = " \
    bash \
    coreutils \
    fb-common-functions \
    i2c-tools \
    jq \
    libgpiod-tools \
    systemd \
    util-linux-flock \
"

SYSTEMD_SERVICE:${PN} = "sol-uart-auto-switcher.service"
# Start through platform initialization after selecting the persisted mode.
SYSTEMD_AUTO_ENABLE:${PN} = "disable"

FILES:${PN} += " \
    ${libexecdir}/sol-uart-auto-switcher \
    ${datadir}/sol-uart-auto-switcher \
"

do_install() {
    install -d ${D}${libexecdir}/sol-uart-auto-switcher
    for file in sol-uart-common.sh sol-uart-monitor sol-uart-reset; do
        install -m 0755 ${S}/${file} ${D}${libexecdir}/sol-uart-auto-switcher/${file}
    done

    install -d ${D}${bindir}
    install -m 0755 ${S}/sol-uart-auto-switcherctl ${D}${bindir}/

    install -d ${D}${datadir}/sol-uart-auto-switcher
    install -m 0444 ${S}/default-config.json ${D}${datadir}/sol-uart-auto-switcher/

    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${S}/sol-uart-auto-switcher.service ${D}${systemd_system_unitdir}/
}
