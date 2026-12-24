FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

inherit obmc-phosphor-dbus-service

# SYSTEMD_OVERRIDE reads its templates straight from FILESPATH; list them in
# SRC_URI too so editing one of them re-runs the recipe.
SRC_URI:append = " \
    file://wait-scm-inventory.conf \
    file://mapper-wait-scm-timeout.conf \
"

SYSTEMD_OVERRIDE:${PN}:append = "\
    wait-scm-inventory.conf:xyz.openbmc_project.RedfishClient.service.d/wait-scm-inventory.conf \
    mapper-wait-scm-timeout.conf:mapper-wait@-xyz-openbmc_project-inventory-system-board-SanMiguel_SCM.service.d/timeout.conf \
"
