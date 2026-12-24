# libc

## change [NID breakpoint table

- [NID breakpoint table: name lookup](../../../core/libs/prx/libc/src/DebugNidBreakpoints.cpp) (libc): the table only records NIDs from `ANYPS5_DEBUG_NIDS`, and no call path consults it. No name is resolved through a name table.

## add Functional

- [NID stop registry](../../../core/libs/prx/libc/src/DebugNidStops.cpp) (libc): `Hit` blocks the calling thread until `Continue` with its id, and holds no registry or table lock while it waits. Nothing checks that the caller holds no host lock, no call path calls `Hit` yet, and there is no timeout, so a stopped thread that another thread waits for stalls the title. The registry holds 64 stops; a full registry returns at once and counts the skipped hit. It keeps at most six argument words, because the relinker does not record how many arguments an import takes.
