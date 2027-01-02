# libSceVdecShevc

## change sceSdecCreateSwHevc, sceSdecDestroySwHevc, sceSdecExecuteSwHevc, sceSdecGetFrameSwHevc, sceSdecQueryMemorySwHevc and sceSdecResetSwHevc](

- [sceSdecCreateSwHevc, sceSdecDestroySwHevc, sceSdecExecuteSwHevc, sceSdecGetFrameSwHevc and sceSdecResetSwHevc](../../../core/libs/prx/libSceVdecShevc/Export.cpp) (libSceVdecShevc) - names and NIDs are present in the [PS5 3.20 export inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceVdecShevc.c), but no credible prototypes were found. Their declarations take only the first handle or parameter pointer used by the checks below (not a full ABI claim); callers must not rely on unverified parameters.

## add Functional

- [sceSdecQueryMemorySwHevc](../../../core/libs/prx/libSceVdecShevc/Export.cpp) (libSceVdecShevc) follows [readings of firmware 13.42's libSceVdecShevc.sprx](https://github.com/boykopovar/AnyPS5/issues/21865#issuecomment-6955701260), run natively, not measured on a console: the argument, depth, instance-count, magic, extra-pixel and level checks (3, setting `*tooBig` to 1 when non-null on a frame-size overflow), `*dpbFrames` and all three block sizes for `instanceMode` 0..5 and negative dimensions follow the module's closed forms. The `.native.sprx` variant has different code and is not modelled. Host choices: non-null unreadable `config` or `record`, unwritable non-null `dpbFrames` or `memory`, and an unwritable non-null `tooBig` on a frame-size overflow call `GuestFault_nid_no_patch`; explicit null arguments and `mode` 0 still return 3. A refused query leaves the memory output unwritten, and `instanceMode > 5` throws since those modes were not read end-to-end.
