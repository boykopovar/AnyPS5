#ifndef CORE_LIBS_PRX_LIBC_LINKCONTAINMENT_HPP
#define CORE_LIBS_PRX_LIBC_LINKCONTAINMENT_HPP

#include <filesystem>
#include <optional>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

namespace LinkContainment {

enum class FinalLink { Follow, Keep };
enum class LinkKind { None, Link, Unreadable, VolumeMount };

using Moved = std::pair<std::filesystem::path, std::filesystem::path>;

LinkKind ReadLink(const std::filesystem::path& path, std::filesystem::path& target);

std::filesystem::path PhysicalRoot(const std::filesystem::path& directory);

std::filesystem::path StripVerbatimPrefix(const std::filesystem::path& path);

void InvalidateDirectoryCache() noexcept;

bool Within(const std::filesystem::path& physical, const std::filesystem::path& root);

std::error_code CheckBelow(const std::filesystem::path& root, const std::filesystem::path& resolved,
    std::span<const std::filesystem::path> otherRoots, FinalLink final,
    const std::optional<std::filesystem::path>& appSandbox = std::nullopt);

std::error_code CheckTarget(const std::filesystem::path& physicalParent, const std::filesystem::path& target,
    std::span<const std::filesystem::path> physicalRoots, const std::optional<Moved>& moved = std::nullopt);

}

#endif
