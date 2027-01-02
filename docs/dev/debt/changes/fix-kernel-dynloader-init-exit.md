# libkernel

## add Functional

- [Deferred module initialization exit handling](../../../core/libs/prx/libkernel/Module/src/DynamicLoader.cpp) (libkernel) - untested on Windows and macOS; Windows protection restoration on initializer exit is best-effort, and no Windows `CreateEventW` failure check exists in `TimedWait::ConditionWaitSignal`, part of [#31814](https://github.com/boykopovar/AnyPS5/issues/31814). A guest thread exiting via `scePthreadExit` during a deferred init wait or initializer releases ownership and wakes waiters instead of hanging subsequent loads.
