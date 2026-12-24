# shader

## add Functional

- [Rect-list rectangles without an area](../../../core/shader/recompiler/SpirvBackend/src/RectListShaders.cpp) (shader recompiler) - a rectangle whose three positions share their x or their y draws nothing, since it covers no sample whatever its fourth corner is. This is not measured on the console. A rectangle that is not axis-aligned, or whose positions are infinite or differ in W, is still reported as a fault.
