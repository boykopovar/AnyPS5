# libSceAgcDriver

## add Functional

- [Compute compile helper launch](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (libSceAgcDriver) - outside glibc 2.34 or later (macOS, older glibc, other C libraries) the helper inherits every descriptor of the process that lacks `FD_CLOEXEC`, because `posix_spawn_file_actions_addclosefrom_np` is not available there. A helper that cannot be stopped keeps its temporary directory until a later helper build removes it; a directory still in use when the process exits is left in the temporary directory. Closes when: the helper receives only its standard handles on every platform and its directory is removed once it exits
