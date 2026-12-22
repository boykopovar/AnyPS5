# libSceIcu

## add Functional

- [UVector element queries](../../../core/libs/prx/libSceIcu/UVectorObject.cpp) - `isEmpty`, `operator[]`, `lastElement`, `lastElementi`, `contains` and `operator!=` follow ICU 68.2 on its object layout and call the guest comparer. As in ICU, two vectors without a comparer are equal when their sizes are. Unreadable guest memory throws, where ICU faults. Members that add, remove or sort elements still throw.
