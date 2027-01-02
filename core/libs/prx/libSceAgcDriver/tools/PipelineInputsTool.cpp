#include "PipelineInputsCheck.hpp"
#include <cstdio>
#include <exception>
#include <filesystem>

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    constexpr const char* usage = "usage: agc_pipeline_inputs_check --inputs FILE --journal FILE\nFILE.incomplete beside the inputs records writes lost at shutdown; copy it with the store.\n";
    AgcDriver::Tools::PipelineInputsCheckOptions options;
    for (int index = 1; index < argc; ++index) {
        const std::filesystem::path argument = argv[index];
        if (argument == "--help" && argc == 2) {
            std::fputs(usage, stdout);
            return 0;
        }
        if (index + 1 == argc || (argument != "--inputs" && argument != "--journal")) {
            std::fputs(usage, stderr);
            return 2;
        }
        auto& path = argument == "--inputs" ? options.inputs : options.journal;
        if (!path.empty()) {
            std::fputs(usage, stderr);
            return 2;
        }
        path = argv[++index];
    }
    if (options.inputs.empty() || options.journal.empty()) {
        std::fputs(usage, stderr);
        return 2;
    }
    try {
        const auto report = AgcDriver::Tools::CheckPipelineInputs(options);
        if (!report.readable) {
            std::fputs("A complete input store and compatible pipeline journal are required.\n", stderr);
            return 4;
        }
        std::printf("%zu of %zu journaled compute pipelines have matching recorded inputs\n", report.matched, report.compute);
        std::printf("%zu of %zu journaled graphics pipelines have matching recorded inputs (%zu substituted, %zu missing)\n",
                    report.graphicsMatched, report.graphics, report.graphicsSubstituted,
                    report.graphics - report.graphicsMatched - report.graphicsSubstituted);
        if (report.portable != 0) std::printf("%zu portable records are not matched against the journal\n", report.portable);
        return report.matched == report.compute && report.graphicsMatched == report.graphics ? 0 : 5;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "agc_pipeline_inputs_check: %s\n", error.what());
        return 1;
    }
}
