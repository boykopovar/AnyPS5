# libSceSystemService

## change the time zone (parameter 4) and summer time (parameter 5)

- [sceSystemServiceParamGetInt](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - the time zone (parameter 4) and summer time (parameter 5) follow the current host local time. Titles compute local time as UTC plus parameter 4 and add 60 minutes when parameter 5 is 1 ([Apollo](https://github.com/bucanero/apollo-ps4/blob/252a9d5a187c463994263009851a179f4f910c49/source/exec_cmd.c#L70-L92), [GoldHEN frame logger](https://github.com/GoldHEN/GoldHEN_Plugins_Repository/blob/6c3a06f53d9caebadfb0aeed9bb94119012010a7/plugin_src/frame_logger/source/main.c#L60-L82)). Subtract that same fixed 60 minutes from the observed host offset while summer time is active, regardless of the host's actual seasonal change. For non-hour changes the sum is correct but parameter 4 is not necessarily the zone's standard offset. Console behavior for these zones remains unverified.
