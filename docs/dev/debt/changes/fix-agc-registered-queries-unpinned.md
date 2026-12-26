# libc

## change [Leases while a mutation waits for an unpinned range]

- [Leases while a mutation waits for an unpinned range](../../../core/libs/prx/libc/src/GuestAllocations.cpp) (libc) - whether the console keeps memory visible to GPU work submitted while a release or reprotect of it is pending is unknown; not measured on hardware. A mutation that finds its range leased leaves that range out of the leases taken by `GuestAllocationsAcquire` and `GuestAllocationsAcquireAll` until the mutation ends, so GPU work that takes those leases in that time does not see the memory the guest is releasing or reprotecting; `GuestAllocationsAcquireRegistered`, which the unit shadow retire loops take, still lists it, and so does `GuestAllocationsRegisteredReadableEnd`, which answers the registry queries without taking a lease.
