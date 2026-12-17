FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"

# virtual_sensor_config.json comes from the upstream (LF) meta-yosemite4 layer
# and is installed from ${UNPACKDIR} by meta-facebook's phosphor-virtual-sensor
# bbappend, so patch it in place there. A patch, unlike a full copy of the
# file, fails loudly instead of silently masking later upstream changes.
SRC_URI += " \
    file://0001-yosemite4-virtual-sensor-Add-missing-chassis-associations.patch;patchdir=${UNPACKDIR} \
"
