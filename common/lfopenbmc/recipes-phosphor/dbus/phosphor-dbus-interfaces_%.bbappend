FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-CPER-add-generic-event-for-CPER-errors.patch \
    file://0002-Control-Port-Add-interface-for-monitoring-control.patch \
    file://0003-State.Drive-Add-On-Off-transitions-and-namespace-pat.patch \
    file://0004-State.Drive-Add-NotAllowed-error-to-RequestedDriveTr.patch \
    file://0005-Add-xyz.openbmc_project.PLDM.File-interface.patch \
    file://0006-State-add-accelerator-fault-and-recovery-events.patch \
    file://0007-State-SMC-add-critical-event.patch \
    file://0008-State-add-power-supply-fault-and-recovery-events.patch \
    file://0009-inventory-add-Item.Transceiver-interface.patch \
    file://0010-Metric-Value-add-transceiver-optical-metrics.patch \
    file://0011-Metric-Value-add-RDMA-TX-request-counters.patch \
    file://0012-Metric-Value-add-NIC-TX-error-RX-discard-and-PFC-cou.patch \
    file://0013-CXL-add-CXL-device-events.patch \
    file://0014-inventory-define-TrustedComponent-namespace-path.patch \
"

do_write_config[depends] = ""
