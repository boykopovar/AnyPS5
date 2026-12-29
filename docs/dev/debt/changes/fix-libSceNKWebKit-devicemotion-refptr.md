# libSceNKWebKit

## add Functional

- [DeviceMotionData::create RefPtr slots](../../../core/libs/prx/libSceNKWebKit/src/DeviceMotionData.cpp) (libSceNKWebKit) - if a slot cannot be restored after a failed clear (for example the guest unmaps or reprotects it concurrently), the reference read from it is retained rather than released because the slot may still own it; the slot may then be torn and the caller cannot tell a restored slot from a damaged one, and the console's behaviour for such a torn slot is unverified. Closes when: compared with the console.
