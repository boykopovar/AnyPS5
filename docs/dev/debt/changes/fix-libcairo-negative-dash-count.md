# libcairo

## add Functional

- [Context.cpp](../../../core/libs/prx/libcairo/Context.cpp) - `cairo_set_dash` with a negative count throws through `NotImplemented_nid_no_patch`. Cairo 1.18.0 stores the count as unsigned and cannot allocate count times 8 bytes, so the console most likely reports `CAIRO_STATUS_NO_MEMORY`; that answer is unmeasured and has no public Cairo call to set it.
