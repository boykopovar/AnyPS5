# libSceAvPlayer

## add Functional

- [Audio of a skipped loop](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) (libSceAvPlayer) - what a console hands out when a title enables both streams, takes only video for some passes and then asks for audio is unmeasured, and so is a title that stops taking audio later: the video then waits at the end of the pass. Here, until the first audio is taken after the start or a seek, the audio of a pass is dropped once the video starts the next one, and the first audio after that is the audio at the presentation clock. A title that takes audio late within the first pass still gets it from the start.
