# libcairo

## add Functional

- [Context guest pointer checks](../../../core/libs/prx/libcairo/Context.cpp) (libcairo) - console behaviour on faulted pointers is unmeasured. Cairo 1.18.0 dereferences them, so `GuestFault_nid_no_patch` covers: an unreadable `matrix` (`cairo_transform`, `cairo_set_matrix`), an unwritable one (`cairo_get_matrix`), an inaccessible coordinate (the four coordinate transforms), an unwritable non-null `dashes` or inaccessible non-null `offset` (`cairo_get_dash`), and an unwritable non-null output (`cairo_get_current_point`, the four extents calls), before partial outputs. On a context in error the transforms, `cairo_set_matrix`, `cairo_set_dash` and `cairo_get_dash` return first, as Cairo does. Unreadable `cairo_set_dash` arrays still call `NotImplemented_nid_no_patch`, as Cairo can stop before the unreadable element; Cairo reads a checked array in place, so unmapping it during the call faults the host. Coordinate transforms keep aliased pointers aliased.
