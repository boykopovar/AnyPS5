#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace {

constexpr std::array<const char*, 9> WarningNames{
    "U_USING_FALLBACK_WARNING",
    "U_USING_DEFAULT_WARNING",
    "U_SAFECLONE_ALLOCATED_WARNING",
    "U_STATE_OLD_WARNING",
    "U_STRING_NOT_TERMINATED_WARNING",
    "U_SORT_KEY_TOO_SHORT_WARNING",
    "U_AMBIGUOUS_ALIAS_WARNING",
    "U_DIFFERENT_UCA_VERSION",
    "U_PLUGIN_CHANGED_LEVEL_WARNING"
};

constexpr std::array<const char*, 32> StandardNames{
    "U_ZERO_ERROR",
    "U_ILLEGAL_ARGUMENT_ERROR",
    "U_MISSING_RESOURCE_ERROR",
    "U_INVALID_FORMAT_ERROR",
    "U_FILE_ACCESS_ERROR",
    "U_INTERNAL_PROGRAM_ERROR",
    "U_MESSAGE_PARSE_ERROR",
    "U_MEMORY_ALLOCATION_ERROR",
    "U_INDEX_OUTOFBOUNDS_ERROR",
    "U_PARSE_ERROR",
    "U_INVALID_CHAR_FOUND",
    "U_TRUNCATED_CHAR_FOUND",
    "U_ILLEGAL_CHAR_FOUND",
    "U_INVALID_TABLE_FORMAT",
    "U_INVALID_TABLE_FILE",
    "U_BUFFER_OVERFLOW_ERROR",
    "U_UNSUPPORTED_ERROR",
    "U_RESOURCE_TYPE_MISMATCH",
    "U_ILLEGAL_ESCAPE_SEQUENCE",
    "U_UNSUPPORTED_ESCAPE_SEQUENCE",
    "U_NO_SPACE_AVAILABLE",
    "U_CE_NOT_FOUND_ERROR",
    "U_PRIMARY_TOO_LONG_ERROR",
    "U_STATE_TOO_OLD_ERROR",
    "U_TOO_MANY_ALIASES_ERROR",
    "U_ENUM_OUT_OF_SYNC_ERROR",
    "U_INVARIANT_CONVERSION_ERROR",
    "U_INVALID_STATE_ERROR",
    "U_COLLATOR_VERSION_MISMATCH",
    "U_USELESS_COLLATOR_ERROR",
    "U_NO_WRITE_PERMISSION",
    "U_INPUT_TOO_LONG_ERROR"
};

constexpr std::array<const char*, 35> TransliteratorNames{
    "U_BAD_VARIABLE_DEFINITION",
    "U_MALFORMED_RULE",
    "U_MALFORMED_SET",
    "U_MALFORMED_SYMBOL_REFERENCE",
    "U_MALFORMED_UNICODE_ESCAPE",
    "U_MALFORMED_VARIABLE_DEFINITION",
    "U_MALFORMED_VARIABLE_REFERENCE",
    "U_MISMATCHED_SEGMENT_DELIMITERS",
    "U_MISPLACED_ANCHOR_START",
    "U_MISPLACED_CURSOR_OFFSET",
    "U_MISPLACED_QUANTIFIER",
    "U_MISSING_OPERATOR",
    "U_MISSING_SEGMENT_CLOSE",
    "U_MULTIPLE_ANTE_CONTEXTS",
    "U_MULTIPLE_CURSORS",
    "U_MULTIPLE_POST_CONTEXTS",
    "U_TRAILING_BACKSLASH",
    "U_UNDEFINED_SEGMENT_REFERENCE",
    "U_UNDEFINED_VARIABLE",
    "U_UNQUOTED_SPECIAL",
    "U_UNTERMINATED_QUOTE",
    "U_RULE_MASK_ERROR",
    "U_MISPLACED_COMPOUND_FILTER",
    "U_MULTIPLE_COMPOUND_FILTERS",
    "U_INVALID_RBT_SYNTAX",
    "U_INVALID_PROPERTY_PATTERN",
    "U_MALFORMED_PRAGMA",
    "U_UNCLOSED_SEGMENT",
    "U_ILLEGAL_CHAR_IN_SEGMENT",
    "U_VARIABLE_RANGE_EXHAUSTED",
    "U_VARIABLE_RANGE_OVERLAP",
    "U_ILLEGAL_CHARACTER",
    "U_INTERNAL_TRANSLITERATOR_ERROR",
    "U_INVALID_ID",
    "U_INVALID_FUNCTION"
};

