# Ventura2 Modbus blackbox collection

`modbus-tool-utilities` provides the `modbus-blackbox` script for devices
connected through `phosphor-modbus`.

```
modbus-blackbox start PSU_2_5
modbus-blackbox status <id>
modbus-blackbox cleanup <id>
```

`start` accepts a device name in the format `<Device>_<ShelfNum>_<DeviceNum>`.
It prints an 18-digit task ID.

`status` returns JSON with `IN_PROGRESS`, `SUCCEEDED`, or `FAILED`, plus
`archivePath` when available.

Each task runs as `modbus-blackbox@<id>.service`, which owns the collector
process and reports the outcome: the collector exits zero only once the dump,
its expected output and the archive are all present, so the unit is active
while collection runs, active/exited once it succeeded, and failed otherwise.

`/run/modbus-blackbox/<id>/` records the task: it holds `device`, the device
name passed to `start`, which the collector reads. `status` reports a task as
missing once this directory is gone.
`modbus.json`, `collector.log`, and archives are stored under
`/tmp/modbus-blackbox/<id>/`. `start` creates `/tmp/modbus-blackbox` as a
root-owned 0700 directory and refuses one with any other owner, mode or type.
`status` finds the archive by the names it publishes in that
directory, so its path follows from the task ID.
Compression follows dreport's configuration: zstd, xz, or gzip, defaulting to xz.

`cleanup` removes the files associated with a completed task and releases its
unit instance. Repeated cleanup succeeds. Cleanup of a task whose collector is
still running fails with "Task is still running" and leaves its files in place.
Completed tasks left on disk expire 24 hours after completion on the next
`start`, while active collectors are preserved.
