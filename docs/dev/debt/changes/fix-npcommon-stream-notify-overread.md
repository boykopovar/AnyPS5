# libSceNpCommon

## change [The sce::np::StreamReader and StreamWriter count checks]

- [The sce::np::StreamReader and StreamWriter count checks](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - not measured on a console: `ReadData`, `SkipAll`, `SkipData`, `WriteData`, `WriteFilledData`, `StreamReader::Read` and `StreamWriter::Write` (when `ctx != nullptr`), and `ReadAll`'s trailing 1-byte EOF probe return `NP_ERROR_STREAM_BUFFER_TOO_SMALL` when a stream callback reports more bytes than it was asked for, before the context is notified or the count is added; `ReadAll`'s main loop still halts through `sceNpPanic`, checked before `StreamNotify`. The console's result for those cases is unknown.
