# libSceNKWebKit

## remove [WKSessionStateCreateFromData and WKSessionStateCopyData]

## remove `WKPageCopySessionState` | `8f-nCwwanrs`

## remove `WKPageRestoreFromSessionStateWithoutNavigation` | `60j3hXkW9+4`

## add Functional

- [Saved session states](../../../core/libs/prx/libSceNKWebKit/src/SessionHistoryEncoding.cpp) (libSceNKWebKit) - the bytes follow [LegacySessionStateCodingNone.cpp L39](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/UIProcess/LegacySessionStateCodingNone.cpp#L39), but no console module was checked. The message number in bytes 2 and 3 is counted from the message lists of Sony's sources: 2013 below 6.00, 2206 from 6.00 on. From 9.00 on the list depends on build switches, and 1922 is the number of a PC build. From 6.00 on only the number of the program's own version is read, while WebKit takes the number of every message that it knows. A flag byte other than 0 and 1 has no defined value in WebKit before 9.00 and counts as true here. Closes when: a state that a console saved is read and written.
- [Session state of a page](../../../core/libs/prx/libSceNKWebKit/src/PageSessionState.cpp) (libSceNKWebKit) - `WKPageCopySessionState` writes WebKit's start value for what pages do not have yet: render tree size, scroll position, state objects, form data and form control states, child frames and cached pages. `WKPageRestoreFromSessionStateWithoutNavigation` keeps these values of a saved entry and the next copy has them again, but no page uses them, because no entry of the list can be loaded again. `WKPageRestoreFromSessionState`, which would load the current entry or the provisional address, therefore still stops by name. On another thread than the main one these functions end the program as upstream, but below 6.00 a copy there reads the list without a lock, as upstream, while the main run loop may change it. Closes when: a page can load an entry of its list and has these values.
