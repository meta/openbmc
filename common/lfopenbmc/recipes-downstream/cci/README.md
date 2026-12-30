# CXL CCI Test Guide

This document describes the CXL Type 3 CCI-over-MCTP implementation (`ccid`, `ccitool`, built on [libcxlmi](https://github.com/computexpresslink/libcxlmi)) and how to verify it on the BMC. The examples were captured on a Yosemite5 CXL board; EIDs and inventory paths differ on other platforms.

## Overview

The solution consists of two primary components:

- `ccid`: a background OpenBMC daemon that discovers CCI-capable MCTP endpoints, initializes the device, and configures the initial CXL event policy.
- `ccitool`: a command-line utility used to issue manual CCI requests for validation and debug.

The implementation maps to the standard CXL Type 3 access model:

- MCTP carries the CCI traffic over AF_MCTP sockets.
- libcxlmi encodes every CCI command, sends it and checks the response.
- `ccid` owns the device lifecycle and startup configuration.
- `ccitool` provides direct test and debug access from the BMC shell.

libcxlmi takes the place libpldm has for pldmd, and `ccid` mirrors pldmd's transport / requester structure. What libcxlmi does not do lives in this recipe:

- `record/`: event record decode (General Media, DRAM, Memory Module, Memory Sparing, Dynamic Capacity) into the summary and fields of the log entry. libcxlmi returns the records; it does not decode them.
- `ccid/common/transport.*`: receives the Event Notification requests a device sends and ACKs them. libcxlmi only sends requests.
- `ccid/requester/Handler.*`: runs the libcxlmi commands, which block for up to the 2 s response timeout, on one worker thread per endpoint, so the event loop is never blocked.

libcxlmi is built from `common/lfopenbmc/recipes-support/libcxlmi` with its D-Bus scan pointed at the CodeConstruct mctpd (`-Dmctpd=codeconstruct`). ccid finds endpoints itself, through the MCTPReactor `configured_by` association, so it does not use that scan.

## Enabling CCI on a platform

The recipes live in `common/lfopenbmc/recipes-downstream/cci` and carry no platform-specific code. To enable them on a platform:

1. Add a `CCIDevice` record to the entity-manager configuration of the board that carries the CXL device, next to its `MCTPI2CTarget` (or other MCTP) record:

   ```json
   {
       "EventMode": "Notification",
       "MCTPEventInterruptPolicy": 15,
       "Name": "CXL",
       "Type": "CCIDevice"
   }
   ```

   | Property | Required | Meaning |
   | --- | --- | --- |
   | `EventMode` | no (not set = off) | `Notification` or `Polling`, see [Event modes](#event-modes). Without it ccid does not handle the device's events. |
   | `MCTPEventInterruptPolicy` | required by `Notification` | Event logs the device notifies for. Bits 0-3 select the Informational, Warning, Failure and Fatal logs. Bit 4 (Dynamic Capacity) is ignored; ccid leaves that log to the host. Bits 15:5 are reserved (CXL r3.1 Table 8-57). |
   | `PollingIntervalSec` | required by `Polling`, optional for `Notification` | Seconds between two polls, 1 to 86400 (one day). With `Notification` it is the fallback: ccid polls only if the device does not take the policy. |

   `Polling` does not take `MCTPEventInterruptPolicy`. ccid checks these rules when it reads the record; a record that breaks one is logged and its event handling is turned off.

   The record has no EID: ccid takes it from the MCTP endpoint whose `configured_by` association points at the record.

2. Install the daemon in the image. `libcxlmi` is pulled in as a runtime dependency.

   ```bitbake
   IMAGE_INSTALL:append = " cxl-ccid"
   ```

3. Optional: install a DIMM map as `/usr/share/ccid/dimm-map.json` from the platform's `cxl-ccid_%.bbappend`. ccid reads it once at start and adds the DIMM after the Location of a General Media or DRAM event whose Channel and Rank are both valid, e.g. `Location: Channel 2, Rank 0, ...; DIMM: DIMM_B0 (J2)`.

   ```json
   {
       "My_CXL_Board": [
           {"Channels": [0, 1], "Ranks": [0, 1], "Name": "DIMM_A0 (J1)"},
           {"Channels": [2, 3], "Ranks": [0, 1], "Name": "DIMM_B0 (J2)"}
       ]
   }
   ```

   A key is a board name: the parent of the device's inventory path (`My_CXL_Board` of `.../board/My_CXL_Board/CXL`), matched as a whole. An entry names the DIMM for every listed Channel at every listed Rank.

   Without the file, or when the board, Channel or Rank is not listed, the event is logged without a DIMM. A malformed file is logged as an error and ignored as a whole.

## Architecture at a glance

At runtime, the CXL device is exposed by MCTP as an endpoint object on D-Bus. The daemon finds the configured device by walking the MCTP endpoint tree and then resolving the `configured_by` association back to the inventory object.

On a Yosemite5 CXL board, for example, the endpoint is:

- EID 10
- Network 1
- Associated inventory object:
  `/xyz/openbmc_project/inventory/system/board/Yosemite5_CXL_Victoria_Falls/CXL`

The daemon then reads the Entity Manager property and configures the MCTP Event Notification policy before sending the initial CCI commands.

## What the daemon does

`ccid` performs the following startup steps for a valid CCI endpoint:

1. Watch mctpd for MCTP endpoints being added, removed or changing Connectivity, then discover the endpoints already on D-Bus. Watching first means an endpoint that appears during the scan is not missed.
2. Filter for CCI-capable endpoints by checking `SupportedMessageTypes` for the CCI message type `0x08`.
3. Resolve the device inventory object through the endpoint `configured_by` association.
4. Read the event settings (`EventMode`, `MCTPEventInterruptPolicy`, `PollingIntervalSec`) from Entity Manager.
5. Issue the initial device-level CCI sequence:
   - Identify
   - Set Timestamp
   - Set MCTP Event Interrupt Policy: the configured logs in `Notification` mode, `0` (off) otherwise
6. Unless `EventMode` is not set, drain the configured event logs once. Records added while ccid was not
   running (BMC reboot, ccid restart) raised no notification ccid saw; draining
   them empties the logs so that the next record notifies again.
7. In `Polling` mode, poll the configured event logs every `PollingIntervalSec` seconds (see [Event modes](#event-modes)).

## Expected runtime verification

The daemon starts automatically and logs its status through `journalctl -u ccid`.

The following log capture, from a Yosemite5 CXL board, is the expected successful startup sequence:

```text
Sep 02 20:23:07 bmc systemd[1]: Started CXL Type 3 CCI over MCTP Daemon.
Sep 02 20:23:07 bmc ccid[1734]: watching MCTP endpoints and scanning the existing ones
Sep 02 20:23:07 bmc ccid[1734]: found 3 MCTP endpoint objects to scan
Sep 02 20:23:07 bmc ccid[1734]: EID 10 net 1: supports CCI (0x08), will initialise
Sep 02 20:23:07 bmc ccid[1734]: EID 10: configured_by /xyz/openbmc_project/inventory/system/board/Yosemite5_CXL_Victoria_Falls/CXL
Sep 02 20:23:07 bmc ccid[1734]: EID 10: sending Identify
Sep 02 20:23:07 bmc ccid[1734]: skipping non-CCI endpoint /au/com/codeconstruct/mctp1/networks/1/endpoints/8
Sep 02 20:23:07 bmc ccid[1734]: skipping non-CCI endpoint /au/com/codeconstruct/mctp1/networks/1/endpoints/9
Sep 02 20:23:07 bmc ccid[1734]: ccid started
Sep 02 20:23:07 bmc ccid[1734]: EID 10: Identify response received
Sep 02 20:23:07 bmc ccid[1734]: EID 10: setting timestamp
Sep 02 20:23:07 bmc ccid[1734]: EID 10: Set Timestamp response received
Sep 02 20:23:07 bmc ccid[1734]: EID 10: device timestamp verified, 12 ms off the BMC clock
Sep 02 20:23:07 bmc ccid[1734]: EID 10: Notification event mode, enabling MCTP Event Notification policy mask 0xf
Sep 02 20:23:07 bmc ccid[1734]: EID 10: Set MCTP Event Interrupt Policy response received
Sep 02 20:23:07 bmc ccid[1734]: CXL EID 10 net 1 initialised
```

This confirms the daemon is healthy and the device has accepted the initial configuration sequence.

### Operational note

Set Timestamp takes nanoseconds since the epoch. ccid reads the device clock back with Get Timestamp and compares it to the BMC clock with a 1 s tolerance; a larger offset is logged as a warning but does not stop initialization. The key success indicator is the final `CXL EID 10 net 1 initialised` message and the applied MCTP Event Notification policy.

### Event modes

`EventMode` in the `CCIDevice` record selects how ccid learns about new event
records. Without it, event handling is off: ccid sets the MCTP Event Interrupt
Policy to `0` and neither drains nor polls the event logs. A value other than
`Notification` or `Polling`, or a record that breaks the rules above, is
logged and treated the same way.

- `Notification`: ccid sets the MCTP Event Interrupt Policy to the
  configured logs, and the device sends an Event Notification (`0x0106`) when
  a record is added. ccid ACKs it and drains the flagged logs. ccid does not
  poll, unless Set MCTP Event Interrupt Policy fails and `PollingIntervalSec`
  is set: then ccid polls the configured logs at that interval instead.
- `Polling`: ccid sets the MCTP Event Interrupt Policy to `0`, so the device
  sends no notification, and drains the Informational, Warning, Failure and
  Fatal logs every `PollingIntervalSec` seconds. An empty log costs one Get Event
  Records per log and logs nothing. Use it for firmware that does not send
  Event Notifications.

```json
{
    "EventMode": "Polling",
    "Name": "CXL",
    "PollingIntervalSec": 60,
    "Type": "CCIDevice"
}
```

Each drain, from a notification or a poll, goes through the same per-endpoint
queue, so two drains never read and clear the same records. The settings are
read every time ccid initialises the device, so a changed record applies the
next time the endpoint appears or recovers, or when ccid restarts.

## Prerequisites

- The CXL board is installed and powered.

## Service check

Check the daemon status and recent logs:

```sh
systemctl status ccid
journalctl -u ccid
```

A successful initialization for EID 10 includes:

```text
EID 10: configured_by /xyz/openbmc_project/inventory/system/board/Yosemite5_CXL_Victoria_Falls/CXL
EID 10: Identify response received
EID 10: Set Timestamp response received
EID 10: Notification event mode, enabling MCTP Event Notification policy mask 0xf
EID 10: Set MCTP Event Interrupt Policy response received
CXL EID 10 net 1 initialised
```

## ccitool usage

`ccitool` is the operator-facing utility for direct CCI validation. It can run while `ccid` is active. It opens an unbound AF_MCTP requester socket, while `ccid` owns the device lifecycle and the background initialization path.

General syntax:

```sh
ccitool <eid> <command> [arguments]
```

### Identify device

```sh
ccitool 10 identify
```

Expected output:

```text
VendorID:      0x177D
DeviceID:      0xC1E0
ComponentType: 0x03 (Type3)
```

### Identify memory device

```sh
ccitool 10 memdev-identify
```

Prints the Identify Memory Device (4000h) output: FW revision, capacities
(in 256 MiB units), the size of each event log, LSA size and poison
capabilities. The Dynamic Capacity event log size tells whether the device
has Dynamic Capacity at all: 0 means no Dynamic Capacity event log.
libcxlmi expects the 45h-byte CXL r3.1 response; a device that returns the
shorter 43h-byte response from before Dynamic Capacity existed fails the
command.

### Read and set timestamp

Read the device timestamp:

```sh
ccitool 10 get-timestamp
```

Set the timestamp to the current BMC Linux time:

```sh
ccitool 10 set-timestamp now
```

Or explicitly provide a Unix epoch time in seconds:

```sh
ccitool 10 set-timestamp 1788290000
```

The CCI timestamp is nanoseconds since the epoch: ccitool converts the seconds given on the command line, and `get-timestamp` prints the device time in nanoseconds, as a date, and its offset from the BMC clock.

### Read health information

```sh
ccitool 10 health
```

Example healthy response:

```text
HealthStatus:     0x00
MediaStatus:      0x00
LifeUsed:         0%
Temperature:      48
DirtyShutdowns:   0
```

### Read event records

```sh
ccitool 10 get-events 0
ccitool 10 get-events 1
ccitool 10 get-events 2
ccitool 10 get-events 3
```

The log classes are:

- `0 = Informational`
- `1 = Warning`
- `2 = Failure`
- `3 = Fatal`

An empty log reports:

```text
Records: 0  overflow=0 more=0
```

### Configure MCTP Event Notification

Read the current CXL MCTP Event Notification policy:

```sh
ccitool 10 get-mctp-event-irq-policy
```

Enable notifications for the four event logs ccid drains:

```sh
ccitool 10 set-mctp-event-irq-policy 0xf
```

The bits of the setting:

| Bit | Event log |
| --- | --- |
| 0 | Informational |
| 1 | Warning |
| 2 | Failure |
| 3 | Fatal |
| 4 | Dynamic Capacity (not enabled, see below) |
| 15 | Background Operation completed (not enabled by ccid) |

`set-mctp-event-irq-policy` also prints the settings the device reports as
applied, and ccid logs a warning when they differ from the request. libcxlmi
does not return the Set MCTP Event Interrupt Policy output (CXL r3.1
Table 8-57), so both read them back with Get MCTP Event Interrupt Policy.

ccid never enables bit 4 and never reads or clears the Dynamic Capacity Event
Log, even if the Entity Manager configuration asks for it. Its records are
requests the host must answer (CXL r3.1 Table 8-50); the BMC clearing them
could break the host's Dynamic Capacity flow.

Verify the value:

```sh
ccitool 10 get-mctp-event-irq-policy
```

Expected result:

```text
MCTP Event Notification policy: 0x000F
  Informational:    enabled
  Warning:          enabled
  Failure:          enabled
  Fatal:            enabled
  Dynamic Capacity: disabled
```

### Read supported logs and Command Effects Log (CEL)

```sh
ccitool 10 get-logs
ccitool 10 get-log cel 0 200
```

The CEL is useful for validating the commands the device supports and for confirming the interface is behaving as expected.

## Known limitation

The current CXL test firmware does not generate CCI Event Notification messages (`0x0106`). As a result, the fully asynchronous event path cannot yet be validated end-to-end. Until it can, set `EventMode` to `Polling` (see [Event modes](#event-modes)); events then reach phosphor-logging up to one poll interval late.

The target flow is:

```text
Device Event Notification (0x0106)
  -> ccid ACK
  -> Get Event Records
  -> commit each record to phosphor-logging
  -> Clear Event Records
  -> repeat until the log is empty
```

When a firmware version supports this path, monitor it with:

```sh
journalctl -u ccid -f
busctl monitor xyz.openbmc_project.Logging
```

## TODO

- Wait for BMC NTP synchronization before `ccid` sends the initial CCI Set Timestamp.
- When the CXL firmware supports Event Notification (`0x0106`), validate the asynchronous path.

## Summary

This implementation provides a working CXL CCI-over-MCTP bring-up path, verified on Yosemite5. The daemon correctly discovers the endpoint, resolves the inventory configuration, applies the MCTP Event Notification policy, and enables basic device interaction using CCI. The associated `ccitool` utility provides a straightforward way to validate the response path for common operations including identify, timestamp, health, and event policy checks.
