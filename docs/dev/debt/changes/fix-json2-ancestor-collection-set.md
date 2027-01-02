# libSceJson2

## add Functional

- [Value::set(const Array&) and Value::set(const Object&)](../../../core/libs/prx/libSceJson2/Export.cpp) - console aliasing and allocation order are unverified. When the receiver changes type and lies inside the source collection, whether or not a `Value` owns that collection, these overloads copy the source before changing the receiver.
