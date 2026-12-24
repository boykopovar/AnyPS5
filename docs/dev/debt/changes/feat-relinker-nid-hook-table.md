# relinker

## add Functional

- [Hook table](../../../core/relinker/relinker/src/output/CallRegistryWriter.cpp) (relinker): `--registry` writes `<stem>.hooks.json` with one row per NID and library, but nothing reads it. No loader installs a wrapper per NID, so no title calls through the table, and the row does not record how many arguments an import takes. The design's loader step (filling the GOT with wrappers) is not built.
