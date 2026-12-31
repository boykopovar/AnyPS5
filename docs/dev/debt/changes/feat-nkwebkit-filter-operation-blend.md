# libSceNKWebKit

## add Functional

- [Filter operation 610 blend exports](../../../core/libs/prx/libSceNKWebKit/src/FilterOperation.cpp) (libSceNKWebKit) - not compared with a console module. `BlurFilterOperation::blend(const FilterOperation*, double, bool)` and `DropShadowFilterOperation::blend(const FilterOperation*, double, bool)` follow WebKit 610 (`43f3e97af583`) without non-negative clamping, using `lround` rounding and 8-bit `premultipliedCeiling`/`unpremultiplied` color blending. `DropShadowFilterOperation::blend` stops outside WebKit 610. Unreadable inputs, unwritable outputs, and unaligned/unwritable extended color refcounts stop. Closes when: compared with a console module.
