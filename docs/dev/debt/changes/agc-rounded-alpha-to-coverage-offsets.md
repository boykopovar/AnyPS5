# libSceAgcDriver

## add Functional

- [Rounded alpha-to-coverage with other offsets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - not measured on hardware: a `DB_ALPHA_TO_MASK` with `OFFSET_ROUND` and quad offsets other than those of `0x18701` (`0x16c01` in Gran Turismo 7, PPSA01317) uses the measured `0x18701` tables, each quad pixel taking the row of the `0x18701` pixel with the same offset. In both tables the covered sample count depends only on the alpha level plus twice the offset, so that count is derived; with one sample it is the whole result. With eight samples, which samples are covered is borrowed from the other pixel position. Only the one- and eight-sample states accepted for `0x18701` are accepted; other sample counts still throw. Closes when: a rounded word with other offsets is measured on AMD hardware.
