# libSceNKWebKit

## add Functional

- [WebCore::DeviceMotionData::create()](../../../core/libs/prx/libSceNKWebKit/src/DeviceMotionData.cpp) (libSceNKWebKit) - not compared with a console module. Reuses `LegacyDeviceMotionData` (48 bytes, `refCount` at 0) and `LegacyDeviceRef` from `DeviceMotionAbi.hpp`, zero-initializing `acceleration`, `accelerationIncludingGravity`, `rotationRate` and `interval` (all 16 bytes zeroed so `interval` is disengaged with zero value regardless of `Optional<double>` field order). Closes when: compared with a console module.

## remove | `_ZN7WebCore16DeviceMotionData6createEv` | `nRNa+ZeFvnY` |
