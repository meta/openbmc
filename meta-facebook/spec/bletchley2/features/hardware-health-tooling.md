The requirements in this section come from the Bletchley 2.0 BMC tooling spec,
`fbcode/rtp/knowledgebase/tooling_specs/components/bmc/platforms/bletchley2.yaml`
(version 1.0.0, a HACK-phase import of the 2026-10-27 "Bletchley_2_0_Tooling
Specification (DRAFT)" sheet). That spec lists the BMC failure modes that
fleet hardware-health tooling detects and remediates on Bletchley2. Each
feature below is BMC behavior that one or more of those failure modes depend
on.

The sheet behind the tooling spec was built largely from Bletchley 1.x
operations. In places it assumes 1.x hardware: one BMC managing every sled
through `power-ctrl sled<N>`, a shared USB mux, a motor-driven power button,
and an AST2600 BMC. The features below restate those requirements for
Bletchley2, where each BMC manages a single Mac.

A tooling priority (P0-P2) sets the order in which the tooling is built, not
when the BMC must deliver. Tooling priorities map to this document's
priorities as follows, unless the BMC needs the capability earlier, for
power-on:

| Tooling priority | BMC priority                |
|------------------|-----------------------------|
| P0               | P1 (needed for EVT entry)   |
| P1               | P2 (EVT exit gating)        |
| P2               | P3 (DVT exit gating)        |

| Tooling failure mode                        | Tooling priority | Covered by                                                       |
|---------------------------------------------|------------------|------------------------------------------------------------------|
| `BMC_NOT_ACCESSIBLE`                        | P0               | BMC Version Query                                                |
| `BMC_CONTROL_CAPABILITY_FAILURE`            | P0               | Control Capability Probe                                         |
| `BMC_OOB_EXTERNAL_PING_FAILED`              | P1               | OOB Reachability                                                 |
| `BMC_OOB_EXTERNAL_POWER_COMMAND_EXECUTION`  | P1               | Power Command Results                                            |
| `BMC_MOTOR_CONTROL_CAPABILITY_FAILURE`      | P1               | Power Button Control (Sled Management)                           |
| `BMC_OOB_CONTROL_FAILURE`                   | P2               | OOB Reachability                                                 |
| `BMC_OOB_PROXY_FAILURE`                     | P2               | OOB Reachability                                                 |
| `BMC_OOB_SSH_UNREACHABLE`                   | P2               | OOB Reachability                                                 |
| `BMC_OOB_UNDETERMINED_CONNECTION_FAILURE`   | P2               | OOB Reachability                                                 |
| `BMC_OOB_UNREACHABLE_VIA_BOTH_PING_AND_SSH` | P2               | OOB Reachability                                                 |
| `BMC_BAD_SENSOR`                            | P2               | Sensor Event Reporting                                           |
| `BMC_SCM_INLET_TEMPERATURE_VIOLATION`       | P2               | Sensor Event Reporting                                           |
| `BMC_SCM_VOLTAGE_SENSOR_VIOLATION`          | P2               | Sensor Event Reporting                                           |
| `BMC_SCM_CMOS_VOLTAGE`                      | P2               | Sensor Event Reporting                                           |
| `BMC_UNHEALTHY_EMMC`                        | P2               | BMC Storage Health                                               |
| `BMC_OOB_PING_FAILURE`                      | -                | Removed on Bletchley2: duplicate of `BMC_OOB_EXTERNAL_PING_FAILED` |
| `BMC_MISSING_SMBIOS_IPMI_DEVICE`            | -                | Removed on Bletchley2: Apple hosts expose no SMBIOS/IPMI device  |

The BMC also implements these failure modes from other components of the
Bletchley2 tooling spec:

| Tooling failure mode                 | Component | Tooling priority | Covered by                                |
|--------------------------------------|-----------|------------------|-------------------------------------------|
| `SYSTEM_USB_MUX_ENUMERATION_FAILURE` | system    | P1               | Mac USB Connection (Sled Management)      |
| `SYSTEM_DFU_MODE_ENTRY_FAILURE`      | system    | P1               | DFU and Recovery Mode (Sled Management)   |
| `SYSTEM_IPSW_RESTORE_START_FAILURE`  | system    | P1               | Automated Restore (Sled Management)       |
| `FW_INCOMPATIBLE`                    | system    | P2               | BMC Version Query                         |
| `FW_INSTRUCTION_FAILURE`             | system    | P2               | BMC Update (Firmware Update)              |

All of these failure modes are drafts in the tooling spec. Several of their
data inputs are still `PENDING`. The SCM and storage failure modes stay
provisional until EVT confirms whether Bletchley2 has a DC-SCM and which
storage the BMC uses.
