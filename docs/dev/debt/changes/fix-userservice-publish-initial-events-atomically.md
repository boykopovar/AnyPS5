# libSceUserService

## add Functional

- [sceUserServiceGetEvent](../../../core/libs/prx/libSceUserService/Export.cpp) - initial login events are now queued under the user mutex before initialization is published, and retrieval checks initialization under the same mutex. This prevents a caller from observing a previous or incomplete event queue while initialization is in progress. Sequential login and empty-queue results follow the recorded 11.60 and 13.60 measurements; concurrent initialization and retrieval ordering on the reference PS5 remains unmeasured. The PPSA38500 import audit includes this export ([discussion #27523](https://github.com/boykopovar/AnyPS5/discussions/27523)).
