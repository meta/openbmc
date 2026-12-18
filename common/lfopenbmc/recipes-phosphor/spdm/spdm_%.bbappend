FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://0001-spdmd-Add-Trusted-Component-D-Bus-object.patch \
    file://0002-spdmd-Add-libspdm-dependency-and-device-secret-lib.patch \
    file://0003-spdmd-Add-SpdmTransport-class-for-common-functions.patch \
    file://0004-spdmd-Add-MCTP-helper-functions-for-SPDM-MCTP-transp.patch \
    file://0005-spdmd-Implement-SPDM-MCTP-transport-layer.patch \
    file://0006-spdmd-Add-test-cases-for-mctp_helper.patch \
    file://0007-spdmd-Implement-Digest.patch \
    file://0008-spdmd-Implement-Certificate.patch \
    file://0009-spdmd-Add-support-for-certificate-D-Bus-object.patch \
    file://0010-spdm-Implement-Get-Signed-Measurements-functionality.patch \
    file://0011-spdm-Fix-version-response-for-getSignedMeasurements.patch \
    file://0012-tests-wrap-mocked-libspdm-functions.patch \
    file://0013-spdmd-return-the-signed-measurement-transcript.patch \
    file://0014-spdmd-associate-ComponentIntegrity-with-its-inventor.patch \
    file://0015-spdmd-initialize-the-MCTP-transport-before-first-use.patch \
    file://0016-spdmd-log-libspdm-status-codes-in-hex.patch \
    file://0017-spdmd-size-cert-chain-buffer-for-the-largest-SPDM-ch.patch \
"
