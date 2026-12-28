# libSceNKWebKit

## add Unknown function info

- [HTML element exports](../../../core/libs/prx/libSceNKWebKit/src/HtmlElementExports.cpp) (libSceNKWebKit) - unverified on a console, as are the [image, area, marquee and media element exports](../../../core/libs/prx/libSceNKWebKit/src/HtmlEmbeddedElementExports.cpp). `HTMLMediaElement::webkitHasClosedCaptions` goes by the `kind` of each `<track>`; WebKit also leaves out a track whose file could not be loaded, and no track is loaded here. They follow [WebKit 613.1.17](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html) and were compared with a build of that source.
- [Form owners](../../../core/libs/prx/libSceNKWebKit/src/HtmlFormOwner.cpp) (libSceNKWebKit) - unverified on a console. Which form a control belongs to is kept in tables here, not in the members of the elements, so guest code that reads `m_form` or the list of a form itself finds zeros, and `FormAssociatedElement::form` and `HTMLFormElement::unsafeAssociatedElements` still throw. A `keygen` counts as a control only once `WKPreferencesSetKeygenElementEnabled` or the debug feature has switched it on; from then on `HTMLFormElement::length` throws for a form with one. `HTMLLabelElement::form` throws where `control` meets any `keygen` and stays in the export table. Removing a control on another thread is not supported. The answers follow [FormAssociatedElement.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/FormAssociatedElement.cpp) and the files of the exports in WebKit 613.1.17 and were compared with a build of that source.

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

## remove `_ZNK7WebCore15HTMLFormElement6lengthEv`

## remove `_ZNK7WebCore17HTMLLegendElement4formEv`

## remove `_ZNK7WebCore16HTMLInputElement18shouldAutocompleteEv`

## remove `_ZNK7WebCore22HTMLFormControlElement12autofillDataEv`
