# libkernel

## change [title sandbox app0 alias]

- [title sandbox app0 alias](../../../core/libs/prx/libkernel/AppMetadata/src/AppMetadata.cpp) (libkernel) - aliases `/mnt/sandbox/<titleId>_000/app0` to the application directory `/app0` when metadata is loaded, and creates `mnt/sandbox/<titleId>_000` and `data/homebrew` in the run directory when the application metadata is present, so a title can list `/mnt/sandbox` and make its own folder in `/data/homebrew`. The instance number is always `000`, `app0` is not listed inside `<titleId>_000`, and console jail sandbox mounts for other virtual directories under `/mnt/sandbox` remain unmeasured.
