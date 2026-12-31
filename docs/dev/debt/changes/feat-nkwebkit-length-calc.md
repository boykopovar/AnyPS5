# libSceNKWebKit

## add Functional

- [Calculated length constructors and nonNanCalculatedValue](../../../core/libs/prx/libSceNKWebKit/src/LengthValue.cpp) (libSceNKWebKit) - not compared with a console module. `Length::Length(Ref<CalculationValue>&&)` (`C1`/`C2`) consumes the caller's single reference into the shared handle map, clears the caller's slot and writes the title-version `Length` layout; `Length::nonNanCalculatedValue(int)` evaluates against `static_cast<float>(maxValue)` and maps only `NaN` to `0`, matching [610.2.8 Length.cpp](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/Length.cpp). Null `CalculationValue` pointers, non-calculated lengths and unknown handles call `GuestFault_nid_no_patch`. Closes when: compared with a console module.
