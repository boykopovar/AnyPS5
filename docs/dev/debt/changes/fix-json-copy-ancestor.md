# libSceJson

## add Functional

- [Assigning an ancestor to a child](../../../core/libs/prx/libSceJson/Export.cpp) (libSceJson) - When the source array or object contains the destination, `Value::set` and `Value::operator=` copy the original collection before changing that child. This follows the value assignment rule in libSceJson2. The console result is unmeasured. Closes when: compared with the console.
