FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

SRC_URI:append = " \
    file://ast2700_facebook_bootmcu.overlay \
"
SRC_URI:append:yosemite5a7 = " file://ast2700_yosemite5a7_bootmcu.overlay"
SRC_URI:append:rainiera7 = " file://ast2700_rainiera7_bootmcu.overlay"
SRC_URI:append:ventura2a7 = " file://ast2700_ventura2a7_bootmcu.overlay"

BOOTMCU_EXTRA_DTC_OVERLAY_FILE ?= "${UNPACKDIR}/ast2700_facebook_bootmcu.overlay"
BOOTMCU_EXTRA_DTC_OVERLAY_FILE:append:yosemite5a7 = ";${UNPACKDIR}/ast2700_yosemite5a7_bootmcu.overlay"
BOOTMCU_EXTRA_DTC_OVERLAY_FILE:append:rainiera7 = ";${UNPACKDIR}/ast2700_rainiera7_bootmcu.overlay"
BOOTMCU_EXTRA_DTC_OVERLAY_FILE:append:ventura2a7 = ";${UNPACKDIR}/ast2700_ventura2a7_bootmcu.overlay"

EXTRA_OECMAKE:append = " \
    -DEXTRA_DTC_OVERLAY_FILE="${BOOTMCU_EXTRA_DTC_OVERLAY_FILE}" \
"

# Drop after meta-zephyr uprev (gerrit 94909).
SRC_URI += "file://0001-fix-unable-find-gen_kobject_list.py.patch;patchdir=zephyr"
DEPENDS += "python3-jsonschema-native"
