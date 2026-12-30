# shader

## add Functional

- [Host interpolation on NVIDIA](../../../core/shader/recompiler/Optimization/src/HostInterpolationChecker.cpp) (shader recompiler) returns a value that is equal at all three vertices slightly off when W differs between them, where the console returns it exactly. When native barycentrics are available, an input that reaches a rounding, a conversion to an integer or an equality compare without arithmetic in between is read per vertex, while one that reaches an ordered compare (`v >= 1.0`) is not and can be wrong on pixels where both sides are equal, and `APS5_NO_HOST_INTERPOLATION_FIRST=1` reads every input per vertex. Without native barycentrics, exact-sensitive inputs stay host-interpolated and `APS5_NO_HOST_INTERPOLATION_FIRST=1` does not change that path.
