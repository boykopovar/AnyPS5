# libSceAgcDriver

## change [Frame capture]

- [Frame capture](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) throws on macOS. Section views, aliases of one direct memory block and file views replay as separate private memory, so a store through one alias is not seen through another. CPU stores during the frames are recorded only in private memory on Windows (at the alias written) and in registered ranges and private anonymous memory on Linux (at every alias of direct memory mapped more than once). Pages outside the write watch are compared with their last recorded bytes at each memory delta, so GPU writes there are recorded too and replay over the replay's own. Title image pages are recorded only when changed and holding a shader header or its arrays. Linux omits untrapped no-access pages (Windows records them unreadable) and records file mapping pages past the file's end as unreadable.
