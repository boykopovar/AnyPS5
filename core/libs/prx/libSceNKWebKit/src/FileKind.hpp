#pragma once

#include "prx/libSceNKWebKit/src/ContentPolicyMatch.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace NKWebKit {

enum class FileKind : std::uint8_t { Sheet, StyleText, Image, Script, Font, Track, Raw };

inline bool FailsWithErrorStatus(FileKind kind) { return kind != FileKind::Image && kind != FileKind::Raw; }
bool IsModulePreload(std::u16string_view relation);
std::optional<FileKind> KindOfPreload(std::u16string_view relation, std::u16string_view destination);
bool IsPreloadTypeSupported(FileKind kind, std::u16string_view mimeType);
ContentPolicy::Answer AnswerForFile(const ContentPolicy::PolicySet& policies, FileKind kind, const ContentPolicy::Address& address, std::u16string_view nonce);

}  // namespace NKWebKit
