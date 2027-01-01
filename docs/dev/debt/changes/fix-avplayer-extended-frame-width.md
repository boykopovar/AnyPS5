# libSceAvPlayer

## add Unknown function info

- [AvPlayer extended width](../../../core/libs/prx/libSceAvPlayer/src/Player.cpp) (libSceAvPlayer) - `sceAvPlayerGetVideoDataEx` and `sceAvPlayerGetStreamInfoEx` report the row pitch as `width`, so that the crop offsets trim both fields to the picture. This is derived from titles and not measured on a console: [GRIS (PPSA09804)](https://github.com/mattias800/prosper/pull/1814) subtracts the crop offsets from `pitch`, [ArcRunner (PPSA21406)](https://github.com/mattias800/prosper/pull/2032) subtracts them from `width`. The columns between the picture and the pitch repeat its last column; what the console leaves there is unknown. Closes when: `width`, `pitch` and the crop offsets of a 1920x1080 film are read on a PS5.
