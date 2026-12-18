require common/images/fb-openbmc-image.inc

IMAGE_INSTALL:append = " apml"
IMAGE_INSTALL:append = " bmc-ras"
IMAGE_INSTALL:append = " cxl-ccid"
IMAGE_INSTALL:append = " spdm"
