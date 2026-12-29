#pragma once

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#ifdef __APPLE__
#include <crt_externs.h>
#endif

class VideoOutTestEnvironment final {
    std::filesystem::path previous;
    std::filesystem::path root;

public:
    explicit VideoOutTestEnvironment(bool ps4 = false) : previous(std::filesystem::current_path()) {
        const auto seed = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) ^
                          (static_cast<std::uint64_t>(std::random_device{}()) << 32u) ^ std::random_device{}();
        for (std::uint32_t attempt = 0; attempt < 64; ++attempt) {
            const auto candidate = std::filesystem::temp_directory_path() /
                                   ("anyps5-video-out-" + std::to_string(seed + attempt));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                root = candidate;
                break;
            }
            if (error) throw std::runtime_error("Cannot create VideoOut test directory: " + error.message());
        }
        if (root.empty()) throw std::runtime_error("Cannot allocate a unique VideoOut test directory");
        try {
            std::filesystem::current_path(root);
            std::filesystem::create_directories("app0/sce_sys");
            if (ps4) {
                const std::uint32_t header[] = {0x46535000, 0x0101, 52, 72, 2};
                const std::uint32_t entries[] = {0x02040000, 8, 8, 0, 0x02040006, 10, 12, 8};
                constexpr char data[] = "TITLE\0TITLE_ID\0\0\0\0\0\0Example\0CUSA00000\0\0";
                std::ofstream param("app0/sce_sys/param.sfo", std::ios::binary);
                param.write(reinterpret_cast<const char*>(header), sizeof(header));
                param.write(reinterpret_cast<const char*>(entries), sizeof(entries));
                param.write(data, sizeof(data));
                if (!param) throw std::runtime_error("Cannot write VideoOut param.sfo fixture");
            } else {
                std::ofstream param("app0/sce_sys/param.json", std::ios::binary);
                param << R"({"titleId":"PPSA00000","localizedParameters":{"en-US":{"titleName":"Example"}},"downloadDataSize":0})";
                if (!param) throw std::runtime_error("Cannot write VideoOut param.json fixture");
            }
        } catch (...) {
            std::error_code error;
            std::filesystem::current_path(previous, error);
            std::filesystem::remove_all(root, error);
            throw;
        }
    }

    ~VideoOutTestEnvironment() {
        std::error_code error;
        std::filesystem::current_path(previous, error);
        std::filesystem::remove_all(root, error);
    }

    VideoOutTestEnvironment(const VideoOutTestEnvironment&) = delete;
    VideoOutTestEnvironment& operator=(const VideoOutTestEnvironment&) = delete;
};

#ifdef __APPLE__
extern "C" [[noreturn]] void Aps5StartGuest_nid_no_patch(void (*entry)(void*, void*), void* block);
#endif

template<int (*Run)()>
int RunVideoOutTest() {
#ifdef __APPLE__
    Aps5StartGuest_nid_no_patch([](void*, void*) { std::exit(Run()); }, nullptr);
#else
    return Run();
#endif
}

template<int (*Run)(int, char**)>
int RunVideoOutTest(int argc, char** argv) {
#ifdef __APPLE__
    static_cast<void>(argc);
    static_cast<void>(argv);
    Aps5StartGuest_nid_no_patch([](void*, void*) { std::exit(Run(*_NSGetArgc(), *_NSGetArgv())); }, nullptr);
#else
    return Run(argc, argv);
#endif
}
