# libSceNKWebKit

## add Unknown function info

- [WTF::JSONImpl::Value::toJSONString](../../../core/libs/prx/libSceNKWebKit/src/WtfJson.cpp) (libSceNKWebKit) - not compared with a console module. It follows [JSONValues.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/JSONValues.cpp#L817-L826) and gives the text of a compiled 610.2.8 engine. From SDK 9.00 on, strings and keys are written by `appendQuotedJSONString`, as in [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/JSONValues.cpp#L626-L640). Throws: a null value or element, a value without a virtual table and invalid array storage. Closes when: compared with a console module.

- [WTF::JSONImpl virtual tables](../../../core/libs/prx/libSceNKWebKit/src/WtfJsonTypes.hpp) (libSceNKWebKit) - not compared with a console module. The library's values carry the table of the program's version, and every value is called through that form. Below SDK 6.00 it is the one of [2020](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/JSONValues.h#L107-L116): six functions, `asObject` and `asArray` fill a `RefPtr` of the caller, `writeJSON` gets a 40-byte `StringBuilder`. From 6.00 on, and without a version, it is the one of [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/JSONValues.h) and 11.x: seven functions, both return a `RefPtr`, 24 bytes. The tables have no type information, so `dynamic_cast` and `typeid` on a value are unsupported. Closes when: compared with a console module.

## remove `_ZNK3WTF8JSONImpl5Value12toJSONStringEv`

## remove `_ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE`

## remove `_ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE`
