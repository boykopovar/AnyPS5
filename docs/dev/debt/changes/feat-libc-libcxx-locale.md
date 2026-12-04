# libc

## add Functional

- [std::__1::locale](../../../core/libs/prx/libc/src/LibcxxLocale.cpp) (libc) - the classic locale holds the nine exported facet ids, eight of them without a facet object: `has_facet` is true for those and `use_facet` throws `NotImplemented_nid_no_patch` until a guest facet is installed in that slot. `global`, the named and the combining constructors are not exported, so the default constructor gives the classic locale. The ten exports follow [LLVM libc++ 17 locale.cpp](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/locale.cpp): a shared reference-counted implementation, "C" for the classic locale, "*" after an install, `bad_cast` for an absent facet. The one-pointer object follows libc++ 17 `<__locale>`, not a console module; the implementation behind it is a host object. A null locale, a negative id and a misaligned facet or one without `__on_zero_shared` throw `invalid_argument`, where libc++ crashes or throws `length_error`.
