FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://1001-socket-handler-bound-the-forced-send-to-a-client.patch \
    file://1002-socket-handler-keep-the-send-position-on-EINTR.patch \
"
