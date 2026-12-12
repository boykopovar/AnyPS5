# libSceNKWebKit

## add Functional

- [WTF JSON serialization](../../../core/libs/prx/libSceNKWebKit/src/WtfJson.cpp) - the guest vtable layout, string return ABI and on-console escaping are unverified. [Value::toJSONString](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/JSONValues.cpp#L568-L574) and the [object writer](../../../core/libs/prx/libSceNKWebKit/src/WtfJsonObject.cpp) use the existing value writer's [escaping for keys and strings](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/JSONValues.cpp#L784-L797). The [11.x source](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/JSONValues.cpp#L748-L761) uses StringBuilder's different quoting rules. Missing writer slots, inconsistent order storage and keys absent from the map throw. Guest storage and callback addresses must be valid.

## remove `_ZNK3WTF8JSONImpl5Value12toJSONStringEv`

## remove `_ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE`

## remove `_ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE`
