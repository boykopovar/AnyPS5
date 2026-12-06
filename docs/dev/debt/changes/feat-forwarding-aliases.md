# libSceNetCtl

## change [Additional callable exports]

- [Additional callable exports](../../../core/libs/prx/libSceNetCtl/Export.cpp) - 19 entries present in both version-labelled images are import-resolution declarations only. None is listed in the pinned public 3.20 catalogue for this library. Neither label independently authenticates retail firmware provenance. Parameter lists, return types and behavior are unverified; parameterless `int` declarations are placeholders, not verified ABI contracts. Every entry throws through `NotImplemented_nid_no_patch`. Unidentified names use literal NID aliases. Identified candidate names match their NIDs in the [public symbol database](https://github.com/zecoxao/sce_symbols/blob/2883963a0a514ba6e77407a08ef4730a65e88254/aerolib.csv) or [supplemental catalog](https://github.com/claimore22/ps5rs/blob/2304be5131221bae0dac24b9767cabffda33f747/data/nids.csv).

## add Functional

- [InetStat initialization alias](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - `sceInetStatInit` calls `sceNetCtlInit`: the 13.40 module body is a 5-byte jump to the entry `sceNetCtlInit` exports. Its return value on a console is not measured. `sceInetStatTerm` is a bare return in that module, as `sceNetCtlTerm` is, so it has no return value to reproduce; it still throws.

# libSceSystemService

## change [USB storage aliases]

- [USB storage aliases](../../../core/libs/prx/libSceSystemService/PendingExports.cpp) and [USB exports](../../../core/libs/prx/libSceUsbStorage/Export.cpp): direct-jump signatures are matched to the supplied USB module. RequestMap/RequestMapWSB take six arguments; the two extra helper arguments are internal. IsExist takes a device, directory and byte output, with a separate boolean failure result. Callbacks receive an event pointer and user data. Device information writes 824 bytes, device lists hold eight 32-bit IDs, and mount-point outputs occupy 128 bytes. Event/device field meanings and initialization attributes remain unresolved. Every alias calls the libSceUsbStorage export of its name with that export's arguments.
