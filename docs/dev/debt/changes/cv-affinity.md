# libc

## add Functional

- [CPU partition](../../../core/libs/prx/libc/src/CpuPartition.cpp) (libc) - Linux isolation requires the glibc default pthread attribute API. The startup sweep and default attributes cover existing threads and ordinary host thread creation. A third-party library can bypass the guest set by creating a thread with explicit native pthread attributes from a driver thread or setting its own native affinity. Changes to the launch cpuset after initialization are not monitored. Closes when: host thread creation and affinity remain partitioned for explicit native attributes and after cpuset changes. Labels: code, linux
