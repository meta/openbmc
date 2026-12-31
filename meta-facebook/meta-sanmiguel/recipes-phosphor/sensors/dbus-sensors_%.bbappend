FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://1003-nvidia-gpu-add-option-to-disable-PCIe-device-support.patch \
    file://1004-nvidia-gpu-add-State.Leak.Detector-support-for-SMA-s.patch \
    file://1005-nvidia-gpu-add-event-log-for-SMA-leak-sensor-state-c.patch \
    file://1006-nvidia-gpu-add-SMA-leak-detector-associations.patch \
    file://1007-nvidia-gpu-support-PATCH-for-leak-thresholds.patch \
    file://1008-nvidia-gpu-fix-first-set-threshold-drift-in-SMA-leak.patch \
"

PACKAGECONFIG:append = " \
    nvidia-gpu \
    nvme-mi \
"

EXTRA_OEMESON:append = " \
    -Dnvidia-gpu-pcie=disabled \
"
