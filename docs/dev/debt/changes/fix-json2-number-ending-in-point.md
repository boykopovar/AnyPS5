# libSceJson2

## add Functional

- [Parser nesting depth](../../../core/libs/prx/libSceJson2/Export.cpp) (libSceJson2) - `Parser::parse` returns 0x80848101 for a text nested deeper than 512 levels, so that the recursion does not exhaust the host stack. [A PS5](https://gist.github.com/orezraey/10619b4b7e7ea689325a5a5aa961280e) (firmware 13.60) parses 600 nested arrays; its own limit was not measured. Closes when: the parser does not recurse.
