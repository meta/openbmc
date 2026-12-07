Fleet tooling reads BMC sensors and Redfish sensor events by sensor name. The
BMC shall:

- Report every sensor with either a valid reading or an explicit non-OK
  status. A sensor that cannot be read shall not disappear.
- Log threshold crossings and unreadable sensors as Redfish events with the
  standard message IDs `SensorEvent.ReadingAboveUpperCriticalThreshold`,
  `SensorEvent.ReadingBelowLowerCriticalThreshold`, and
  `SensorEvent.InvalidSensorReading`, with the sensor name as the first
  message argument.
- Where Bletchley2 has an equivalent sensor, use the name that fleet tooling
  matches:

| Sensor name                                                                                                                                       | Tooling failure mode                  |
|---------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------|
| `SCM_INLET_TEMP_C`, `SCM_TEMP_C`                                                                                                                  | `BMC_SCM_INLET_TEMPERATURE_VIOLATION` |
| `SCM_P12V_VOLT_V`, `SCM_P1V0_VOLT_V`, `SCM_P1V2_VOLT_V`, `SCM_P1V8_VOLT_V`, `SCM_P2V5_VOLT_V`, `SCM_P3V3_VOLT_V`, `SCM_P5V_VOLT_V`, `SCM_PGPPA_VOLT_V` | `BMC_SCM_VOLTAGE_SENSOR_VIOLATION`    |
| `SCM_P3V_BAT_VOLT_V`                                                                                                                              | `BMC_SCM_CMOS_VOLTAGE`                |

Required by tooling failure modes `BMC_BAD_SENSOR`,
`BMC_SCM_INLET_TEMPERATURE_VIOLATION`, `BMC_SCM_VOLTAGE_SENSOR_VIOLATION`, and
`BMC_SCM_CMOS_VOLTAGE` (all tooling P2, provisional). Open items in the tooling
spec: whether Bletchley2 has a DC-SCM, and which board carries the RTC coin
cell (HWE to confirm).
