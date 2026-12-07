Each Bletchley2 sled holds one Apple Mac and that Mac's own BMC. The Mac exposes
no management interface to the BMC (no IPMI or SMBIOS, no BIOS POST codes, and
no host serial console), so the BMC manages it through physical control paths:

- Power to the Mac, switched by the BMC.
- An actuator that presses and holds the Mac power button: a solenoid in the
  current design, where Bletchley 1.x used a motor.
- A USB connection from the BMC to the Mac's USB-C port, used for DFU mode and
  restore.

Mac power operations shall be available over Redfish and via the SSH command
line, as described in [Power Control](#s-power-control). The power-button, USB,
DFU, and restore tools shall also be available via SSH, at stable, documented
paths, because fleet tooling invokes them directly. A command that cannot
complete (actuator failure, device not found, or timeout) shall exit non-zero
and name the step that failed.
