# libSceJson2

## add Functional

- [sce::Json::Value copy assignment and Value setter](../../../core/libs/prx/libSceJson2/Export.cpp) - assigning an ancestor value to a descendant with a different type snapshots the ancestor through the existing copy operation before the receiver changes type, preserving the previous contents of the receiver in the new nested copy. Failure to allocate the snapshot leaves the receiver unchanged. Console allocator request sequences and aliasing behavior remain unverified. Local tests exercise both assignment and setter on arrays and objects and check the new parent links. PPSA38500 imports the assignment operator ([audit](https://github.com/boykopovar/AnyPS5/discussions/27523)).
