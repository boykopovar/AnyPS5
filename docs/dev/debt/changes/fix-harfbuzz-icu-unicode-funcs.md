# libharfbuzz

## change [hb_icu_get_unicode_funcs]

- [hb_icu_get_unicode_funcs](../../../core/libs/prx/libharfbuzz/Buffer.cpp) forwards to the bundled [HarfBuzz 10.0.1 ICU integration](https://github.com/harfbuzz/harfbuzz/blob/a1d9bfe62818ef0fa9cf63b6e6d51436b1c93cbc/src/hb-icu.cc) built into `harfbuzz_backend` with `HAVE_ICU` and the project's bundled `icu_common` data. The 3.20 export inventory records NID C6C97DqLp4M. The result is a borrowed immutable singleton for this backend's buffers. The console's ICU data, signature and object layout are unverified.
