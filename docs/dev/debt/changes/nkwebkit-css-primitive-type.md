# libSceNKWebKit

## add Unknown function info

- [CSSPrimitiveValue::primitiveType](../../../core/libs/prx/libSceNKWebKit/src/CSSPrimitiveType.cpp) follows the [legacy CSS value unit bits](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/CSSValue.h) and [calc expression categories and virtual function order](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/CSSCalculationValue.h). Closes when: layout and dispatch are compared with a console module.

- [CSSPrimitiveValue::getFloatValue](../../../core/libs/prx/libSceNKWebKit/src/CSSPrimitiveType.cpp) follows the same release's unit categories, scale factors, float saturation and calc expression calls. Cross-conversion with unitless numbers uses the reference port's default-disabled resolution features. The console's feature flags and exception result layout have not been measured. Closes when: compared with console conversions and errors.

- [CSSPrimitiveValue::getStringValue](../../../core/libs/prx/libSceNKWebKit/src/CSSPrimitiveType.cpp) retains string, URI, attribute and font-family names and reports InvalidAccessError for other non-string units. The property and keyword IDs use the tables from [legacy WebKit](https://github.com/WebKit/WebKit/tree/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css), generated with its default PlayStation options including CSS compositing and box-decoration-break, and include SVG keywords. Name storage is shared within the two tables. Console feature switches, ID order and identity with atoms created elsewhere remain unverified.
