Fleet tooling treats a successful version query over SSH as proof that the BMC
is accessible. The BMC shall:

- Return the running BMC firmware version from `cat /etc/issue` over SSH, in
  the format that oobcheck's `get_version()` parses. Confirm the exact format
  with the tooling owners before EVT.
- After a BMC firmware update, report the newly running version, and report the
  same version through `/etc/issue`, Redfish `FirmwareInventory`, and D-Bus.

Required by tooling failure modes:

- `BMC_NOT_ACCESSIBLE` (tooling P0): on Bletchley2, the BMC is "not
  accessible" when the version query over SSH fails.
- `FW_INCOMPATIBLE` (system component, tooling P2): the BMC reports the wrong
  version after a firmware update.

A successful version query does not prove that the BMC can control the sleds;
see [Control Capability Probe](#s-hardware-health-tooling-control-capability-probe).
