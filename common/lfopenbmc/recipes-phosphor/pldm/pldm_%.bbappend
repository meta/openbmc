FILESEXTRAPATHS:prepend:openbmc-fb-lf := "${THISDIR}/files:"

RDEPENDS:${PN}:append:openbmc-fb-lf = " util-linux-flock"

# EXTRA_OEMESON:append:openbmc-fb-lf = " -Doem-meta=enabled"

PACKAGECONFIG[oem-arm] = "-Doem-arm=enabled, -Doem-arm=disabled"

SRC_URI:append:openbmc-fb-lf = " \
    file://host_eid \
    file://0001-pldm-Revise-image-path-for-update.patch \
    file://0002-platform-mc-Handle-get-PLDM-Commands-failure.patch \
    file://0003-platform-mc-Add-MCTP-recovery-option.patch \
    file://0004-platform-mc-Add-option-for-discovering-FRU-data.patch \
    file://0005-common-Add-blocking-instance-ID-allocation.patch \
    file://0006-platform-mc-Add-retries-for-terminus-discovery.patch \
    file://0007-platform-mc-Make-fallback-terminus-name-optional.patch \
    file://0008-oem-meta-Add-file-IO-responder-for-crashdump-from-BI.patch \
    file://0009-oem-meta-Add-APML-alert-handler.patch \
    file://0010-oem-meta-Add-MCTP-configuration-discovery.patch \
    file://0011-pldm-Increase-maximum-of-dbus-timeout-value.patch \
    file://0012-terminus-replace-inventory-and-sensor-configuration.patch \
    file://0013-terminus-support-firmware-parameter-refresh.patch \
    file://0014-requester-refresh-MCTP-endpoints-after-host-reaches-.patch \
    file://0015-oem-meta-Implement-special-event-handling.patch \
    file://0016-oem-meta-Add-retry-event-deduplication-for-unified-B.patch \
    file://0017-oem-meta-Add-call-to-the-fw-versions-sd-retimer-serv.patch \
    file://0018-Add-back-sensor-polling-time-configuration.patch \
    file://0019-Add-back-maximum-transfer-size-configuration.patch \
    file://0020-Add-back-instance-id-expiration-interval.patch \
    file://0021-fw_update-Reimplement-package-parser-to-use-new-libp.patch \
    file://0022-oem-meta-support-MCTP-I2C-and-I3C-target-configs.patch \
    file://0023-platform-mc-add-helper-to-get-terminus-name.patch \
    file://0024-oem-arm-handle-boot-progress-sensor-events.patch \
    file://0025-oem-arm-support-UINT64-boot-progress-events.patch \
    file://0026-platform-mc-use-tagged-numeric-sensor-decode.patch \
    file://0027-oem-meta-don-t-drop-OEM-event-during-MCTP-endpoint-r.patch \
    file://0028-oem-meta-bound-the-OEM-event-record-before-formattin.patch \
    file://0029-fw-update-Fix-redundant-inventory-entries-for-single.patch \
    file://0030-fw_update-stop-sensor-polling-during-update-when-con.patch \
    file://0031-requester-complete-queued-requests-on-endpoint-cance.patch \
    file://0032-platform-mc-drop-stale-discovery-work-on-endpoint-re.patch \
    file://0033-platform-mc-Add-option-to-control-terminus-D-Bus-obj.patch \
    file://0034-oem-arm-accept-events-from-indexed-PHX-termini.patch \
    file://0035-platform-mc-Prevent-repeated-appends-of-the-terminus.patch \
"

# ARM crashlog support, PLDM file transfer dependencies, and compatibility fixes
SRC_URI:append:openbmc-fb-lf = " \
    file://0201-platform-mc-NumericSensor-Don-t-update-thresholds-fo.patch \
    file://0202-platform-mc-NumericSensor-Remove-useMetricInterface-.patch \
    file://0203-platform-mc-NumericSensor-Introduce-non-DBus-impleme.patch \
    file://0204-platform-mc-NumericSensor-Support-File-Size-Monitori.patch \
    file://0205-platform-mc-Receive-File-Size-Monitoring-sensor-from.patch \
    file://0206-platform-mc-Parse-File-Descriptor-PDR.patch \
    file://0207-platform-mc-Support-PLDM-File-Transfer-commands.patch \
    file://0208-platform-mc-Create-File-Descriptor-class.patch \
    file://0209-pldmtool-Add-pldm-file-parsing.patch \
    file://0210-platform-mc-Expose-internal-PLDM-file-transfer-API.patch \
    file://0211-platform-mc-Increase-file-transfer-socket-wait-toler.patch \
    file://0212-platform-mc-Fix-file-transfer-FD-lifetime.patch \
    file://0213-oem-arm-parse-PLDM-Device-File-state-events.patch \
    file://0214-oem-arm-collect-crashlog-files-as-a-system-dump.patch \
    file://0215-oem-arm-run-internal-crashlog-transfer-on-event-thre.patch \
    file://0216-platform-mc-harden-PLDM-file-transfer-socket-handlin.patch \
    file://0217-platform-mc-update-object_path-namespace-for-sdbuspl.patch \
    file://0218-platform-mc-NumericSensor-fix-rebase-of-useMetricInt.patch \
"

