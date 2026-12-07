The BMC shall restore the Mac from an IPSW image over USB, without a technician
on site, using the libimobiledevice tools (`idevicerestore`) running on the
BMC: enter DFU mode, then run the restore. The BMC shall cache macOS restore
images in its local storage, and shall report restore progress and the final
result. A restore that fails to start shall fail with an error that is
distinct from a failure part-way through.

Required by tooling failure mode `SYSTEM_IPSW_RESTORE_START_FAILURE` (system
component, tooling P1): the IPSW restore fails to start.
