# libSceAvPlayer

## add Functional

- [Audio of a skipped loop](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) (libSceAvPlayer) - when both streams are enabled and the title takes only video, the audio of a pass is dropped once the video starts the next one, and the first audio handed out after that is the audio at the presentation clock. A title that takes audio late within the first pass still gets it from the start. What a console hands out in either case is unmeasured, and so is a title that stops taking audio later: the video then waits at the end of the pass, as before.
