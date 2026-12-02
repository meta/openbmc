require common/images/fb-openbmc-image.inc

IMAGE_INSTALL:append = " platform-init"

# FTDI-based MDIO tool and scripts to initialize the Marvell switch during the EVT phase
IMAGE_INSTALL:append = " ftdi-mdio"

# Install temporary firmware update utilities.
IMAGE_INSTALL:append = " cpld-fw-handler"

# Modify the NCSI strenth
IMAGE_INSTALL:append = " ncsi-strength"

# Rackmon support for AALCv2
IMAGE_INSTALL:append = " rackmon"

# Scripts to control connected AALCv2
IMAGE_INSTALL:append = " modbus-device-util"

# Scripts to perform FW Upgrade of AALCv2.
IMAGE_INSTALL:append = " psu-update"

# Tool to emulate device events for testing
IMAGE_INSTALL:append = " event-emulator"

# XR Config
IMAGE_INSTALL:append = " xr21-gpio-mod"

# modbus-tool utilities for HPR Modbus devices, such as blackbox collection.
IMAGE_INSTALL:append = " modbus-tool-utilities"

# i2c4 state monitor
IMAGE_INSTALL:append = " i2c-hang-monitor"
