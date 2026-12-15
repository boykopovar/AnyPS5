# libSceAgcDriver

## add Opt-in draw paths

- [Digest epoch memo](../../../core/libs/prx/libSceAgcDriver/Execution/src/GuestMemory.cpp) (libSceAgcDriver) - with `APS5_DIGEST_EPOCH_MEMO=1`, a page-digest match reused within one collect epoch misses a guest write outside `GuestArena::HostWrite` and the scoped driver stores, which is not logged; the memo is not verified on titles; `APS5_VERIFY_DIGEST_EPOCH_MEMO=1` compares on every hit and logs `[digest-memo] verify:`. The memo assumes, as on hardware, that a CPU store later GPU work reads is ordered by a submission or a GPU wait, and sees a GPU write with no driver store only at the next ordering point. Logged writes are widened to the aliases the Windows mappings list; a file view, more than four ranges, any write off Windows, an unranged proof break and a log overflow (4096 records) end every match. A surface whose aliases cannot be listed is never memoized. Closes when: verify shows no disagreement on the titles that use it.
