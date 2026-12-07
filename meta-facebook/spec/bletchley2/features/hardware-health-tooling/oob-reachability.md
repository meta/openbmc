The BMC shall answer ICMP ping and accept SSH connections on its OOB management
interface whenever it is running, independent of sled state, including when
every sled is powered off or absent.

Fleet tooling probes ping and SSH separately and classifies the results:

- `BMC_OOB_EXTERNAL_PING_FAILED` (tooling P1): no ping response.
- `BMC_OOB_SSH_UNREACHABLE` (tooling P2): ping responds but SSH does not.
- `BMC_OOB_UNREACHABLE_VIA_BOTH_PING_AND_SSH` (tooling P2): neither responds.
- `BMC_OOB_UNDETERMINED_CONNECTION_FAILURE`, `BMC_OOB_PROXY_FAILURE`, and
  `BMC_OOB_CONTROL_FAILURE` (tooling P2): other OOB connection and control
  failures. Their Bletchley2 inputs are not yet defined.

The base tooling spec's `BMC_OOB_PING_FAILURE` is removed on Bletchley2,
because `BMC_OOB_EXTERNAL_PING_FAILED` owns the same ping probe.
