# libcairo

## remove | `cairo_in_fill` | `akimK5gpdho` |

## add Functional

- [cairo_in_fill](../../../core/libs/prx/libcairo/Context.cpp) (libcairo) - a null context is an input on which bundled Cairo 1.18.0's `cairo_in_fill` reads `cr->status` and faults, so this export calls `GuestFault_nid_no_patch(__func__)` for it; the console's own handling of that input is unmeasured. Any other context reaches the `aps5_`-renamed backend: an object already in error answers 0 without running the fill callback, and otherwise the answer is whether the point falls in the current fill path, so a point on the path edge counts as inside.
