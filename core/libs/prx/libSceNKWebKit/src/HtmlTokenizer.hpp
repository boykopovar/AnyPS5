#pragma once

#include "prx/libSceNKWebKit/src/HtmlInputStream.hpp"
#include "prx/libSceNKWebKit/src/HtmlToken.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace NKWebKit::Html {

class Tokenizer {
public:
    RawToken* NextToken(InputStream& source);

    void SetForceNullCharacterReplacement(bool value) { forceNullCharacterReplacement = value; }
    void SetShouldAllowCdata(bool value) { shouldAllowCdata = value; }
    void SetPlaintextState() { state = State::Plaintext; }
    void SetRawtextState() { state = State::Rawtext; }
    void SetRcdataState() { state = State::Rcdata; }
    void SetScriptDataState() { state = State::ScriptData; }

private:
    enum class State : std::uint8_t {
        Data,
        CharacterReferenceInData,
        Rcdata,
        CharacterReferenceInRcdata,
        Rawtext,
        ScriptData,
        Plaintext,
        TagOpen,
        EndTagOpen,
        TagName,
        RcdataLessThanSign,
        RcdataEndTagOpen,
        RcdataEndTagName,
        RawtextLessThanSign,
        RawtextEndTagOpen,
        RawtextEndTagName,
        ScriptDataLessThanSign,
        ScriptDataEndTagOpen,
        ScriptDataEndTagName,
        ScriptDataEscapeStart,
        ScriptDataEscapeStartDash,
        ScriptDataEscaped,
        ScriptDataEscapedDash,
        ScriptDataEscapedDashDash,
        ScriptDataEscapedLessThanSign,
        ScriptDataEscapedEndTagOpen,
        ScriptDataEscapedEndTagName,
        ScriptDataDoubleEscapeStart,
        ScriptDataDoubleEscaped,
        ScriptDataDoubleEscapedDash,
        ScriptDataDoubleEscapedDashDash,
        ScriptDataDoubleEscapedLessThanSign,
        ScriptDataDoubleEscapeEnd,
        BeforeAttributeName,
        AttributeName,
        AfterAttributeName,
        BeforeAttributeValue,
        AttributeValueDoubleQuoted,
        AttributeValueSingleQuoted,
        AttributeValueUnquoted,
        CharacterReferenceInAttributeValue,
        AfterAttributeValueQuoted,
        SelfClosingStartTag,
        BogusComment,
        ContinueBogusComment,
        MarkupDeclarationOpen,
        CommentStart,
        CommentStartDash,
        Comment,
        CommentEndDash,
        CommentEnd,
        CommentEndBang,
        Doctype,
        BeforeDoctypeName,
        DoctypeName,
        AfterDoctypeName,
        AfterDoctypePublicKeyword,
        BeforeDoctypePublicIdentifier,
        DoctypePublicIdentifierDoubleQuoted,
        DoctypePublicIdentifierSingleQuoted,
        AfterDoctypePublicIdentifier,
        BetweenDoctypePublicAndSystemIdentifiers,
        AfterDoctypeSystemKeyword,
        BeforeDoctypeSystemIdentifier,
        DoctypeSystemIdentifierDoubleQuoted,
        DoctypeSystemIdentifierSingleQuoted,
        AfterDoctypeSystemIdentifier,
        BogusDoctype,
        CdataSection,
        CdataSectionRightSquareBracket,
        CdataSectionDoubleRightSquareBracket
    };

    enum class Step : std::uint8_t { Continue, NeedInput, Emit };

    Step processCharacter(InputStream& source);
    Step processTextState(InputStream& source, State characterReferenceState, State lessThanSignState);
    Step processLessThanSignState(InputStream& source, State endTagOpenState, State textState);
    Step processEndTagOpenState(InputStream& source, State endTagNameState, State textState);
    Step processEndTagNameState(InputStream& source, State textState);
    Step processEscapedTextState(InputStream& source, State dashState, State lessThanSignState, State textState, bool isDoubleEscaped);
    Step processDoubleEscapeBoundaryState(InputStream& source, State scriptState, State otherState);
    Step processAttributeNameState(InputStream& source);
    Step processAttributeValueState(InputStream& source, char16_t terminator);
    Step processMarkupDeclarationOpenState(InputStream& source);
    Step processCommentState(InputStream& source, std::string_view pendingText);
    Step processAfterDoctypeNameState(InputStream& source);
    Step processBeforeIdentifierState(InputStream& source, State whitespaceState, bool isPublic, bool mayEndHere);
    Step processIdentifierState(InputStream& source, char16_t quote, std::u16string& identifier, State nextState);

    Step advanceTo(InputStream& source, State newState);
    Step switchTo(InputStream& source, State newState);
    Step reconsumeIn(State newState);
    Step emitAndResumeInDataState(InputStream& source);
    Step emitAndReconsumeInDataState();
    Step emitEndOfFile(InputStream& source);
    Step emitDoctypeWithQuirks(InputStream& source, bool isAtEndOfFile);
    Step commitToEndTag(InputStream& source, State newState);

    void appendText(char16_t character);
    void appendText(std::string_view characters);
    void appendToPossibleEndTag();
    void beginTag(TokenType type);
    void beginDoctype();
    void beginAttribute();
    void flushBufferedEndTag();
    void saveEndTagNameIfNeeded();
    bool isInEndTagBufferingState() const;
    bool hasBufferedCharacters() const { return token.type == TokenType::Character; }
    bool skipsNullCharacters(State inState) const;

    bool forceNullCharacterReplacement{false};
    bool shouldAllowCdata{false};
    State state{State::Data};
    char16_t character{0};
    char16_t additionalAllowedCharacter{0};
    InputPreprocessor preprocessor;
    RawToken token;
    std::u16string appropriateEndTagName;
    std::u16string temporaryBuffer;
    std::u16string bufferedEndTagName;
};

}
