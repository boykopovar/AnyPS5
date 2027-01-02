# libSceJson2

## add Functional

- [Value::set(const Array&) and Value::set(const Object&)](../../../core/libs/prx/libSceJson2/Export.cpp) - console aliasing and allocation order are unverified. When the receiver changes type and its parent chain contains the source collection, these overloads follow `set(const Value&)` and copy the ancestor before changing the receiver.
