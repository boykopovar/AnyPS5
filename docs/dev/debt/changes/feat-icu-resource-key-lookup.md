# libSceIcu

## remove | `ures_getByKey` | `8WDJjbxNvCg` |

## remove | `ures_getStringByKey` | `apt8-c9wFxQ` |

## add Functional

- [Resource key lookup](../../../core/libs/prx/libSceIcu/ResourceFallback.cpp) (libSceIcu) - console ABI and ownership unverified for ures_getByKey and ures_getStringByKey. A null fill-in can allocate a host bundle. Guest ures_close still throws on non-null handles. Null keys report U_ILLEGAL_ARGUMENT_ERROR per [review of #24288](https://github.com/boykopovar/AnyPS5/pull/24288#pullrequestreview-5995886516), while the ICU [table reader](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/uresdata.cpp#L717) treats them as missing. Signatures follow [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/ures.h). Unreadable table keys or tables without backing data raise a guest fault.
