require common/images/fb-openbmc-image.inc

IMAGE_INSTALL:append = " cpld-fw-handler"

IMAGE_CLASSES:append = " image_types_phosphor_aspeed_g7"

# Include the platform SOL UART routing policy in the Rainier A7 image.
IMAGE_INSTALL:append:rainiera7 = " sol-uart-auto-switcher"
