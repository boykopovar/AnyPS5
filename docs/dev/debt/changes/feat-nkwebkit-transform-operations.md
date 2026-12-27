# libSceNKWebKit

## add Functional

- [Transform operations](../../../core/libs/prx/libSceNKWebKit/src/TransformOperations.cpp) (libSceNKWebKit) - not compared with a console module. Identity, matrix, matrix3d, rotate, scale and skew follow [WebKit 613.1.17](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/transforms). Objects get the vtable and type numbers of the title's version: ten slots below 9.00, twelve from there. These stop by name: the `blend` slot below 6.00, except identity; from 9.00 `blend` with a composite operation other than Replace, and creating a rotate, scale or skew. The `blend` exports with `double, bool` stay stubs. Perspective keeps the form it was merged with. From 6.00 on `dump` stops too, before it touches the stream: a title's `TextStream` has 40 bytes there, the tree's 56, until #33273 brings both. Unreadable arguments and unwritable results throw; an object of another kind faults. Closes when: compared with a console module.
- [Transformation matrix functions](../../../core/libs/prx/libSceNKWebKit/src/TransformationMatrixBlend.cpp) (libSceNKWebKit) - not compared with a console module. `scale3d`, `rotate3d` with an axis and `inverse`, which returns the matrix and then a flag (below 6.00 the flag first), follow [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/transforms/TransformationMatrix.cpp); so does the blending behind the transform operations. The `blend`, `blend2` and `blend4` exports with only a progress are in the 3.20 list alone and stay stubs. The three-argument `std::hypot` is a plain square root of the sum, as libc++ defined it then, so huge values overflow as they would there. The console compiler may fuse multiply and add, which changes last digits. Null or unreadable matrices throw. Closes when: compared with a console module.
- [Calculated lengths](../../../core/libs/prx/libSceNKWebKit/src/LengthValue.cpp) (libSceNKWebKit) - not compared with a console module. `CalculationValue::create`, `Length::ref`, `Length::deref`, `valueForLength` and `floatValueForLength` share one handle map as in 613.1.17 [Length.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/Length.cpp). No export makes a calculated `Length` yet: the constructors that take a `CalculationValue` stay stubs, so its handles come from blending, which below 6.00 follows [610.2.8](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/Length.cpp). From 6.00 on `dump` of a node, or of a translate with a calculated length, stops as for the transform operations. A handle that no length owns calls `GuestFault_nid_no_patch`: upstream reads past the entry it does not find. Closes when: compared with a console module.

## change [WebCore layout helpers]

- [WebCore layout helpers](../../../core/libs/prx/libSceNKWebKit/src/WebCoreLayout.cpp) (libSceNKWebKit) - not compared with a console module. `valueForLength` and `floatValueForLength` read the `Length` of the title's version: below 6.00 the quirk byte comes before the type. They, the `GridPosition` setters and `unitedBoundingBoxes` follow the pinned [LengthFunctions.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/LengthFunctions.cpp), [GridPosition.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/style/GridPosition.cpp) and [FloatQuad.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/FloatQuad.cpp), whose functions read the same in 613.1.17. Spans are clamped to [-max, max]. Closes when: compared with a console module.

## remove [Calculated length ref-counting]

## remove `_ZN7WebCore24MatrixTransformOperation6createERKNS_20TransformationMatrixE`

## remove `_ZN7WebCore26IdentityTransformOperation6createEv`

## remove `_ZN7WebCore26Matrix3DTransformOperation6createERKNS_20TransformationMatrixE`

## remove `_ZNK7WebCore6Length3refEv`

## remove `_ZNK7WebCore6Length5derefEv`
