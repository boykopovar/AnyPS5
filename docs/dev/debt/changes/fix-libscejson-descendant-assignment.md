# libSceJson

## add Functional

- [Assigning a descendant to its owner](../../../core/libs/prx/libSceJson/Export.cpp) (libSceJson) - The console's result is unmeasured when the source of `Value::operator=` or a `Value::set` overload is a member, element, nested string or object key of the destination. Here the source is copied before the destination releases its payload, as libSceJson2 does, so the destination receives the source's contents. Assigning a value its own payload keeps the in-place path. Closes when: compared with the console.
