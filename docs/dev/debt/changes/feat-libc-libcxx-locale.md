# libc

## add Functional

- [std::__1::locale](../../../core/libs/prx/libc/src/LibcxxLocale.cpp) (libc) - follows [LLVM libc++ 17 locale.cpp](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/locale.cpp), not a console module; the object behind the pointer is a host object. The classic `codecvt<char32_t>` and `messages<char>` slots have no facet objects: `has_facet` is true and `use_facet` throws `NotImplemented_nid_no_patch` until a guest facet is installed. The combining constructors are not exported. Named constructors accept "C" and "", as console `setlocale` takes only "C", and throw `runtime_error` for other names; the names the console's libc++ accepts are not measured. A `std::string` name with an embedded zero throws `NotImplemented_nid_no_patch`. A named locale shares the classic facets except `collate<char>`. A null locale, negative id or misaligned or incomplete facet throws `invalid_argument`, where libc++ crashes or throws `length_error`.
