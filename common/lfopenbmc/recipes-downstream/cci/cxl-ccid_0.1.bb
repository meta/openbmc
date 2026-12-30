SUMMARY = "CXL Type 3 CCI over MCTP Event daemon and tool"
DESCRIPTION = "ccid discovers CXL Type 3 devices via mctpd, applies the \
MCTP Event Interrupt Policy from entity-manager, and handles Event Notifications. \
ccitool is the companion CLI tool for manual command dispatch. Both send \
the CCI commands with libcxlmi."

PR = "r1"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COREBASE}/meta/files/common-licenses/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"

inherit meson pkgconfig systemd

FILESEXTRAPATHS:prepend := "${THISDIR}:"

S = "${UNPACKDIR}"

LOCAL_URI = " \
    file://meson.build \
    file://meson.options \
    file://record/types.hpp \
    file://record/types.cpp \
    file://record/event.hpp \
    file://record/event.cpp \
    file://record/record_handler.hpp \
    file://record/record_handler.cpp \
    file://record/msg_reader.hpp \
    file://record/test/meson.build \
    file://record/test/test_util.hpp \
    file://record/test/event_record_test.cpp \
    file://record/test/record_handler_test.cpp \
    file://record/test/msg_reader_test.cpp \
    file://ccid/common/types.hpp \
    file://ccid/common/cxlmi.hpp \
    file://ccid/common/cxlmi.cpp \
    file://ccid/common/transport.hpp \
    file://ccid/common/transport.cpp \
    file://ccid/common/utils.hpp \
    file://ccid/common/utils.cpp \
    file://ccid/requester/Handler.hpp \
    file://ccid/requester/Handler.cpp \
    file://ccid/requester/DeviceManager.hpp \
    file://ccid/requester/DeviceManager.cpp \
    file://ccid/requester/EventHandler.hpp \
    file://ccid/requester/EventHandler.cpp \
    file://ccid/dbus/DimmMap.hpp \
    file://ccid/dbus/DimmMap.cpp \
    file://ccid/dbus/EventLogger.hpp \
    file://ccid/dbus/EventLogger.cpp \
    file://ccid/test/meson.build \
    file://ccid/test/cxlmi_test.cpp \
    file://ccid/test/event_logger_test.cpp \
    file://ccid/test/dimm_map_test.cpp \
    file://ccid/meson.build \
    file://ccid/ccid.cpp \
    file://ccitool/ccitool.cpp \
    file://ccid.service \
    "

DEPENDS = " \
    libcxlmi \
    nlohmann-json \
    phosphor-dbus-interfaces \
    sdbusplus \
    phosphor-logging \
    sdeventplus \
    stdplus \
    "

# Unit tests run on the build host (meson test); not built into the image.
EXTRA_OEMESON += "-Dtests=disabled"

SYSTEMD_SERVICE:${PN} = "ccid.service"

do_install:append() {
    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${UNPACKDIR}/ccid.service \
        ${D}${systemd_system_unitdir}/ccid.service
}

FILES:${PN} += "${systemd_system_unitdir}/ccid.service"
