A BMC can answer ping, SSH, and the version query while it cannot control its
Mac. The BMC shall provide a capability probe that exercises each control path
without changing the Mac's state, and reports a distinct, machine-readable
failure for each path:

- Power: a power-status query (`power-ctrl sled<N> status` on Bletchley 1.x).
- Power button: the actuator status (see
  [Power Button Control](#s-sled-management-power-button-control)).
- USB: the USB path to the Mac responds, and any mux reports its current
  selection (see [Mac USB Connection](#s-sled-management-mac-usb-connection)).

The probe shall be runnable over SSH.

Required by tooling failure mode `BMC_CONTROL_CAPABILITY_FAILURE` (tooling P0,
added for Bletchley2): the BMC passes the liveness gate while it is
functionally wedged. The tooling spec has not yet defined the exact probe
commands or their output format; agree them with the tooling owners.
