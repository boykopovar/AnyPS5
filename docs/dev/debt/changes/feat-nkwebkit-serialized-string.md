# libSceNKWebKit

## add Older callable exports

- [WebCore::SerializedScriptValue::toString](../../../core/libs/prx/libSceNKWebKit/src/SerializedScriptValueString.cpp) (NID `38zYSKmTGIc`) - The [first byte vector](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/bindings/js/SerializedScriptValue.h#L68-L131) is inferred at byte 8. The [string reader](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/bindings/js/SerializedScriptValue.cpp#L2152) accepts tag 16 only. Other tags, excessive lengths, truncated records and newer versions return null. Version limits are 7, 10 (also SDK zero) and 13. Using the 616 const method for this legacy symbol is inferred. Unreadable storage throws invalid_argument. Construction and general deserialization remain separate. Closes when: console results confirm layout, version limits and fault behavior.
