# libSceAgcDriver

## add Functional

- [Demoted and latched command streams](../../../core/libs/prx/libSceAgcDriver/Graphics/src/CommandThunks.cpp) (libSceAgcDriver) - the thunks copy plain arguments and the arrays of the commands the recorder uses; a `pNext` chain, `vkCmdExecuteCommands`, `vkCmdPushDescriptorSetKHR`, `vkCmdSetDepthBias2EXT` and `vkCmdSetCheckpointNV` demote the batch to a command buffer, counted by command and `sType` in the profile line. A replay failure latches: the batch is not submitted and every later `Submit` on that recorder throws the stored error, so one failed replay ends the device's graphics work. Replay runs on the submitting thread unless `APS5_ENCODE_THREAD` is set, so recording into a stream saves no time until submission moves off the guest thread.
