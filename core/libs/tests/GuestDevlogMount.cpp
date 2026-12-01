#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>

static void Require(bool value) { if (!value) std::abort(); }

int main(int argc, char** argv) {
    Require(argc == 2);
    const std::string_view mode = argv[1];
    if (mode == "missing") {
        Require(!std::filesystem::exists("devlog"));
        return 0;
    }
    Require(mode == "declared");
    Require(std::filesystem::is_directory("devlog/app"));
    Require(std::strcmp(GetAppTitleId_nid_postfix().value, "PPSA00000") == 0);
    const auto resolved = ResolvePath_nid_no_patch("/devlog/app/debug.log");
    {
        std::ofstream file(resolved);
        Require(file.is_open());
        file << "log";
    }
    Require(std::filesystem::is_regular_file(resolved));
    std::filesystem::remove_all("devlog");
}
