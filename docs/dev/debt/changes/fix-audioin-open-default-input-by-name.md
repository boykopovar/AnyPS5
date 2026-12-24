# libSceAudioIn

## add Functional

- [Host input reopen](../../../core/libs/prx/libSceAudioIn/Export.cpp) (libSceAudioIn) - the console's behaviour when the default input changes or a device stops has not been measured. Without an explicit device, a port opens the named host default. A stopped device or a changed default name prompts a reopen. A failed first open or reopen, or a new default open deferred by an outstanding SDL worker, leaves the port returning paced silence and retrying at most once per second. After a timeout, automatic retries wait until SDL reports a different named default. A new port may try the original device once the worker finishes.
