# libSceNKWebKit

## add Functional

- [Filter operation 610 blend exports](../../../core/libs/prx/libSceNKWebKit/src/FilterOperation.cpp) (libSceNKWebKit) - not compared with a console module. `BlurFilterOperation::blend(const FilterOperation*, double, bool)` and `DropShadowFilterOperation::blend(const FilterOperation*, double, bool)` follow WebKit 610 (`43f3e97af583`) without non-negative clamping, using `lround` rounding and 8-bit `premultipliedCeiling`/`unpremultiplied` color blending. The 610 blend and equality paths read only immutable payload and color fields without copying mutable `refCount`s. Both stop outside WebKit 610. Drop shadow stops on non-finite or out-of-range integer results. Unreadable inputs, unwritable outputs, and unaligned or unwritable retained refcounts stop. Closes when: compared with a console module.
