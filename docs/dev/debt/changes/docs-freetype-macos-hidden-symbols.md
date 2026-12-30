# libSceFreeType

## change [libSceFreeType](../../../core/libs/prx/libSceFreeType/src/GuestObjects.cpp)

- [libSceFreeType](../../../core/libs/prx/libSceFreeType/src/GuestObjects.cpp) (libSceFreeType) - private fields (`driver`, `memory`, `stream`, `sizes_list`, `extensions`) and `subglyphs` stay null. Face, size and glyph-slot records are copies. Before `FT_Render_Glyph` and slot synthesis and bitmap-slot ownership calls, guest slot metrics, advances, bitmap origin, side-bearing deltas, outline points and flags are written back; other slot fields are not. Variation, multiple-master and line-metric calls republish the host slot over guest edits. Replacing outline arrays or exceeding the host `FT_Pos` range throws. `FT_New_Face` reads the whole file into memory and throws for files of 2 GiB or more on Windows. Windows and Linux hide the bundled archive's symbols with `--exclude-libs`, and macOS with `-load_hidden`, so a guest import of a native FreeType name does not resolve to them.
