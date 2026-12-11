# libSceLibcInternal

## add Functional

- [std::_Mpunct<char> and std::_Mpunct<wchar_t> virtuals](../../../core/libs/prx/libSceLibcInternal/Mpunct.cpp) (libSceLibcInternal) - implements the 18 `do_decimal_point`, `do_thousands_sep`, `do_grouping`, `do_curr_symbol`, `do_positive_sign`, `do_negative_sign`, `do_frac_digits`, `do_pos_format`, and `do_neg_format` exports using the facet layout from [microsoft/STL xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon#L106-L185) and `SceV2MoneypunctFacet`. The console's `libSceLibcInternal.sprx` was not read and no title was observed calling these exports on hardware.
