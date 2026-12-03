# libScePlayGo

## add Functional

- [scePlayGoSetInstallSpeed](../../../core/libs/prx/libScePlayGo/Export.cpp) (libScePlayGo) - rejecting a speed below 0 or above 2 with `SCE_PLAYGO_ERROR_BAD_SPEED`, before the mutex, follows [rps5e](https://github.com/keklick1337/rps5e/blob/7028192c3246/crates/ps5hle/src/playgo.rs)'s `cb_set_install_speed` and the in-tree `scePlayGoSetInstallSpeed2`, which rejects speeds above 2 and treats 0 as suspended; the firmware 13.42 module was not read here, so whether the v1 export checks the same range, keeps accepting 0, returns `0x80B2000D` rather than another code, and reports a bad handle before a bad speed are unmeasured.
