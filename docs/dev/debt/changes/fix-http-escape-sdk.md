# libSceHttp

## change [sceHttpUriEscape]

- [sceHttpUriEscape](../../../core/libs/prx/libSceHttp/src/Uri.cpp) (libSceHttp) - short buffers receive whole units without a terminator or a size update. A PS5 wrote `hell` for `hello world` in four bytes ([oracle](https://github.com/mattias800/prosper/blob/9a9a4bd1b8474e3b930f79bea32c845229ed103c/prosper/tests/data/console_oracle/nethttp.golden.tsv#L31-L37)). The [13.42 module run on PC](https://github.com/boykopovar/AnyPS5/pull/12056#issuecomment-6500208629) confirmed 2,887 short-buffer cases and the RFC 3986 unreserved set at SDK 0x13420001. SDK 0x00990000 and 0x00FFFFFF escape `~` and preserve `*`, reversed at 0x01000000 and 0x13420001. Other legacy bytes and truncation follow the modern rules here. SDK zero follows the legacy rules. These extrapolations remain unmeasured.
