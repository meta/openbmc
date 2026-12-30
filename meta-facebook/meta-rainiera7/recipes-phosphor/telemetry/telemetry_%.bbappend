FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-telemetry-Support-Metric-Value-report-sources.patch \
"

