# libSceNKWebKit

## add Unknown function info

- [WTF run loops](../../../core/libs/prx/libSceNKWebKit/src/WtfRunLoop.cpp) (libSceNKWebKit) - not compared with a console module. `RunLoop` (144 bytes) and its timers follow RunLoopGeneric.cpp of Sony's [WebKit-800.zip](https://www.playstation.com/en-us/oss/ps5/webkit/). There a due timer that is started again in the same round fires at once; in the public tag Safari-613.1.17 and in Sony's source below 6.00 it waits for its new time. Below 6.00 a repeating timer also gets its next time after its callback, so callbacks can come in another order here. From SDK 9.00 on `dispatchAfter` returns its timer (40 bytes) through a hidden result pointer, before that nothing. The main run loop outlives its thread, and so do its waiting functions; WebKit destroys these with the thread. Faults: a null object or empty function, the main run loop before the main thread is initialised, and the first `RunLoop::current` on a garbage-collection thread. Closes when: compared with a console module.
- [WTF FunctionDispatcher](../../../core/libs/prx/libSceNKWebKit/src/InterfaceBases.cpp) (libSceNKWebKit) - not compared with a console module. The class is reference counted and has 16 bytes, as in [FunctionDispatcher.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/FunctionDispatcher.h) of 613.1.17: the constructor writes the vtable pointer and a count of 1 at offset 8. From [SDK version](../../../core/libs/prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp) 9.00 on it has 8 bytes and no count, as in 11.x, and its deleting destructor uses `operator delete`. Faults: a null object. Closes when: compared with a console module.
- [WTF MemoryPressureHandler](../../../core/libs/prx/libSceNKWebKit/src/WtfMemoryPressure.cpp) (libSceNKWebKit) - not compared with a console module. The object has the 104, 136 or 128 bytes of 2020, 613.1.17 and 11.x, by [SDK version](../../../core/libs/prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp), and each form its own kill limits and callbacks. The code follows [MemoryPressureHandler.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/MemoryPressureHandler.cpp) and its Unix part; after the hold-off time the handler installs itself again. It measures the resident memory of the whole host process, so the thresholds are reached earlier than on a console. Faults: a null object, use before the main thread is initialised, and a process above the kill threshold without a kill callback, where upstream asserts. Closes when: compared with a console module.

## remove `_ZN3WTF7RunLoop7currentEv`

## remove `_ZN3WTF7RunLoop4mainEv`

## remove `_ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE`

## remove `_ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE`

## remove `_ZN3WTF7RunLoop38suspendFunctionDispatchForCurrentCycleEv`

## remove `_ZN3WTF7RunLoop3runEv`

## remove `_ZN3WTF7RunLoop5cycleEj`

## remove `_ZN3WTF7RunLoop4stopEv`

## remove `_ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE`

## remove `_ZN3WTF7RunLoop9TimerBaseC2ERS0_`

## remove `_ZN3WTF7RunLoop9TimerBaseD1Ev`

## remove `_ZN3WTF7RunLoop9TimerBaseD2Ev`

## remove `_ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb`

## remove `_ZN3WTF7RunLoop9TimerBase4stopEv`

## remove `_ZNK3WTF7RunLoop9TimerBase8isActiveEv`

## remove `_ZNK3WTF7RunLoop9TimerBase16secondsUntilFireEv`

## remove `_ZN3WTF18FunctionDispatcherC2Ev`

## remove `_ZN3WTF18FunctionDispatcherD0Ev`

## change [WTF main thread and run loop identification]

- [WTF main thread and run loop identification](../../../core/libs/prx/libSceNKWebKit/src/WtfMainThread.cpp) (libSceNKWebKit) - not compared with a console module. `initializeMainThread`, `isMainThread`, `isMainRunLoop` and `isMainThreadOrGCThread` follow the pinned [MainThread.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MainThread.cpp) without `USE(WEB_THREAD)`: the first thread that initialises is the main one for good. 613.1.17 instead asks `pthread_main_np` for the first thread of the process when the platform has it. Creating a WebKit API object initialises too, as in the 2020 source, so a program that creates its first object on another thread than the one that runs the loop makes that thread the main one. Faults: `initializeMainThread` on a garbage-collection thread, which leaves nothing initialised. Closes when: compared with a console module.

## remove `_ZN3WTF21MemoryPressureHandler9singletonEv`

## remove `_ZN3WTF21MemoryPressureHandler12setPageCountEj`

## remove `_ZN3WTF21MemoryPressureHandler7installEv`

## remove `_ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb`

## remove `_ZN3WTF21MemoryPressureHandler26triggerMemoryPressureEventEb`

## remove `_ZN3WTF21MemoryPressureHandler24currentMemoryUsagePolicyEv`

## remove `_ZN3WTF21MemoryPressureHandler13releaseMemoryENS_8CriticalENS_11SynchronousE`

## remove `_ZN3WTF21MemoryPressureHandler28beginSimulatedMemoryPressureEv`

## remove `_ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv`