constexpr std::array<const char*, 33> FormatNames{
    "U_UNEXPECTED_TOKEN",
    "U_MULTIPLE_DECIMAL_SEPARATORS",
    "U_MULTIPLE_EXPONENTIAL_SYMBOLS",
    "U_MALFORMED_EXPONENTIAL_PATTERN",
    "U_MULTIPLE_PERCENT_SYMBOLS",
    "U_MULTIPLE_PERMILL_SYMBOLS",
    "U_MULTIPLE_PAD_SPECIFIERS",
    "U_PATTERN_SYNTAX_ERROR",
    "U_ILLEGAL_PAD_POSITION",
    "U_UNMATCHED_BRACES",
    "U_UNSUPPORTED_PROPERTY",
    "U_UNSUPPORTED_ATTRIBUTE",
    "U_ARGUMENT_TYPE_MISMATCH",
    "U_DUPLICATE_KEYWORD",
    "U_UNDEFINED_KEYWORD",
    "U_DEFAULT_KEYWORD_MISSING",
    "U_DECIMAL_NUMBER_SYNTAX_ERROR",
    "U_FORMAT_INEXACT_ERROR",
    "U_NUMBER_ARG_OUTOFBOUNDS_ERROR",
    "U_NUMBER_SKELETON_SYNTAX_ERROR",
    "U_MF_UNRESOLVED_VARIABLE_ERROR",
    "U_MF_SYNTAX_ERROR",
    "U_MF_UNKNOWN_FUNCTION_ERROR",
    "U_MF_VARIANT_KEY_MISMATCH_ERROR",
    "U_MF_FORMATTING_ERROR",
    "U_MF_NONEXHAUSTIVE_PATTERN_ERROR",
    "U_MF_DUPLICATE_OPTION_NAME_ERROR",
    "U_MF_SELECTOR_ERROR",
    "U_MF_MISSING_SELECTOR_ANNOTATION_ERROR",
    "U_MF_DUPLICATE_DECLARATION_ERROR",
    "U_MF_OPERAND_MISMATCH_ERROR",
    "U_MF_DUPLICATE_VARIANT_ERROR",
    "U_MF_BAD_OPTION"
};

constexpr std::array<const char*, 14> BreakIteratorNames{
    "U_BRK_INTERNAL_ERROR",
    "U_BRK_HEX_DIGITS_EXPECTED",
    "U_BRK_SEMICOLON_EXPECTED",
    "U_BRK_RULE_SYNTAX",
    "U_BRK_UNCLOSED_SET",
    "U_BRK_ASSIGN_ERROR",
    "U_BRK_VARIABLE_REDFINITION",
    "U_BRK_MISMATCHED_PAREN",
    "U_BRK_NEW_LINE_IN_QUOTED_STRING",
    "U_BRK_UNDEFINED_VARIABLE",
    "U_BRK_INIT_ERROR",
    "U_BRK_RULE_EMPTY_SET",
    "U_BRK_UNRECOGNIZED_OPTION",
    "U_BRK_MALFORMED_RULE_TAG"
};

constexpr std::array<const char*, 22> RegexNames{
    "U_REGEX_INTERNAL_ERROR",
    "U_REGEX_RULE_SYNTAX",
    "U_REGEX_INVALID_STATE",
    "U_REGEX_BAD_ESCAPE_SEQUENCE",
    "U_REGEX_PROPERTY_SYNTAX",
    "U_REGEX_UNIMPLEMENTED",
    "U_REGEX_MISMATCHED_PAREN",
    "U_REGEX_NUMBER_TOO_BIG",
    "U_REGEX_BAD_INTERVAL",
    "U_REGEX_MAX_LT_MIN",
    "U_REGEX_INVALID_BACK_REF",
    "U_REGEX_INVALID_FLAG",
    "U_REGEX_LOOK_BEHIND_LIMIT",
    "U_REGEX_SET_CONTAINS_STRING",
    "U_REGEX_OCTAL_TOO_BIG",
    "U_REGEX_MISSING_CLOSE_BRACKET",
    "U_REGEX_INVALID_RANGE",
    "U_REGEX_STACK_OVERFLOW",
    "U_REGEX_TIME_OUT",
    "U_REGEX_STOPPED_BY_CALLER",
    "U_REGEX_PATTERN_TOO_BIG",
    "U_REGEX_INVALID_CAPTURE_GROUP_NAME"
};

