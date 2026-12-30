# shader

## add Functional

- [Host interpolation on NVIDIA](../../../core/shader/recompiler/Optimization/src/HostInterpolationChecker.cpp) (shader recompiler) returns a value that is equal at all three vertices slightly off when W differs between them, where the console returns it exactly. An input that reaches a rounding, a conversion to an integer or an equality compare without arithmetic in between is read per vertex. One that reaches an ordered compare (`v >= 1.0`) is not, so such a compare can be wrong on pixels where both sides are equal. `APS5_NO_HOST_INTERPOLATION_FIRST=1` reads every input per vertex.
