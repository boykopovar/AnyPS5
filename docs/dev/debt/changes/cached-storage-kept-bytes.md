# libSceAgcDriver

## add Functional

- [Kept bytes of evicted storage images](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - when a storage image leaves the cache, `Recorder::CountRetainedBytes` charges it only to batches whose `kept` list holds the image itself. A submitted batch that reaches it only through a `ShaderResources` object or a sampled view took that reference while the image was cached, so it was never charged and stays uncharged. The in-flight total is then lower than the memory those batches hold, and `BoundKeptBytes` waits for them later than its budget intends. The batch that uploaded the image holds it directly and is charged. Labels: code, no-test.
