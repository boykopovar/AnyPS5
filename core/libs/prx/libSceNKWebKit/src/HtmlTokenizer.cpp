/*
 * Copyright (C) 2008-2016 Apple Inc. All Rights Reserved.
 * Copyright (C) 2009 Torch Mobile, Inc. http://www.torchmobile.com/
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLTokenizer.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/HtmlTokenizer.hpp"

#include "prx/libSceNKWebKit/src/HtmlEntities.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <stdexcept>
#include <utility>

namespace NKWebKit::Html {

namespace {

constexpr char16_t EndOfFileMarker = 0;

bool IsTokenizerWhitespace(char16_t character) {
    return character == u' ' || character == u'\n' || character == u'\t' || character == u'\f';
}

bool IsLetter(char16_t character) {
    return (character | 0x20) >= u'a' && (character | 0x20) <= u'z';
}

char16_t ToLower(char16_t character) {
    return character >= u'A' && character <= u'Z' ? character | 0x20 : character;
}

}

bool Tokenizer::isInEndTagBufferingState() const {
    switch (state) {
    case State::RcdataEndTagOpen:
    case State::RcdataEndTagName:
    case State::RawtextEndTagOpen:
    case State::RawtextEndTagName:
    case State::ScriptDataEndTagOpen:
    case State::ScriptDataEndTagName:
    case State::ScriptDataEscapedEndTagOpen:
    case State::ScriptDataEscapedEndTagName:
        return true;
    default:
        return false;
    }
}

bool Tokenizer::skipsNullCharacters(State inState) const {
    return !forceNullCharacterReplacement && (inState == State::Data || inState == State::Rcdata || inState == State::Rawtext);
}

void Tokenizer::appendText(char16_t value) {
    token.type = TokenType::Character;
    token.data += value;
}

void Tokenizer::appendText(std::string_view characters) {
    token.type = TokenType::Character;
    token.data.append(characters.begin(), characters.end());
}

void Tokenizer::appendToPossibleEndTag() {
    temporaryBuffer += character;
    bufferedEndTagName += ToLower(character);
}

void Tokenizer::beginTag(TokenType type) {
    token.type = type;
    token.isSelfClosing = false;
    token.attributes.clear();
    token.data = ToLower(character);
}

void Tokenizer::beginDoctype() {
    token.type = TokenType::Doctype;
    token.doctype = {};
}

void Tokenizer::beginAttribute() {
    token.attributes.emplace_back().name = ToLower(character);
}

void Tokenizer::saveEndTagNameIfNeeded() {
    if (token.type == TokenType::StartTag) appropriateEndTagName = token.data;
}

void Tokenizer::flushBufferedEndTag() {
    token.type = TokenType::EndTag;
    token.isSelfClosing = false;
    token.attributes.clear();
    token.data = std::exchange(bufferedEndTagName, {});
    appropriateEndTagName.clear();
    temporaryBuffer.clear();
}

Tokenizer::Step Tokenizer::switchTo(InputStream& source, State newState) {
    state = newState;
    if (!preprocessor.Peek(source, skipsNullCharacters(newState))) return Step::NeedInput;
    character = preprocessor.Current();
    return Step::Continue;
}

Tokenizer::Step Tokenizer::advanceTo(InputStream& source, State newState) {
    source.Advance();
    return switchTo(source, newState);
}

Tokenizer::Step Tokenizer::reconsumeIn(State newState) {
    state = newState;
    return Step::Continue;
}

Tokenizer::Step Tokenizer::emitAndResumeInDataState(InputStream& source) {
    source.Advance();
    return emitAndReconsumeInDataState();
}

Tokenizer::Step Tokenizer::emitAndReconsumeInDataState() {
    saveEndTagNameIfNeeded();
    state = State::Data;
    return Step::Emit;
}

Tokenizer::Step Tokenizer::emitEndOfFile(InputStream& source) {
    state = State::Data;
    if (hasBufferedCharacters()) return Step::Emit;
    source.Advance();
    token.Clear();
    token.type = TokenType::EndOfFile;
    return Step::Emit;
}

Tokenizer::Step Tokenizer::emitDoctypeWithQuirks(InputStream& source, bool isAtEndOfFile) {
    token.doctype.forceQuirks = true;
    return isAtEndOfFile ? emitAndReconsumeInDataState() : emitAndResumeInDataState(source);
}

Tokenizer::Step Tokenizer::commitToEndTag(InputStream& source, State newState) {
    temporaryBuffer += character;
    source.Advance();
    state = newState;
    if (hasBufferedCharacters()) return Step::Emit;
    flushBufferedEndTag();
    return newState == State::Data ? Step::Emit : switchTo(source, newState);
}

RawToken* Tokenizer::NextToken(InputStream& source) {
    if (!bufferedEndTagName.empty() && !isInEndTagBufferingState()) {
        flushBufferedEndTag();
        if (state == State::Data) return &token;
    }
    Step step = switchTo(source, state);
    while (step == Step::Continue) step = processCharacter(source);
    return step == Step::Emit || hasBufferedCharacters() ? &token : nullptr;
}

Tokenizer::Step Tokenizer::processCharacter(InputStream& source) {
    switch (state) {
    case State::Data:
        if (character == u'&') return advanceTo(source, State::CharacterReferenceInData);
        if (character == u'<') return hasBufferedCharacters() ? Step::Emit : advanceTo(source, State::TagOpen);
        if (character == EndOfFileMarker) return emitEndOfFile(source);
        appendText(character);
        return advanceTo(source, State::Data);

    case State::CharacterReferenceInData:
    case State::CharacterReferenceInRcdata: {
        const DecodedEntity entity = ConsumeEntity(source, 0);
        if (entity.needsMoreInput) return Step::NeedInput;
        if (entity.characters.empty()) appendText(u'&');
        for (const char16_t unit : entity.characters) appendText(unit);
        return switchTo(source, state == State::CharacterReferenceInData ? State::Data : State::Rcdata);
    }

    case State::Rcdata:
        if (character == u'&') return advanceTo(source, State::CharacterReferenceInRcdata);
        return processTextState(source, State::Rcdata, State::RcdataLessThanSign);
    case State::Rawtext:
        return processTextState(source, State::Rawtext, State::RawtextLessThanSign);
    case State::ScriptData:
        return processTextState(source, State::ScriptData, State::ScriptDataLessThanSign);
    case State::Plaintext:
        if (character == EndOfFileMarker) return reconsumeIn(State::Data);
        appendText(character);
        return advanceTo(source, State::Plaintext);

    case State::TagOpen:
        if (character == u'!') return advanceTo(source, State::MarkupDeclarationOpen);
        if (character == u'/') return advanceTo(source, State::EndTagOpen);
        if (IsLetter(character)) {
            beginTag(TokenType::StartTag);
            return advanceTo(source, State::TagName);
        }
        if (character == u'?') return reconsumeIn(State::BogusComment);
        appendText(u'<');
        return reconsumeIn(State::Data);

    case State::EndTagOpen:
        if (IsLetter(character)) {
            beginTag(TokenType::EndTag);
            appropriateEndTagName.clear();
            return advanceTo(source, State::TagName);
        }
        if (character == u'>') return advanceTo(source, State::Data);
        if (character == EndOfFileMarker) {
            appendText("</");
            return reconsumeIn(State::Data);
        }
        return reconsumeIn(State::BogusComment);

    case State::TagName:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::BeforeAttributeName);
        if (character == u'/') return advanceTo(source, State::SelfClosingStartTag);
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == EndOfFileMarker) return reconsumeIn(State::Data);
        token.data += ToLower(character);
        return advanceTo(source, State::TagName);

    case State::RcdataLessThanSign:
        return processLessThanSignState(source, State::RcdataEndTagOpen, State::Rcdata);
    case State::RcdataEndTagOpen:
        return processEndTagOpenState(source, State::RcdataEndTagName, State::Rcdata);
    case State::RcdataEndTagName:
        return processEndTagNameState(source, State::Rcdata);
    case State::RawtextLessThanSign:
        return processLessThanSignState(source, State::RawtextEndTagOpen, State::Rawtext);
    case State::RawtextEndTagOpen:
        return processEndTagOpenState(source, State::RawtextEndTagName, State::Rawtext);
    case State::RawtextEndTagName:
        return processEndTagNameState(source, State::Rawtext);
    case State::ScriptDataLessThanSign:
        if (character == u'!') {
            appendText("<!");
            return advanceTo(source, State::ScriptDataEscapeStart);
        }
        return processLessThanSignState(source, State::ScriptDataEndTagOpen, State::ScriptData);
    case State::ScriptDataEndTagOpen:
        return processEndTagOpenState(source, State::ScriptDataEndTagName, State::ScriptData);
    case State::ScriptDataEndTagName:
        return processEndTagNameState(source, State::ScriptData);

    case State::ScriptDataEscapeStart:
    case State::ScriptDataEscapeStartDash:
        if (character != u'-') return reconsumeIn(State::ScriptData);
        appendText(u'-');
        return advanceTo(source, state == State::ScriptDataEscapeStart ? State::ScriptDataEscapeStartDash : State::ScriptDataEscapedDashDash);
    case State::ScriptDataEscaped:
        return processEscapedTextState(source, State::ScriptDataEscapedDash, State::ScriptDataEscapedLessThanSign, State::ScriptDataEscaped, false);
    case State::ScriptDataEscapedDashDash:
        if (character == u'>') {
            appendText(u'>');
            return advanceTo(source, State::ScriptData);
        }
        [[fallthrough]];
    case State::ScriptDataEscapedDash:
        return processEscapedTextState(source, State::ScriptDataEscapedDashDash, State::ScriptDataEscapedLessThanSign, State::ScriptDataEscaped, false);
    case State::ScriptDataEscapedLessThanSign:
        if (IsLetter(character)) {
            appendText(u'<');
            appendText(character);
            temporaryBuffer = ToLower(character);
            return advanceTo(source, State::ScriptDataDoubleEscapeStart);
        }
        return processLessThanSignState(source, State::ScriptDataEscapedEndTagOpen, State::ScriptDataEscaped);
    case State::ScriptDataEscapedEndTagOpen:
        return processEndTagOpenState(source, State::ScriptDataEscapedEndTagName, State::ScriptDataEscaped);
    case State::ScriptDataEscapedEndTagName:
        return processEndTagNameState(source, State::ScriptDataEscaped);
    case State::ScriptDataDoubleEscapeStart:
        return processDoubleEscapeBoundaryState(source, State::ScriptDataDoubleEscaped, State::ScriptDataEscaped);
    case State::ScriptDataDoubleEscaped:
        return processEscapedTextState(source, State::ScriptDataDoubleEscapedDash, State::ScriptDataDoubleEscapedLessThanSign, State::ScriptDataDoubleEscaped, true);
    case State::ScriptDataDoubleEscapedDashDash:
        if (character == u'>') {
            appendText(u'>');
            return advanceTo(source, State::ScriptData);
        }
        [[fallthrough]];
    case State::ScriptDataDoubleEscapedDash:
        return processEscapedTextState(source, State::ScriptDataDoubleEscapedDashDash, State::ScriptDataDoubleEscapedLessThanSign, State::ScriptDataDoubleEscaped, true);
    case State::ScriptDataDoubleEscapedLessThanSign:
        if (character != u'/') return reconsumeIn(State::ScriptDataDoubleEscaped);
        appendText(u'/');
        temporaryBuffer.clear();
        return advanceTo(source, State::ScriptDataDoubleEscapeEnd);
    case State::ScriptDataDoubleEscapeEnd:
        return processDoubleEscapeBoundaryState(source, State::ScriptDataEscaped, State::ScriptDataDoubleEscaped);

    case State::AfterAttributeValueQuoted:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::BeforeAttributeName);
        if (character == u'/') return advanceTo(source, State::SelfClosingStartTag);
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == EndOfFileMarker) return reconsumeIn(State::Data);
        return reconsumeIn(State::BeforeAttributeName);
    case State::SelfClosingStartTag:
        if (character == u'>') {
            token.isSelfClosing = true;
            return emitAndResumeInDataState(source);
        }
        return reconsumeIn(character == EndOfFileMarker ? State::Data : State::BeforeAttributeName);
    case State::BeforeAttributeName:
    case State::AttributeName:
    case State::AfterAttributeName:
        return processAttributeNameState(source);

    case State::BeforeAttributeValue:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::BeforeAttributeValue);
        if (character == u'"') return advanceTo(source, State::AttributeValueDoubleQuoted);
        if (character == u'&') return reconsumeIn(State::AttributeValueUnquoted);
        if (character == u'\'') return advanceTo(source, State::AttributeValueSingleQuoted);
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == EndOfFileMarker) return reconsumeIn(State::Data);
        token.attributes.back().value += character;
        return advanceTo(source, State::AttributeValueUnquoted);
    case State::AttributeValueDoubleQuoted:
        return processAttributeValueState(source, u'"');
    case State::AttributeValueSingleQuoted:
        return processAttributeValueState(source, u'\'');
    case State::AttributeValueUnquoted:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::BeforeAttributeName);
        return processAttributeValueState(source, u'>');
    case State::CharacterReferenceInAttributeValue: {
        const DecodedEntity entity = ConsumeEntity(source, additionalAllowedCharacter);
        if (entity.needsMoreInput) return Step::NeedInput;
        if (entity.characters.empty()) token.attributes.back().value += u'&';
        else token.attributes.back().value += entity.characters;
        if (additionalAllowedCharacter == u'"') return switchTo(source, State::AttributeValueDoubleQuoted);
        if (additionalAllowedCharacter == u'\'') return switchTo(source, State::AttributeValueSingleQuoted);
        return switchTo(source, State::AttributeValueUnquoted);
    }

    case State::BogusComment:
        token.type = TokenType::Comment;
        return reconsumeIn(State::ContinueBogusComment);
    case State::ContinueBogusComment:
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == EndOfFileMarker) return emitAndReconsumeInDataState();
        token.data += character;
        return advanceTo(source, State::ContinueBogusComment);
    case State::MarkupDeclarationOpen:
        return processMarkupDeclarationOpenState(source);
    case State::CommentStart:
        if (character == u'-') return advanceTo(source, State::CommentStartDash);
        if (character == u'>') return emitAndResumeInDataState(source);
        return processCommentState(source, "");
    case State::CommentStartDash:
        if (character == u'-') return advanceTo(source, State::CommentEnd);
        if (character == u'>') return emitAndResumeInDataState(source);
        return processCommentState(source, "-");
    case State::Comment:
        if (character == u'-') return advanceTo(source, State::CommentEndDash);
        return processCommentState(source, "");
    case State::CommentEndDash:
        if (character == u'-') return advanceTo(source, State::CommentEnd);
        return processCommentState(source, "-");
    case State::CommentEnd:
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == u'!') return advanceTo(source, State::CommentEndBang);
        if (character == u'-') {
            token.data += u'-';
            return advanceTo(source, State::CommentEnd);
        }
        return processCommentState(source, "--");
    case State::CommentEndBang:
        if (character == u'-') {
            token.data += u"--!";
            return advanceTo(source, State::CommentEndDash);
        }
        if (character == u'>') return emitAndResumeInDataState(source);
        return processCommentState(source, "--!");

    case State::Doctype:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::BeforeDoctypeName);
        if (character != EndOfFileMarker) return reconsumeIn(State::BeforeDoctypeName);
        beginDoctype();
        return emitDoctypeWithQuirks(source, true);
    case State::BeforeDoctypeName:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::BeforeDoctypeName);
        beginDoctype();
        if (character == u'>' || character == EndOfFileMarker) return emitDoctypeWithQuirks(source, character == EndOfFileMarker);
        token.data += ToLower(character);
        return advanceTo(source, State::DoctypeName);
    case State::DoctypeName:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::AfterDoctypeName);
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == EndOfFileMarker) return emitDoctypeWithQuirks(source, true);
        token.data += ToLower(character);
        return advanceTo(source, State::DoctypeName);
    case State::AfterDoctypeName:
        return processAfterDoctypeNameState(source);
    case State::AfterDoctypePublicKeyword:
        return processBeforeIdentifierState(source, State::BeforeDoctypePublicIdentifier, true, false);
    case State::BeforeDoctypePublicIdentifier:
        return processBeforeIdentifierState(source, State::BeforeDoctypePublicIdentifier, true, false);
    case State::DoctypePublicIdentifierDoubleQuoted:
        return processIdentifierState(source, u'"', token.doctype.publicIdentifier, State::AfterDoctypePublicIdentifier);
    case State::DoctypePublicIdentifierSingleQuoted:
        return processIdentifierState(source, u'\'', token.doctype.publicIdentifier, State::AfterDoctypePublicIdentifier);
    case State::AfterDoctypePublicIdentifier:
    case State::BetweenDoctypePublicAndSystemIdentifiers:
        return processBeforeIdentifierState(source, State::BetweenDoctypePublicAndSystemIdentifiers, false, true);
    case State::AfterDoctypeSystemKeyword:
    case State::BeforeDoctypeSystemIdentifier:
        return processBeforeIdentifierState(source, State::BeforeDoctypeSystemIdentifier, false, false);
    case State::DoctypeSystemIdentifierDoubleQuoted:
        return processIdentifierState(source, u'"', token.doctype.systemIdentifier, State::AfterDoctypeSystemIdentifier);
    case State::DoctypeSystemIdentifierSingleQuoted:
        return processIdentifierState(source, u'\'', token.doctype.systemIdentifier, State::AfterDoctypeSystemIdentifier);
    case State::AfterDoctypeSystemIdentifier:
        if (IsTokenizerWhitespace(character)) return advanceTo(source, State::AfterDoctypeSystemIdentifier);
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == EndOfFileMarker) return emitDoctypeWithQuirks(source, true);
        return advanceTo(source, State::BogusDoctype);
    case State::BogusDoctype:
        if (character == u'>') return emitAndResumeInDataState(source);
        if (character == EndOfFileMarker) return emitAndReconsumeInDataState();
        return advanceTo(source, State::BogusDoctype);

    case State::CdataSection:
        if (character == u']') return advanceTo(source, State::CdataSectionRightSquareBracket);
        if (character == EndOfFileMarker) return reconsumeIn(State::Data);
        appendText(character);
        return advanceTo(source, State::CdataSection);
    case State::CdataSectionRightSquareBracket:
        if (character == u']') return advanceTo(source, State::CdataSectionDoubleRightSquareBracket);
        appendText(u']');
        return reconsumeIn(State::CdataSection);
    case State::CdataSectionDoubleRightSquareBracket:
        if (character == u']' && ProgramWebKitVersion() == WebKitVersion::V616) {
            appendText(u']');
            return advanceTo(source, State::CdataSectionDoubleRightSquareBracket);
        }
        if (character == u'>') return advanceTo(source, State::Data);
        appendText("]]");
        return reconsumeIn(State::CdataSection);
    }
    throw std::logic_error("HTML tokenizer state");
}

Tokenizer::Step Tokenizer::processTextState(InputStream& source, State textState, State lessThanSignState) {
    if (character == u'<') return advanceTo(source, lessThanSignState);
    if (character == EndOfFileMarker) return reconsumeIn(State::Data);
    appendText(character);
    return advanceTo(source, textState);
}

Tokenizer::Step Tokenizer::processLessThanSignState(InputStream& source, State endTagOpenState, State textState) {
    if (character == u'/') {
        temporaryBuffer.clear();
        return advanceTo(source, endTagOpenState);
    }
    appendText(u'<');
    return reconsumeIn(textState);
}

Tokenizer::Step Tokenizer::processEndTagOpenState(InputStream& source, State endTagNameState, State textState) {
    if (IsLetter(character)) {
        appendToPossibleEndTag();
        return advanceTo(source, endTagNameState);
    }
    appendText("</");
    return reconsumeIn(textState);
}

Tokenizer::Step Tokenizer::processEndTagNameState(InputStream& source, State textState) {
    if (IsLetter(character)) {
        appendToPossibleEndTag();
        return advanceTo(source, state);
    }
    if (bufferedEndTagName == appropriateEndTagName) {
        if (IsTokenizerWhitespace(character)) return commitToEndTag(source, State::BeforeAttributeName);
        if (character == u'/') return commitToEndTag(source, State::SelfClosingStartTag);
        if (character == u'>') return commitToEndTag(source, State::Data);
    }
    appendText("</");
    token.data += temporaryBuffer;
    bufferedEndTagName.clear();
    temporaryBuffer.clear();
    return reconsumeIn(textState);
}

Tokenizer::Step Tokenizer::processEscapedTextState(InputStream& source, State dashState, State lessThanSignState, State textState, bool isDoubleEscaped) {
    if (character == u'-') {
        appendText(u'-');
        return advanceTo(source, dashState);
    }
    if (character == u'<') {
        if (isDoubleEscaped) appendText(u'<');
        return advanceTo(source, lessThanSignState);
    }
    if (character == EndOfFileMarker) return reconsumeIn(State::Data);
    appendText(character);
    return advanceTo(source, textState);
}

Tokenizer::Step Tokenizer::processDoubleEscapeBoundaryState(InputStream& source, State scriptState, State otherState) {
    if (IsTokenizerWhitespace(character) || character == u'/' || character == u'>') {
        appendText(character);
        return advanceTo(source, temporaryBuffer == u"script" ? scriptState : otherState);
    }
    if (IsLetter(character)) {
        appendText(character);
        temporaryBuffer += ToLower(character);
        return advanceTo(source, state);
    }
    return reconsumeIn(state == State::ScriptDataDoubleEscapeStart ? State::ScriptDataEscaped : State::ScriptDataDoubleEscaped);
}

Tokenizer::Step Tokenizer::processAttributeNameState(InputStream& source) {
    if (IsTokenizerWhitespace(character)) return advanceTo(source, state == State::BeforeAttributeName ? State::BeforeAttributeName : State::AfterAttributeName);
    if (character == u'/') return advanceTo(source, State::SelfClosingStartTag);
    if (character == u'=' && state != State::BeforeAttributeName) return advanceTo(source, State::BeforeAttributeValue);
    if (character == u'>') return emitAndResumeInDataState(source);
    if (character == EndOfFileMarker) return reconsumeIn(State::Data);
    if (state == State::AttributeName) token.attributes.back().name += ToLower(character);
    else beginAttribute();
    return advanceTo(source, State::AttributeName);
}

Tokenizer::Step Tokenizer::processAttributeValueState(InputStream& source, char16_t terminator) {
    if (character == terminator) return terminator == u'>' ? emitAndResumeInDataState(source) : advanceTo(source, State::AfterAttributeValueQuoted);
    if (character == u'&') {
        additionalAllowedCharacter = terminator;
        return advanceTo(source, State::CharacterReferenceInAttributeValue);
    }
    if (character == EndOfFileMarker) return reconsumeIn(State::Data);
    token.attributes.back().value += character;
    return advanceTo(source, state);
}

Tokenizer::Step Tokenizer::processMarkupDeclarationOpenState(InputStream& source) {
    MatchResult result = MatchResult::DidNotMatch;
    State newState = State::BogusComment;
    if (character == u'-') {
        result = source.AdvancePast("--");
        newState = State::CommentStart;
    } else if (ToLower(character) == u'd') {
        result = source.AdvancePastIgnoringCase("doctype");
        newState = State::Doctype;
    } else if (character == u'[' && shouldAllowCdata) {
        result = source.AdvancePast("[CDATA[");
        newState = State::CdataSection;
    }
    if (result == MatchResult::NotEnoughCharacters) return Step::NeedInput;
    if (result == MatchResult::DidNotMatch) return reconsumeIn(State::BogusComment);
    if (newState == State::CommentStart) token.type = TokenType::Comment;
    return switchTo(source, newState);
}

Tokenizer::Step Tokenizer::processCommentState(InputStream& source, std::string_view pendingText) {
    if (character == EndOfFileMarker) return emitAndReconsumeInDataState();
    token.data.append(pendingText.begin(), pendingText.end());
    token.data += character;
    return advanceTo(source, State::Comment);
}

Tokenizer::Step Tokenizer::processAfterDoctypeNameState(InputStream& source) {
    if (IsTokenizerWhitespace(character)) return advanceTo(source, State::AfterDoctypeName);
    if (character == u'>') return emitAndResumeInDataState(source);
    if (character == EndOfFileMarker) return emitDoctypeWithQuirks(source, true);
    MatchResult result = MatchResult::DidNotMatch;
    if (ToLower(character) == u'p') result = source.AdvancePastIgnoringCase("public");
    else if (ToLower(character) == u's') result = source.AdvancePastIgnoringCase("system");
    if (result == MatchResult::DidMatch)
        return switchTo(source, ToLower(character) == u'p' ? State::AfterDoctypePublicKeyword : State::AfterDoctypeSystemKeyword);
    if (result == MatchResult::NotEnoughCharacters) return Step::NeedInput;
    token.doctype.forceQuirks = true;
    return advanceTo(source, State::BogusDoctype);
}

Tokenizer::Step Tokenizer::processBeforeIdentifierState(InputStream& source, State whitespaceState, bool isPublic, bool mayEndHere) {
    if (IsTokenizerWhitespace(character)) return advanceTo(source, whitespaceState);
    if (character == u'"' || character == u'\'') {
        (isPublic ? token.doctype.hasPublicIdentifier : token.doctype.hasSystemIdentifier) = true;
        (isPublic ? token.doctype.publicIdentifier : token.doctype.systemIdentifier).clear();
        if (character == u'"') return advanceTo(source, isPublic ? State::DoctypePublicIdentifierDoubleQuoted : State::DoctypeSystemIdentifierDoubleQuoted);
        return advanceTo(source, isPublic ? State::DoctypePublicIdentifierSingleQuoted : State::DoctypeSystemIdentifierSingleQuoted);
    }
    if (character == u'>' && mayEndHere) return emitAndResumeInDataState(source);
    if (character == u'>' || character == EndOfFileMarker) return emitDoctypeWithQuirks(source, character == EndOfFileMarker);
    token.doctype.forceQuirks = true;
    return advanceTo(source, State::BogusDoctype);
}

Tokenizer::Step Tokenizer::processIdentifierState(InputStream& source, char16_t quote, std::u16string& identifier, State nextState) {
    if (character == quote) return advanceTo(source, nextState);
    if (character == u'>' || character == EndOfFileMarker) return emitDoctypeWithQuirks(source, character == EndOfFileMarker);
    identifier += character;
    return advanceTo(source, state);
}

}
