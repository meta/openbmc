The BMC shall press and release the Mac power button through the sled's button
actuator (a solenoid in the current design), and shall:

- Support both a momentary press and a long press, holding the button for up to
  10 seconds, as power on, power off, DFU mode, and recovery mode require.
- Report actuator status, including the result of the last operation.
- Provide the actuator tool at a stable, documented path that fleet tooling
  calls, and keep it there across releases. On Bletchley 1.x, upstream installs
  `motor-ctrl` at `/usr/libexec/motor-ctrl/motor-ctrl`, but fleet tooling
  called it from `/usr/local/bin`. Agree the Bletchley2 tool name and path with
  the tooling owners.

Required by tooling failure mode `BMC_MOTOR_CONTROL_CAPABILITY_FAILURE`
(tooling P1): the motor-control tool is present at the supported path and
returns status. The tooling spec has not yet defined the supported binary and
caller paths.
