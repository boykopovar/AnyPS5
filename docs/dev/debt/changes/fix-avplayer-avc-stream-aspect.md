# libSceAvPlayer

## change [AvPlayer frame aspect ratio]

- [AvPlayer frame aspect ratio](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) - PS5 H.264 stream info uses the single SPS in an AVC configuration record. An explicit aspect ratio ID 0 means 1.0, absent and reserved ratios mean 0.0, and valid ratios are truncated to six decimal places. Frames report the decoder's picture ratio, falling back to the published stream ratio. This follows the [firmware 13.42 reading](https://github.com/boykopovar/AnyPS5/pull/9937#issuecomment-6396994223); no console run confirmed it. Terrifier: The ARTcade Game (PPSA26362) uses the frame field for its video quad. PS4 processes, multiple SPSs, Annex B extradata, unreadable syntax, HEVC and VP9 keep the FFmpeg stream ratio. The pre-6.00 SDK table is unverified. The decoder starts without a container ratio for supported AVC records, so a picture without its own ratio falls back to the stream field.
