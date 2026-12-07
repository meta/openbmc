## Overview

Bletchley2 (Bletchley 2.0) is Meta's Mac rack platform for intact Apple
M5-generation Mac Minis and Mac Studios, the successor to Bletchley and
Bletchley 1.5. It moves to an ORv3 high-power rack fed from a 48V busbar. The
ODM is Ingrasys (IGS).

The largest change from Bletchley 1.x is a BMC for every Mac. Bletchley 1.x
used one chassis BMC to manage every sled. On Bletchley2, each hot-insertable
sled holds one Mac plus its own interposer, Aspeed AST2700 BMC, and SSD. A BIC
on the chassis's shared power-distribution and fan board handles chassis-level
management.

The Mac exposes none of the usual server-management interfaces to the BMC: no
IPMI or SMBIOS device, no BIOS POST codes, and no host serial console. Instead,
the BMC manages the Mac through physical paths: Mac power, a power-button
actuator, USB to the Mac for DFU mode and IPSW restore, and HDMI capture for
remote KVM. Common features that depend on a conventional server host are
marked unsupported.

Bletchley2 is in the HACK phase. It received Development Approval on
2026-11-05, and the EVT build starts in January 2027. Platform-specific
requirements, including the BMC behavior that fleet hardware-health tooling
depends on, are listed under [Sled Management](#s-sled-management) and
[Hardware Health Tooling](#s-hardware-health-tooling).

### Key Components

- One Apple M5 Pro Mac Mini or M5-generation Mac Studio (intact) per sled
- One Aspeed AST2700 BMC per sled, with 8 GB DDR5 and local storage for
  caching macOS restore images
- An interposer that bridges the Mac's USB-C ports to the sled's peripherals
  and management interfaces
- A power-button actuator (a solenoid in the current design) that lets the BMC
  press and hold the Mac power button
- A 4 TB E1.S SSD attached to the Mac over Thunderbolt 5
- A 10 GbE switch that carries the Mac's 10 GbE and the BMC's 1 GbE to a
  QSFP28 uplink
- HDMI capture into the BMC for remote KVM
- A chassis power-distribution and fan board with a chassis BIC, fed from the
  48V ORv3 busbar

### Open Hardware Decisions

| Topic             | Status                                                                   |
|-------------------|--------------------------------------------------------------------------|
| Sleds per chassis | Not final. DA: 48 Mac Minis or 24 Mac Studios per rack.                  |
| DC-SCM            | POC1 builds a DC-SCM, but the latest RFP revision removed the requirement. |
| BMC storage       | eMMC or UFS, 64-128 GB. 128 GB UFS is favored.                           |
| Chassis BIC       | AST1030 in the RFP. A Yosemite5-style chassis manager is being evaluated. |
| Fan control       | The chassis BIC controls the fans; the BMC's role is not yet defined.    |
| Mac power path    | AC inverter or DC feed to the intact Mac.                                |
| DFU entry         | Button actuator, a custom USB-PD DFU command, or both.                   |
| USB mux           | Not stated for the one-BMC-per-Mac design. The tooling spec still assumes one. |
| KVM capture chip  | HDMI-to-USB (UVC) or HDMI-to-MIPI CSI-2 bridge.                          |

### BMC Software

The BMC runs the
[Linux Foundation OpenBMC](https://github.com/openbmc/openbmc) software.
Features are developed and delivered upstream first, then integrated into
the [Facebook OpenBMC](https://github.com/facebook/openbmc) tree after
upstream acceptance.

The primary remote management interface is Redfish. Command-line APIs
may be available via SSH for development and debug, but production
management uses Redfish only. End-to-end feature testing should use the
upstream
[openbmc-test-automation](https://github.com/openbmc/openbmc-test-automation)
repository.
