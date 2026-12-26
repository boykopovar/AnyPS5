# libkernel_sys

## change [revoke]

- [revoke](../../../core/libs/prx/libkernel_sys/Export.Discovery.cpp) (libkernel_sys) - a character device throws, because device revocation is not modelled. `/dev/null`, `/dev/random` and `/dev/urandom` are found by `stat` as character devices, so they throw; any other `/dev` name fails with `ENOENT`, because guest paths have no `/dev`. Other paths follow FreeBSD 11 `sys_revoke`: path errors as `stat` reports them, and `EINVAL` for anything that is not a character device.
