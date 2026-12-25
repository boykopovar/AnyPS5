# libSceNKWebKit

## add Unknown function info

- [WTF CountingLock slow paths](../../../core/libs/prx/libSceNKWebKit/src/WtfParkingLot.cpp) (libSceNKWebKit) - not compared with a console module. `CountingLock::lockSlow` and `unlockSlow` follow [CountingLock.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/CountingLock.cpp), which reads the word into 8 bits in `unlockSlow` and would spin for ever on a contended word above 255; the port reads the whole word. Faults: none. Closes when: compared with a console module.
- [WTF threads and thread groups](../../../core/libs/prx/libSceNKWebKit/src/WtfThread.cpp) (libSceNKWebKit) - not compared with a console module. `WTF::Thread` and `ThreadGroup` follow [Threading.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Threading.cpp), [ThreadingPOSIX.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/posix/ThreadingPOSIX.cpp) and [ThreadGroup.cpp](../../../core/libs/prx/libSceNKWebKit/src/WtfThreadGroup.cpp) with the 112 bytes of 613.1.17: no client data, and the flag for leaving all threads in a byte of its own. 11.x has 120 bytes. A thread's default atom table stays empty, threads are not listed in `allThreads`, and there is no suspend or resume. `signal` reaches another thread only as a pending signal of libkernel. Faults: a null thread or stream, a group no `shared_ptr` owns. Closes when: compared with a console module.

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
