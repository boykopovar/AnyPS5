# libSceAudioOut

## add Functional

- [sceAudioOut2ContextGetQueueLevel, a full queue that is asked without a pause](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Context.cpp) (libSceAudioOut) - after 64 full answers in a row without a push, an advance or a played device buffer in between, each further call waits 1 ms before it reads the level. The event thread of Wwise in PPSA01289, PPSA01474 and PPSA10696 asks in a loop whose event flag wait has a timeout of 0, so without the wait it keeps a processor core busy until the queue has room. Whether the console's call waits, and for how long, is unmeasured.
