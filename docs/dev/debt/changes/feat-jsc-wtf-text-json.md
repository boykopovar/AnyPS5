# libSceJsc

## add Functional

- [WTF::JSONImpl::Value::escapeString](../../../core/libs/prx/libSceJsc/src/WtfJsonEscape.cpp) (libSceJsc) - not compared with a console module; the console WTF version is unverified. The PS5 11.x tree has no `escapeString` and a 24-byte `StringBuilder`, so it follows [JSONValues.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/JSONValues.cpp#L528-L566) on the 40-byte `StringBuilder` libSceJsc and libSceNKWebKit already pin: `\b \f \n \r \t \\ \"` get short escapes; other units below 32, from 127 up and `<` `>` become `\u` and four uppercase hex digits. Each piece goes to libSceNKWebKit `StringBuilder::appendCharacters` through the API bridge; without it a non-empty string throws. A null builder, or null characters with a non-zero length, throws where WebKit faults. Closes when: compared with a console module.

## remove | `_ZN3WTF8JSONImpl5Value12escapeStringERNS_13StringBuilderENS_10StringViewE` | `ewZNP1Jwrx8` |
