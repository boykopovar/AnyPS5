# libSceNKWebKit

## add Unknown function info

- [WTF CountingLock slow paths](../../../core/libs/prx/libSceNKWebKit/src/WtfParkingLot.cpp) (libSceNKWebKit) - not compared with a console module. `CountingLock::lockSlow` and `unlockSlow` follow [CountingLock.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/CountingLock.cpp), which reads the word into 8 bits in `unlockSlow` and would spin for ever on a contended word above 255; the port reads the whole word. Faults: none. Closes when: compared with a console module.
- [WTF threads and thread groups](../../../core/libs/prx/libSceNKWebKit/src/WtfThread.cpp) (libSceNKWebKit) - not compared with a console module. `WTF::Thread` and `ThreadGroup` follow [Threading.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Threading.cpp), [ThreadingPOSIX.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/posix/ThreadingPOSIX.cpp) and [ThreadGroup.cpp](../../../core/libs/prx/libSceNKWebKit/src/WtfThreadGroup.cpp) with the 104, 112 or 120 bytes of 2020, 613.1.17 and 11.x, by SDK version; client data is released when the thread ends. A thread's default atom table stays empty, threads are not listed in `allThreads`, and there is no suspend or resume. `signal` reaches another thread only as a pending signal of libkernel. Faults: a null thread or stream, a group no `shared_ptr` owns. Closes when: compared with a console module.
- [WTF automatic threads](../../../core/libs/prx/libSceNKWebKit/src/WtfAutomaticThread.cpp) (libSceNKWebKit) - not compared with a console module. `AutomaticThread` and `AutomaticThreadCondition` follow the 11.x [AutomaticThread.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/AutomaticThread.cpp) with its layout. Faults: a null object, starting a thread that was stopped for good, and a poll or work result outside the enumeration. Closes when: compared with a console module.
- [WTF ParallelHelperPool](../../../core/libs/prx/libSceNKWebKit/src/WtfParallelHelperPool.cpp) (libSceNKWebKit) - not compared with a console module. `ParallelHelperPool` and `ParallelHelperClient` follow the 11.x [ParallelHelperPool.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ParallelHelperPool.cpp) with its layout. Faults: a null object, destroying a pool that still has clients, and a client whose task or count of active helpers was changed while a helper ran it. Closes when: compared with a console module.
- [WTF WorkerPool](../../../core/libs/prx/libSceNKWebKit/src/WtfWorkerPool.cpp) (libSceNKWebKit) - not compared with a console module. `WorkerPool` follows the 11.x [WorkerPool.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/WorkerPool.cpp) with its layout. As upstream, an empty task ends the worker that takes it for good, and a later notification or the destructor then faults. Faults: a null object and that case. Closes when: compared with a console module.
- [bmalloc isolated heap pages and per-process data](../../../core/libs/prx/libSceNKWebKit/src/BmallocIsoPages.cpp) (libSceNKWebKit) - not compared with a console module. `getPerProcessData` ([BmallocPerProcess.cpp](../../../core/libs/prx/libSceNKWebKit/src/BmallocPerProcess.cpp)) follows [PerProcess.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/bmalloc/bmalloc/PerProcess.cpp) with the 64-byte `PerProcessData` of 613.1.17 (56 below SDK 6.00 and from 9.00 on), and `IsoPageBase::allocatePageMemory`, `IsoSharedPage::tryCreate` and the scavenging of `IsoHeapImplBase` follow [IsoHeapImpl.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/bmalloc/bmalloc/IsoHeapImpl.cpp), which reads the same there. Faults: a null object, overlapping pages, and one name with two sizes or alignments, where upstream asserts. Closes when: compared with a console module.

## remove `_ZN3WTF6ThreadD1Ev`

## remove `_ZN3WTF6ThreadD2Ev`

## remove `_ZN3WTF6Thread20initializeCurrentTLSEv`

## remove `_ZN3WTF6Thread20numberOfThreadGroupsEv`

