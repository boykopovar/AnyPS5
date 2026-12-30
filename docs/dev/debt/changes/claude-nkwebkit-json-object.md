# libSceNKWebKit

## add Functional

- [WTF::JSONImpl::Object](../../../core/libs/prx/libSceNKWebKit/src/WtfJsonObject.cpp) (libSceNKWebKit) - not compared with a console module. `writeJSON` follows [JSONValues.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/JSONValues.cpp#L784-L797). `writeJSON`, `remove`, `getString` and `memoryCost` share the `HashMap<String, Ref<Value>>` that inline `setValue` callers fill: metadata, `-1` deleted keys and sizes as in [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/HashTable.h#L585-L605). After a collision they step on by `probeCount` as there from SDK 9.00 on, below it by the double hash of [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/HashTable.h). Throws: a null object, a null key on a non-empty table, invalid key order storage and a listed key with no value. Closes when: compared with a console module.

## remove `_ZN3WTF8JSONImpl10ObjectBase6removeERKNS_6StringE`

## remove `_ZN3WTF8JSONImpl6Object6createEv`

## remove `_ZNK3WTF8JSONImpl10ObjectBase10memoryCostEv`

## remove `_ZNK3WTF8JSONImpl10ObjectBase9getStringERKNS_6StringERS2_`
