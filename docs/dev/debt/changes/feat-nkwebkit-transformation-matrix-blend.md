# libSceNKWebKit

## add Functional

- [Transformation matrix legacy blend exports](../../../core/libs/prx/libSceNKWebKit/src/TransformationMatrixBlend.cpp) (libSceNKWebKit) - not compared with a console module. `blend`, `blend2` and `blend4` taking `(const TransformationMatrix&, double)` follow [WebKit 610.2.8](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/transforms/TransformationMatrix.cpp), including skipping interpolation when `from == to`, running decomposition without early returns for `progress == 0` or `1`, and reusing the existing version-aware `rotate` and `decompose4` helpers. The three-argument `std::hypot` is a plain square root of the sum, the console compiler may fuse multiply and add, and null or unreadable matrices throw. Closes when: compared with a console module.
