# libcurl

## change [Environment]

- [Environment](../../../core/libs/prx/libcurl/Export.cpp) - on Windows, internal curl proxy and configuration lookups still consult the host environment. Console environment behavior and allocation sequence remain unverified. The exported accessor copies the guest libc value through the active strdup callback on both hosts; pinned [curl 7.81.0 getenv.c](https://github.com/curl/curl/blob/801bd5138ce31aa0d906fa4e2eabfc599d74e793/lib/getenv.c) uses strdup on POSIX and realloc with GetEnvironmentVariableA on Windows.
