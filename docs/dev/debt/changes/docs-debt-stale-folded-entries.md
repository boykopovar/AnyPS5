# libSceAppInstUtil

## change [Additional callable exports]

- [Additional callable exports](../../../core/libs/prx/libSceAppInstUtil/Export.cpp) - 26 entries present in both version-labelled images; neither label authenticates retail firmware provenance, and parameter lists, return types and behavior past the early checks are unverified. Ten are parameterless throws through `NotImplemented_nid_no_patch`; seven are parameterless and return `ErrorNotInitialized` before throwing; nine take placeholder arguments and check null pointers and `ErrorNotInitialized` before throwing. Unidentified names use literal NID aliases. Data exports require separate layout and ownership analysis. Identified candidate names match their NIDs in the [public symbol database](https://github.com/zecoxao/sce_symbols/blob/2883963a0a514ba6e77407a08ef4730a65e88254/aerolib.csv) or [supplemental catalog](https://github.com/claimore22/ps5rs/blob/2304be5131221bae0dac24b9767cabffda33f747/data/nids.csv).

# libSceVdecShevc

## change [Additional callable exports]

- [Additional callable exports](../../../core/libs/prx/libSceVdecShevc/Export.cpp) - 6 entries present in both version-labelled images; neither label authenticates retail firmware provenance, and behavior and signatures beyond `void* handle` are unverified. Each returns `SCE_SDEC_SW_HEVC_NO_DECODER` when `HasNoDecoder(handle, __func__)` holds and otherwise throws through `NotImplemented_nid_no_patch`. Unidentified names use literal NID aliases. Data exports require separate layout and ownership analysis. Identified candidate names match their NIDs in the [public symbol database](https://github.com/zecoxao/sce_symbols/blob/2883963a0a514ba6e77407a08ef4730a65e88254/aerolib.csv) or [supplemental catalog](https://github.com/claimore22/ps5rs/blob/2304be5131221bae0dac24b9767cabffda33f747/data/nids.csv).

# libSceVideodec2

## change [libSceVideodec2 additional exports]

- [libSceVideodec2 additional exports](../../../core/libs/prx/libSceVideodec2/InventoryExports.cpp) - these name/NID pairs are present in the 13.60 export inventory. All three take typed parameters and validate decoder handles, guest pointers, structure sizes and slice/output fields before throwing through `NotImplemented_nid_no_patch` (see Functional); post-gate decoding is not implemented. Parameter lists and return types are unverified on a console.
