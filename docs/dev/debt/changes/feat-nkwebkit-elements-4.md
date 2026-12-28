# libSceNKWebKit

## add Unknown function info

- [Form element exports](../../../core/libs/prx/libSceNKWebKit/src/HtmlFormElementExports.cpp) (libSceNKWebKit) - unverified on a console. `HTMLFormElement::method` and `HTMLFormControlElement::formMethod` throw for `dialog`, and `HTMLLabelElement::control` throws when it meets a `keygen`: both depend on a setting of the page that the document does not keep. `HTMLOptionElement::text` and `HTMLOptGroupElement::groupLabelText` throw where `Document::displayStringModifiedByEncoding` does. These five stay in the export table. `action` and `formAction` throw where `Document::completeURL` does and use the URL parser on `main`, which differs from 613 for some hosts. They follow [WebKit 613.1.17](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html) and were compared with a build of that source.

## remove `_ZNK7WebCore22HTMLFormControlElement10formActionEv`

## remove `_ZNK7WebCore22HTMLFormControlElement11formEnctypeEv`

## remove `_ZNK7WebCore22HTMLFormControlElement12autocompleteEv`

## remove `_ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv`

## remove `_ZNK7WebCore15HTMLFormElement6actionEv`

## remove `_ZNK7WebCore15HTMLFormElement12autocompleteEv`

## remove `_ZNK7WebCore16HTMLInputElement3altEv`

## remove `_ZNK7WebCore16HTMLInputElement12defaultValueEv`

## remove `_ZNK7WebCore16HTMLInputElement8multipleEv`

## remove `_ZNK7WebCore16HTMLInputElement15suggestedColorsEv`

## remove `_ZNK7WebCore16HTMLInputElement6isTextEv`

## remove `_ZNK7WebCore16HTMLInputElement11isTextFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement12isEmailFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement12isFileUploadEv`

## remove `_ZNK7WebCore16HTMLInputElement13isNumberFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement15isPasswordFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement13isSearchFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement16isTelephoneFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement10isURLFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement11isDateFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement20isDateTimeLocalFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement12isMonthFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement11isTimeFieldEv`

## remove `_ZNK7WebCore16HTMLInputElement11isWeekFieldEv`

## remove `_ZNK7WebCore17HTMLOptionElement5valueEv`

## remove `_ZNK7WebCore17HTMLOptionElement5labelEv`

## remove `_ZNK7WebCore17HTMLOptionElement5indexEv`

## remove `_ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv`

## remove `_ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv`

## remove `_ZNK7WebCore19HTMLOptGroupElement18ownerSelectElementEv`

## remove `_ZNK7WebCore17HTMLSelectElement6lengthEv`

## remove `_ZN7WebCore17HTMLSelectElement4itemEj`

## remove `_ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE`

## remove `_ZNK7WebCore19HTMLTextAreaElement12defaultValueEv`
