The BMC shall connect to the Mac's USB-C port for DFU mode and restore. Before
reporting success, it shall confirm that the Mac enumerated on the BMC USB bus
as the expected device (DFU, recovery, or restore mode). If the BMC reaches the
Mac through a USB mux or switch, the BMC shall control it, report its current
selection, and fail the command when the Mac does not enumerate after
switching.

Required by tooling failure modes:

- `SYSTEM_USB_MUX_ENUMERATION_FAILURE` (system component, tooling P1): the Mac
  does not enumerate on USB after mux select.
- `BMC_CONTROL_CAPABILITY_FAILURE` (tooling P0): the capability probe covers
  the USB path.

On Bletchley 1.x, one USB mux is shared by every sled in the chassis, so
restores run one at a time. The tooling spec still assumes a mux; the
documentation for Bletchley2's one-BMC-per-Mac design does not yet say whether
it has one.
