FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# Temporary Baliisland-only MCTP-over-USB static EID patches:
# - 0001: https://gerrit.openbmc.org/c/openbmc/dbus-sensors/+/95311
#   (AssignBridgeStatic support, paired with entity-manager CL 96395).
# - 0002: Standalone StaticEid / PowerState / deferred sysfs extension.
# Upstream MCTP bridged/static EID topology format is under active design
# discussion in https://gerrit.openbmc.org/c/openbmc/docs/+/94137, and the
# maintainer requested pausing new platform schemas until 94137 settles
# (https://gerrit.openbmc.org/c/openbmc/entity-manager/+/98262).
# Drop once CL 94137 and its upstream dbus-sensors implementation land.
SRC_URI:append = " \
    file://0001-mctp-Add-AssignBridgeStatic-support-for-USB-MCTP-dev.patch \
    file://0002-mctp-extend-static-USB-targets-with-standalone-Stati.patch \
"
