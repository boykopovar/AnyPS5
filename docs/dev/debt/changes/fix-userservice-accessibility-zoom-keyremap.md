# libSceUserService

## change [sceUserServiceGetAccessibilityKeyremapEnable, sceUserServiceGetAccessibilityZoom]

- [sceUserServiceGetAccessibilityKeyremapEnable, sceUserServiceGetAccessibilityZoom](../../../core/libs/prx/libSceUserService/Export.cpp) (libSceUserService) - report 0 for every logged-in user, as a PS5 did on firmware 11.60 and [13.40](https://github.com/boykopovar/AnyPS5/pull/9828#issuecomment-6938140737); a changed setting is not modelled. Any other user returns `0x80960105` with the output untouched, as 13.40 did for -1, 13.60 for 0 and a [PS4](https://github.com/boykopovar/AnyPS5/pull/9828#issuecomment-6500749463) for -1, 0, 255 and 999. This replaces "not modeled" in the entry on the getters' initialization gates. A known user who is not logged in is unmeasured. A null output returns `0x80960005` for any user. An unwritable output does too, as a host-safety fallback; the console's answer is unmeasured.