constexpr std::array<const char*, 9> IdnaNames{
    "U_STRINGPREP_PROHIBITED_ERROR",
    "U_STRINGPREP_UNASSIGNED_ERROR",
    "U_STRINGPREP_CHECK_BIDI_ERROR",
    "U_IDNA_STD3_ASCII_RULES_ERROR",
    "U_IDNA_ACE_PREFIX_ERROR",
    "U_IDNA_VERIFICATION_ERROR",
    "U_IDNA_LABEL_TOO_LONG_ERROR",
    "U_IDNA_ZERO_LENGTH_LABEL_ERROR",
    "U_IDNA_DOMAIN_NAME_TOO_LONG_ERROR"
};

constexpr std::array<const char*, 2> PluginNames{
    "U_PLUGIN_TOO_HIGH",
    "U_PLUGIN_DIDNT_SET_LEVEL"
};

struct ErrorRange {
    std::int64_t start;
    std::span<const char* const> names;
};

constexpr std::array<ErrorRange, 8> ErrorRanges{{
    {-128, WarningNames},
    {0, StandardNames},
    {0x10000, TransliteratorNames},
    {0x10100, FormatNames},
    {0x10200, BreakIteratorNames},
    {0x10300, RegexNames},
    {0x10400, IdnaNames},
    {0x10500, PluginNames}
}};

std::int32_t ReadErrorCode(const Icu::ErrorCode* self, const char* caller, bool reset = false) {
    constexpr auto statusOffset = sizeof(std::uintptr_t);
    const auto address = reinterpret_cast<std::uintptr_t>(self);
    if (!self || address > UINTPTR_MAX - statusOffset) GuestFault_nid_no_patch(caller);
    const GuestPtr<std::int32_t> status(reinterpret_cast<const void*>(address + statusOffset));
    std::int32_t code = 0;
    if (!status.CopyIn(code) || (reset && !status.CopyOut(0))) GuestFault_nid_no_patch(caller);
    return code;
}

}

extern "C" {

const char* APS5_VABI u_errorName_nid_postfix(std::int32_t code) {
    for (const auto& range : ErrorRanges) {
        const std::int64_t index = code - range.start;
        if (index >= 0 && index < static_cast<std::int64_t>(range.names.size())) return range.names[static_cast<std::size_t>(index)];
    }
    return "[BOGUS UErrorCode]";
}

std::int32_t APS5_VABI _ZN6icu_689ErrorCode5resetEv_nid_postfix(Icu::ErrorCode* self) {
    return ReadErrorCode(self, __func__, true);
}

const char* APS5_VABI _ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(const Icu::ErrorCode* self) {
    constexpr std::int32_t Icu68FormatErrorLimit = 0x10114;
    constexpr std::int32_t BreakIteratorErrorStart = 0x10200;
    const auto code = ReadErrorCode(self, __func__);
    if (code >= Icu68FormatErrorLimit && code < BreakIteratorErrorStart) return "[BOGUS UErrorCode]";
    return u_errorName_nid_postfix(code);
}

void APS5_VABI _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(const Icu::ErrorCode* self) {
    if (ReadErrorCode(self, __func__) <= 0) return;

    using HandleFailure = void (APS5_VABI*)(const Icu::ErrorCode*);
    constexpr auto handlerOffset = 2 * sizeof(HandleFailure);
    std::uintptr_t vtable = 0;
    if (!GuestCopyIn_nid_no_patch(&vtable, self, sizeof(vtable)) || !vtable || vtable > UINTPTR_MAX - handlerOffset) {
        GuestFault_nid_no_patch(__func__);
    }
    HandleFailure handler = nullptr;
    if (!GuestCopyIn_nid_no_patch(&handler, reinterpret_cast<const void*>(vtable + handlerOffset), sizeof(handler)) ||
        !GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(handler))) {
        GuestFault_nid_no_patch(__func__);
    }
    handler(self);
}

void APS5_VABI _ZNK6icu_689ErrorCode13handleFailureEv_nid_postfix(const Icu::ErrorCode*) {}

void APS5_VABI _ZN6icu_689ErrorCodeD1Ev_nid_postfix(Icu::ErrorCode*) {}

void APS5_VABI _ZN6icu_689ErrorCodeD2Ev_nid_postfix(Icu::ErrorCode*) {}

}