## remove `_ZN3WTF6Thread14changePriorityEi`

## remove `_ZN3WTF6Thread17waitForCompletionEv`

## remove `_ZN3WTF6Thread6detachEv`

## remove `_ZN3WTF6Thread6signalEi`

## remove `_ZNK3WTF6Thread4dumpERNS_11PrintStreamE`

## remove `_ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE`

## remove `_ZN3WTF11ThreadGroupD2Ev`

## remove `_ZN3WTF11ThreadGroup3addERKNS_14AbstractLockerERNS_6ThreadE`

## remove `_ZN3WTF11ThreadGroup3addERNS_6ThreadE`

## remove `_ZN3WTF12CountingLock8lockSlowEv`

## remove `_ZN3WTF12CountingLock10unlockSlowEv`

## remove `_ZN3WTF24AutomaticThreadConditionC1Ev`

## remove `_ZN3WTF24AutomaticThreadConditionC2Ev`

## remove `_ZN3WTF24AutomaticThreadConditionD1Ev`

## remove `_ZN3WTF24AutomaticThreadConditionD2Ev`

## remove `_ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE`

## remove `_ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE`

## remove `_ZN3WTF24AutomaticThreadCondition4waitERNS_4LockE`

## remove `_ZN3WTF24AutomaticThreadCondition7waitForERNS_4LockENS_7SecondsE`

## remove `_ZN3WTF15AutomaticThreadD0Ev`

## remove `_ZN3WTF15AutomaticThreadD1Ev`

## remove `_ZN3WTF15AutomaticThreadD2Ev`

## remove `_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE`

## remove `_ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE`

## remove `_ZN3WTF15AutomaticThread6notifyERKNS_14AbstractLockerE`

## remove `_ZN3WTF15AutomaticThread4joinEv`

## remove `_ZN3WTF15AutomaticThread5startERKNS_14AbstractLockerE`

## remove `_ZNK3WTF15AutomaticThread19hasUnderlyingThreadERKNS_14AbstractLockerE`

## remove `_ZNK3WTF15AutomaticThread4nameEv`

## remove `_ZN3WTF18ParallelHelperPoolC1EONS_7CStringE`

## remove `_ZN3WTF18ParallelHelperPoolC2EONS_7CStringE`

## remove `_ZN3WTF18ParallelHelperPoolD1Ev`

## remove `_ZN3WTF18ParallelHelperPoolD2Ev`

## remove `_ZN3WTF18ParallelHelperPool13ensureThreadsEj`

## remove `_ZN3WTF18ParallelHelperPool13doSomeHelpingEv`

## remove `_ZN3WTF20ParallelHelperClientD1Ev`

## remove `_ZN3WTF20ParallelHelperClientD2Ev`

## remove `_ZN3WTF20ParallelHelperClient6finishEv`

## remove `_ZN3WTF20ParallelHelperClient13doSomeHelpingEv`

## remove `_ZN3WTF10WorkerPoolC1ENS_12ASCIILiteralEjNS_7SecondsE`

## remove `_ZN3WTF10WorkerPoolC2ENS_12ASCIILiteralEjNS_7SecondsE`

## remove `_ZN3WTF10WorkerPoolD1Ev`

## remove `_ZN3WTF10WorkerPoolD2Ev`

## remove `_ZN3WTF10WorkerPool8postTaskEONS_8FunctionIFvvEEE`

## remove `_ZN3WTF22CrossThreadTaskHandler21setCompletionCallbackEONS_8FunctionIFvvEEE`

## remove `_ZN7bmalloc15IsoHeapImplBase11scavengeNowEv`

## remove `_ZN7bmalloc15IsoHeapImplBase16finishScavengingERNS_6VectorINS_16DeferredDecommitEEE`

## remove `_ZN7bmalloc11IsoPageBase18allocatePageMemoryEv`

## remove `_ZN7bmalloc13IsoSharedPage9tryCreateEv`

## remove `_ZN7bmalloc17getPerProcessDataEjPKcmm`
