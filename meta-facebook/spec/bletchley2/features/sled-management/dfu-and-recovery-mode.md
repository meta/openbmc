The BMC shall put the Mac into DFU mode, and into macOS recovery mode, on
request and from any Mac power state. It does this with Mac power and the
power-button actuator, plus a USB-PD DFU command if the design adds one.

- DFU entry is confirmed only when the Mac enumerates as a DFU device on the
  BMC USB bus. The command shall not report success before then.
- Recovery-mode entry shall be reflected in the host state that the BMC
  reports.

Required by tooling failure mode `SYSTEM_DFU_MODE_ENTRY_FAILURE` (system
component, tooling P1): the Mac fails to enter DFU mode.
