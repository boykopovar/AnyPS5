# shader

## add Functional

- [TYPE 2 and 3 buffer loads in retried tessellation programs](../../../core/shader/recompiler/Recompiler.cpp) - when the tessellation lowering refuses a program, it is built again with vector buffer loads that ignore the old value of their destination. In such a program a TYPE 2 or 3 V# on any vector buffer load throws `buffer descriptor uses an unsupported type for a load that does not keep its destination`, or raises the invalid-descriptor fault when the V# is read at run time. Closes when: the lowering tells the old destination value of a load from other uses.
