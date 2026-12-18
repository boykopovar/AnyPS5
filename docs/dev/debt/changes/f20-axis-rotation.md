# libSceNKWebKit

## add Unknown function info

- [TransformationMatrix::rotate3d(axis, angle)](../../../core/libs/prx/libSceNKWebKit/src/AxisRotation.cpp) - console execution and version equivalence are unverified. Uses the existing 128-byte matrix layout and [TransformationMatrix.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/transforms/TransformationMatrix.cpp): normalizes the axis, preserves the zero-axis no-op and major-axis paths, takes degrees, and post-multiplies through the existing export. Inaccessible accessed guest matrices throw instead of faulting. Closes when: measured on a PS5.
