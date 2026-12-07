Fleet tooling runs power commands for the Mac out-of-band and acts on their
results. Power commands, over SSH and Redfish, shall:

- Be executable out-of-band whenever the BMC is reachable.
- Report success only after the Mac reaches the requested state, and otherwise
  fail (a non-zero exit status, or a Redfish error).
- Report the Mac's power state as one of a fixed, documented set of states. A
  state that the BMC cannot determine shall be reported as unknown, never as
  on.

Required by tooling failure mode `BMC_OOB_EXTERNAL_POWER_COMMAND_EXECUTION`
(tooling P1). On Bletchley2 this failure mode also covers power actions that
report success without taking effect; the tooling spec leaves these
false-success semantics pending.
