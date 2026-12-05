# libc

## add Functional

- [std::__1::locale](../../../core/libs/prx/libc/src/LibcxxLocale.cpp) (libc) - the classic locale holds nine exported facet ids, seven without a facet object. For these slots, `has_facet` is true and `use_facet` throws `NotImplemented_nid_no_patch` until a guest facet is installed. `global`, the named and the combining constructors are not exported, so the default constructor gives the classic locale. The locale operations follow [LLVM libc++ 17 locale.cpp](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/locale.cpp): a shared reference-counted implementation, "C" for the classic locale, "*" after an install, `bad_cast` for an absent facet. The one-pointer object follows libc++ 17 `<__locale>` and points to a host object. A null locale, a negative id and a misaligned facet or one without `__on_zero_shared` throw `invalid_argument`, where libc++ crashes or throws `length_error`.
