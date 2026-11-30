# libSceAgcDriver

## add Functional

- [Pipeline journal across format changes](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineJournal.cpp) (libSceAgcDriver) - a journal module is a whole `ShaderDiskCache::EncodeResult` payload, which is not decoded under another `FormatVersion`, so the first boot after a `FormatVersion` bump replays no pipelines; that boot records its modules again in the new format. After a front-end change, pipelines whose stages the change altered stay in the journal until the replay limits (`APS5_PIPELINE_JOURNAL_ENTRIES`, `APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES`) or the size cap cut them, after every pipeline a title used since; each is rebuilt on every boot until then (a driver pipeline cache hit). The cost over many front-end changes is not measured.
