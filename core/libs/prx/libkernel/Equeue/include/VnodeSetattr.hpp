#ifndef ANYPS5_LIBKERNEL_EQUEUE_VNODE_SETATTR_HPP
#define ANYPS5_LIBKERNEL_EQUEUE_VNODE_SETATTR_HPP

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>

int ChangeWatchedAttributes(int descriptor, std::optional<std::int64_t> length, const std::function<int()>& change, bool keepsWriteTime = false);
int ChangeWatchedAttributes(const std::filesystem::path& path, std::optional<std::int64_t> length, const std::function<int()>& change, bool keepsWriteTime = false);

#endif
