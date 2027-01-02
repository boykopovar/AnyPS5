# libc

## add Functional

- [std::__1::locale](../../../core/libs/prx/libc/src/LibcxxLocale.cpp) (libc) - which locale names the console's libc++ accepts is not measured: named constructors take "C" and "", as console `setlocale` takes only "C", and throw `runtime_error` for other names. A `std::string` name is judged up to its first zero byte, as `newlocale` reads it, and kept whole. It follows [LLVM libc++ 17 locale.cpp](https://github.com/llvm/llvm-project/blob/llvmorg-17.0.6/libcxx/src/locale.cpp), not a console module; the object behind the pointer is a host object. The combining constructors are not exported. A named locale shares the classic facets except `collate<char>`. A null locale, negative id or misaligned or incomplete facet throws `invalid_argument`, where libc++ crashes or throws `length_error`. Closes when: the names are measured on a PS5
