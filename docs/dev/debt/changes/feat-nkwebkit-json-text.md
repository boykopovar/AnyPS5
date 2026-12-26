# libSceNKWebKit

## add Unknown function info

- [WTF::JSONImpl::Value::toJSONString](../../../core/libs/prx/libSceNKWebKit/src/WtfJson.cpp) (libSceNKWebKit) - not compared with a console module. It follows [JSONValues.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/JSONValues.cpp#L817-L826) and gives the text of a compiled 610.2.8 engine. From SDK 9.00 on, strings and keys are written by `appendQuotedJSONString`, as in [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/JSONValues.cpp#L626-L640). It reaches a value through its `writeJSON` virtual slot, the sixth as in 613.1.17 and 11.x, with a 24-byte `StringBuilder`. In 2020 it is the fifth and the sixth is `memoryCost`: a value class of a 3.20 program's own writes nothing. Throws: a null value, a value without a virtual table, an invalid array size or capacity, an absent nonempty buffer and a null element. Closes when: compared with a console module.

## remove `_ZNK3WTF8JSONImpl5Value12toJSONStringEv`

## remove `_ZNK3WTF8JSONImpl5Value9writeJSONERNS_13StringBuilderE`

## remove `_ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE`
