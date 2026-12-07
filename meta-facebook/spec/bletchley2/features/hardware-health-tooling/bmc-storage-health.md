If the BMC keeps its persistent partition (`/run/mnt-persist`) on eMMC, UFS, or
other storage that can fail into read-only mode, the BMC shall detect when that
partition becomes read-only and log the event
`Bad persistent partition: /run/mnt-persist is read-only`. Fleet tooling
matches this message exactly.

Required by tooling failure mode `BMC_UNHEALTHY_EMMC` (tooling P2,
provisional). Bletchley2 is expected to use UFS rather than eMMC for BMC
storage, though this is not final. The tooling spec asks for the BMC storage
technology to be verified at EVT.
