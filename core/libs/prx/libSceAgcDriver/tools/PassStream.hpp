#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PASSSTREAM_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PASSSTREAM_HPP

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct StreamedRun {
    std::uint64_t address = 0;
    std::vector<std::byte> bytes;
};

class PassStream {
public:
    static PassStream Writer(const std::filesystem::path& target);
    static PassStream Reader(const std::filesystem::path& source);

    void Send(const std::string& pass, std::span<const StreamedRun> runs);
    std::vector<StreamedRun> Take(const std::string& pass);

private:
    struct Close {
        void operator()(std::FILE* file) const { std::fclose(file); }
    };

    explicit PassStream(std::FILE* opened);
    void write(const void* data, std::size_t bytes);
    bool read(void* data, std::size_t bytes);

    std::unique_ptr<std::FILE, Close> file;
    std::map<std::string, std::vector<StreamedRun>> early;
};

}

#endif
