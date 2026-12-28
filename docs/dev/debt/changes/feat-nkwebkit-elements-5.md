# libSceNKWebKit

## add Unknown function info

- [HTML element exports](../../../core/libs/prx/libSceNKWebKit/src/HtmlElementExports.cpp) (libSceNKWebKit) - unverified on a console, as are the [image, area, marquee and media element exports](../../../core/libs/prx/libSceNKWebKit/src/HtmlEmbeddedElementExports.cpp). `HTMLMediaElement::webkitHasClosedCaptions` goes by the `kind` of each `<track>`; WebKit also leaves out a track whose file could not be loaded, and no track is loaded here. They follow [WebKit 613.1.17](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html) and were compared with a build of that source.

## remove `_ZNK7WebCore11HTMLElement5titleEv`

## remove `_ZNK7WebCore11HTMLElement3dirEv`

## remove `_ZNK7WebCore11HTMLElement9translateEv`

## remove `_ZNK7WebCore11HTMLElement10spellcheckEv`

## remove `_ZNK7WebCore11HTMLElement15contentEditableEv`

## remove `_ZNK7WebCore11HTMLElement18canonicalInputModeEv`

## remove `_ZNK7WebCore11HTMLElement21canonicalEnterKeyHintEv`

## remove `_ZNK7WebCore16HTMLImageElement3altEv`

## remove `_ZNK7WebCore16HTMLImageElement11crossOriginEv`

## remove `_ZNK7WebCore15HTMLAreaElement12imageElementEv`

## remove `_ZNK7WebCore18HTMLMarqueeElement12scrollAmountEv`

## remove `_ZNK7WebCore18HTMLMarqueeElement11scrollDelayEv`

## remove `_ZNK7WebCore18HTMLMarqueeElement4loopEv`

## remove `_ZNK7WebCore16HTMLMediaElement11crossOriginEv`

## remove `_ZNK7WebCore16HTMLMediaElement7preloadEv`

## remove `_ZNK7WebCore16HTMLMediaElement5mutedEv`

## remove `_ZNK7WebCore16HTMLMediaElement23webkitHasClosedCaptionsEv`