# Keep terminus names, and so every sensor and inventory object name, as they
# were before upstream pldm dfb79e8 started appending "_<EntityInstanceNumber>":
# SENTINEL_DOME_SLOT_6_MB_* rather than SENTINEL_DOME_SLOT_6_1_MB_*.
# Applied after the 02xx patches because it updates tests they restructure.
SRC_URI:append:openbmc-fb-lf = " \
    file://0035-platform-mc-Make-terminus-name-instance-suffix-optio.patch \
"
EXTRA_OEMESON:append:openbmc-fb-lf = " -Dterminus-name-instance-suffix=disabled"

# Make upstream fw-update changes 7823d9b (skip devices missing component
# info) and 71b1b2b (abort on missing component index) optional. Both options
# default to enabled, which keeps the upstream behavior; platforms whose
# devices rely on the previous behavior disable them.
SRC_URI:append:openbmc-fb-lf = " \
    file://0036-fw-update-Make-skipping-devices-without-component-in.patch \
    file://0037-fw-update-Make-aborting-on-missing-component-index-o.patch \
    file://0038-platform-mc-set-event-receiver-when-GetPDR-fails.patch \
"

# Let pldm build with -DNDEBUG: variables that are only read inside assert()
# are marked [[maybe_unused]] so werror=true doesn't fail on them.
SRC_URI:append:openbmc-fb-lf = " \
    file://0038-Mark-variables-only-read-by-assert-maybe_unused.patch \
"

# Firmware update fixes for devices that reset or are rediscovered while an
# update runs (seen with the AMD BE-NIC on Anacapa). Upstream, unmerged:
# 0039 https://gerrit.openbmc.org/c/openbmc/pldm/+/97605
# 0040 https://gerrit.openbmc.org/c/openbmc/pldm/+/98111
# 0041 https://gerrit.openbmc.org/c/openbmc/pldm/+/98113
# 0042 https://gerrit.openbmc.org/c/openbmc/pldm/+/98112
# 0043 https://gerrit.openbmc.org/c/openbmc/pldm/+/98114
# 0044 https://gerrit.openbmc.org/c/openbmc/pldm/+/98115
# 0045 https://gerrit.openbmc.org/c/openbmc/pldm/+/98116
# 0046 https://gerrit.openbmc.org/c/openbmc/pldm/+/98258
# 0047 https://gerrit.openbmc.org/c/openbmc/pldm/+/98838
# 0048 https://gerrit.openbmc.org/c/openbmc/pldm/+/98920
SRC_URI:append:openbmc-fb-lf = " \
    file://0039-fw-update-defer-freeing-a-completed-item-updater.patch \
    file://0040-fw-update-answer-a-retried-Transfer-Verify-ApplyComp.patch \
    file://0041-fw-update-report-a-failed-component-after-canceling-.patch \
    file://0042-fw-update-time-the-wait-for-the-first-RequestFirmwar.patch \
    file://0043-fw-update-fail-the-update-when-a-request-cannot-be-s.patch \
    file://0044-fw-update-fail-an-update-whose-device-goes-away-or-i.patch \
    file://0045-fw-update-time-the-waits-for-VerifyComplete-and-Appl.patch \
    file://0046-fw-update-resolve-board-path-from-MCTPUSBDevice-Boar.patch \
    file://0047-platform-mc-support-64-bit-numeric-sensor-readings.patch \
    file://0048-platform-mc-handle-PLDM-PDR-repository-change-event.patch \
"

# Build pldm with NDEBUG so assert() compiles out. stdexec's
# __polymorphic_downcast asserts a dynamic_cast on every exec::task step, which
# nearly doubled pldmd's CPU per sensor read. meson still adds
# -D_GLIBCXX_ASSERTIONS=1, and DEBUG_BUILD images keep their asserts.
CXXFLAGS:append:openbmc-fb-lf = "${@oe.utils.vartrue('DEBUG_BUILD', '', ' -DNDEBUG', d)}"

# Must apply after common/lfopenbmc pldm patches.
SRC_URI:append:yosemite4 = " \
    file://0100-yosemite4-pldm-remove-firmware-update-entry.patch \
"

SYSTEMD_AUTO_ENABLE:${PN}:openbmc-fb-lf = "enable"

do_install:append:openbmc-fb-lf() {
    install -d ${D}/usr/share/pldm
    install -m 0444 ${UNPACKDIR}/host_eid ${D}/usr/share/pldm
}

