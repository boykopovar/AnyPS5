# libSceJson

## add Functional

- [Parser nesting depth](../../../core/libs/prx/libSceJson/Export.cpp) (libSceJson) - The console module's nesting limit is unmeasured, and whether it returns an error or faults on deeper nesting is unknown; the parser rejects a container nested deeper than 512 levels, the limit of the sibling libSceJson2. `Parser::parse` maps the rejection to `ErrorParse` (0x80848101); `parseValue`, `parseArray` and `parseObject` return `false` without returning or recording an error. Closes when: compared with the console.
