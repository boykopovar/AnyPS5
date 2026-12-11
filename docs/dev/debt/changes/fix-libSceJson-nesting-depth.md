# libSceJson

## add Functional

- [Parser nesting depth](../../../core/libs/prx/libSceJson/Export.cpp) (libSceJson) - `Parser::parse`, `parseValue`, `parseArray` and `parseObject` reject a container nested deeper than 512 levels with `ErrorParse` (0x80848101). The limit is taken from the sibling libSceJson2 because the console module's own limit is unmeasured, and whether the console returns an error or faults on deeper nesting is unknown. Closes when: compared with the console.
