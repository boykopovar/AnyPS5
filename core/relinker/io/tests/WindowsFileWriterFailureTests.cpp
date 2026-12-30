#include "../src/WindowsFileOutput.hpp"
#include <io/NativePath.hpp>
#include <domain/Types.hpp>
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(const bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    require(file.is_open(), "Cannot read failure-test file: " + Io::Utf8Path(path));
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

struct Probe {
    std::filesystem::path Target;
    std::filesystem::path Backup;
    std::filesystem::path Replacement;
    HANDLE BackupHandle = INVALID_HANDLE_VALUE;
    std::size_t Writes = 0;
    std::size_t Bytes = 0;
    std::size_t Replaces = 0;
    std::size_t Moves = 0;
};

Probe probe;
const std::string previous = "previous output must survive";

std::vector<std::uint8_t> daclBytes(const std::filesystem::path& path) {
    DWORD length = 0;
    GetFileSecurityW(path.c_str(), DACL_SECURITY_INFORMATION, nullptr, 0, &length);
    require(length != 0, "Cannot size the security fixture");
    std::vector<std::uint8_t> descriptor(length);
    require(GetFileSecurityW(path.c_str(), DACL_SECURITY_INFORMATION, descriptor.data(), length, &length) != 0, "Cannot read the security fixture");
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL dacl = nullptr;
    require(GetSecurityDescriptorDacl(descriptor.data(), &present, &dacl, &defaulted) && present && dacl, "The fixture has no DACL");
    const auto bytes = reinterpret_cast<const std::uint8_t*>(dacl);
    return {bytes, bytes + dacl->AclSize};
}

void makePrivate(const std::filesystem::path& path, DWORD rights = FILE_ALL_ACCESS) {
    HANDLE token = nullptr;
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != 0, "Cannot open the test process token");
    const std::unique_ptr<void, decltype(&CloseHandle)> held(token, CloseHandle);
    DWORD length = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &length);
    std::vector<std::uint8_t> information(length);
    require(GetTokenInformation(token, TokenUser, information.data(), length, &length) != 0, "Cannot read the test user");
    const auto sid = reinterpret_cast<const TOKEN_USER*>(information.data())->User.Sid;
    std::vector<std::uint8_t> bytes(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + GetLengthSid(sid));
    const auto dacl = reinterpret_cast<PACL>(bytes.data());
    require(InitializeAcl(dacl, static_cast<DWORD>(bytes.size()), ACL_REVISION) != 0, "Cannot initialize the private DACL");
    require(AddAccessAllowedAce(dacl, ACL_REVISION, rights, sid) != 0, "Cannot grant the test user access");
    SECURITY_DESCRIPTOR descriptor;
    require(InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) != 0, "Cannot initialize fixture security");
    require(SetSecurityDescriptorDacl(&descriptor, TRUE, dacl, FALSE) != 0, "Cannot set the private DACL");
    require(SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED) != 0, "Cannot protect fixture control");
    require(SetFileSecurityW(path.c_str(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, &descriptor) != 0, "Cannot protect the fixture");
}

BOOL WINAPI privateReplacement(LPCWSTR target, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved) {
    const auto original = daclBytes(target);
    require(daclBytes(replacement) == original, "The staged data has broader or different access than the target");
    return ReplaceFileW(target, replacement, backup, flags, exclude, reserved);
}

BOOL WINAPI shortWrite(HANDLE handle, LPCVOID data, DWORD size, LPDWORD written, LPOVERLAPPED overlapped) {
    require(readFile(probe.Target) == previous, "Writing a stage changed the original output before replacement");
    ++probe.Writes;
    const auto result = WriteFile(handle, data, std::min<DWORD>(size, 2), written, overlapped);
    if (result) probe.Bytes += *written;
    return result;
}

BOOL WINAPI zeroWrite(HANDLE, LPCVOID, DWORD, LPDWORD written, LPOVERLAPPED) {
    ++probe.Writes;
    *written = 0;
    return TRUE;
}

BOOL WINAPI partialWrite(HANDLE handle, LPCVOID data, DWORD size, LPDWORD written, LPOVERLAPPED overlapped) {
    if (probe.Writes == 0) return shortWrite(handle, data, size, written, overlapped);
    ++probe.Writes;
    *written = 0;
    SetLastError(ERROR_DISK_FULL);
    return FALSE;
}

BOOL WINAPI failFlush(HANDLE) {
    SetLastError(ERROR_DISK_FULL);
    return FALSE;
}

BOOL WINAPI failClose(HANDLE) {
    SetLastError(ERROR_WRITE_FAULT);
    return FALSE;
}

BOOL WINAPI observeReplace(LPCWSTR target, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved) {
    ++probe.Replaces;
    require(readFile(target) == previous, "The original changed before its replacement was committed");
    return ReplaceFileW(target, replacement, backup, flags, exclude, reserved);
}

BOOL WINAPI failReplacement(LPCWSTR target, LPCWSTR replacement, LPCWSTR backup, DWORD, LPVOID, LPVOID) {
    ++probe.Replaces;
    probe.Backup = backup;
    probe.Replacement = replacement;
    require(readFile(target) == previous, "The original changed before the replacement-failure probe");
    SetLastError(ERROR_UNABLE_TO_MOVE_REPLACEMENT);
    return FALSE;
}

BOOL WINAPI moveOriginalThenFail(LPCWSTR target, LPCWSTR replacement, LPCWSTR backup, DWORD, LPVOID, LPVOID) {
    ++probe.Replaces;
    probe.Backup = backup;
    probe.Replacement = replacement;
    require(MoveFileExW(target, backup, 0) != 0, "Cannot move the original into its recovery backup");
    SetLastError(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2);
    return FALSE;
}

BOOL WINAPI failRecovery(LPCWSTR, LPCWSTR, DWORD flags) {
    ++probe.Moves;
    require((flags & MOVEFILE_REPLACE_EXISTING) == 0, "Recovery would overwrite another output");
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

BOOL WINAPI competingOutput(LPCWSTR source, LPCWSTR target, DWORD flags) {
    ++probe.Moves;
    require((flags & MOVEFILE_REPLACE_EXISTING) == 0, "A new output would overwrite a competing file");
    std::ofstream(std::filesystem::path(target), std::ios::binary) << "competing output";
    return MoveFileExW(source, target, flags);
}

BOOL WINAPI lockBackup(LPCWSTR target, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved) {
    probe.Backup = backup;
    if (!ReplaceFileW(target, replacement, backup, flags, exclude, reserved)) return FALSE;
    probe.BackupHandle = CreateFileW(backup, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return TRUE;
}

BOOL WINAPI reuseMovedPath(LPCWSTR source, LPCWSTR target, DWORD flags) {
    if (!MoveFileExW(source, target, flags)) return FALSE;
    probe.Replacement = source;
    std::ofstream(probe.Replacement, std::ios::binary) << "another writer";
    return TRUE;
}

BOOL WINAPI reuseReplacedPath(LPCWSTR target, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved) {
    if (!ReplaceFileW(target, replacement, backup, flags, exclude, reserved)) return FALSE;
    probe.Replacement = replacement;
    std::ofstream(probe.Replacement, std::ios::binary) << "another writer";
    return TRUE;
}

void requireExtendedStage(const std::filesystem::path& path) {
    const auto& name = path.native();
    require(name.starts_with(L"\\\\?\\"), "The staging path is not an extended absolute path");
}

class CurrentDirectory {
    std::filesystem::path previous = std::filesystem::current_path();

public:
    explicit CurrentDirectory(const std::filesystem::path& directory) {
        std::filesystem::current_path(directory);
    }

    ~CurrentDirectory() {
        std::error_code ignored;
        std::filesystem::current_path(previous, ignored);
    }
};

BOOL WINAPI extendedMove(LPCWSTR source, LPCWSTR target, DWORD flags) {
    ++probe.Moves;
    requireExtendedStage(source);
    require(std::filesystem::path(source).native().size() > MAX_PATH, "The long-path move does not exceed MAX_PATH");
    return MoveFileExW(source, target, flags);
}

BOOL WINAPI extendedReplace(LPCWSTR target, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved) {
    ++probe.Replaces;
    requireExtendedStage(replacement);
    requireExtendedStage(backup);
    require(std::filesystem::path(replacement).native().size() > MAX_PATH && std::filesystem::path(backup).native().size() > MAX_PATH,
            "The long-path replacement does not exceed MAX_PATH");
    require(readFile(target) == previous, "The old long-path output changed before replacement");
    return ReplaceFileW(target, replacement, backup, flags, exclude, reserved);
}

std::vector<std::filesystem::path> stages(const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> result;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        if (entry.path().filename().string().starts_with(".anyps5-")) result.push_back(entry.path());
    return result;
}

template<typename TAction>
std::string failure(TAction action) {
    try {
        action();
    } catch (const Domain::RelinkerException& error) {
        return error.what();
    }
    throw std::runtime_error("The injected output failure reported success");
}

void runLongPaths(const std::filesystem::path& root, const std::ios::openmode mode, const std::string& data, const std::string& expected) {
    constexpr std::size_t parentLength = 245;
    require(root.native().size() + 10 < parentLength, "The test root is too long for a near-MAX_PATH fixture");
    const auto directory = root / (std::wstring(L"\u65e5\u672c-") + std::wstring(parentLength - root.native().size() - 4, L'x'));
    require(directory.native().size() == parentLength, "The long-path fixture has an unexpected length");
    const auto& name = directory.native();
    const auto extendedDirectory = std::filesystem::path(name.starts_with(L"\\\\?\\") ? name :
        name.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + name.substr(2) : L"\\\\?\\" + name);
    std::filesystem::create_directory(extendedDirectory);
    const CurrentDirectory working(directory);
    for (const bool relative : {false, true}) {
        for (const bool existing : {false, true}) {
            probe = {};
            const auto output = directory / (std::string(relative ? "r" : "a") + (existing ? "old" : "new") + ".bin");
            require(output.native().size() < MAX_PATH, "The requested destination exceeds MAX_PATH");
            if (existing) std::ofstream(output, std::ios::binary) << previous;
            probe.Target = relative ? output.filename() : output;
            require(!probe.Target.empty() && probe.Target.is_relative() == relative, "Cannot form the requested relative output");
            Io::Detail::WindowsFileOperations operations;
            operations.Move = extendedMove;
            operations.Replace = extendedReplace;
            require(Io::Detail::ReplaceWindowsFile(probe.Target, Io::Utf8Path(probe.Target), mode, data.data(), data.size(), operations),
                    "A near-MAX_PATH output could not be written");
            require(probe.Moves == (existing ? 0u : 1u) && probe.Replaces == (existing ? 1u : 0u), "The long-path test did not exercise its promotion path");
            require(readFile(output) == expected, "A near-MAX_PATH output has incorrect bytes");
            require(stages(extendedDirectory).empty(), "A long-path output leaked temporary files");
        }
    }
}

BOOL WINAPI changeDirectoryOnFlush(HANDLE handle) {
    std::filesystem::current_path("other");
    return FlushFileBuffers(handle);
}

void runCurrentDirectory(const std::filesystem::path& root, const std::ios::openmode mode, const std::string& data, const std::string& expected) {
    const auto directory = root / "current-directory";
    std::filesystem::create_directory(directory);
    const auto other = directory / "other";
    std::filesystem::create_directory(other);
    for (const bool existing : {true, false}) {
        const CurrentDirectory working(directory);
        const auto target = std::filesystem::path(existing ? "old.bin" : "new.bin");
        if (existing) std::ofstream(target, std::ios::binary) << previous;
        require(Io::Detail::ReplaceWindowsFile(target, Io::Utf8Path(target), mode, data.data(), data.size()), "A bare relative output could not be written");
        require(readFile(target) == expected, "A bare relative output has incorrect bytes");
        require(stages(directory).empty(), "A bare relative output leaked temporary files");
        if (directory.has_root_name() && directory.root_name().native().size() == 2) {
            const auto driveRelative = directory.root_name() / (existing ? "drive-old.bin" : "drive-new.bin");
            if (existing) std::ofstream(driveRelative, std::ios::binary) << previous;
            require(Io::Detail::ReplaceWindowsFile(driveRelative, Io::Utf8Path(driveRelative), mode, data.data(), data.size()),
                    "A drive-relative output could not be written");
            require(readFile(driveRelative) == expected, "A drive-relative output has incorrect bytes");
            require(stages(directory).empty(), "A drive-relative output leaked temporary files");
        }
        const auto relative = std::filesystem::path(existing ? "replace.bin" : "create.bin");
        if (existing) {
            std::ofstream(relative, std::ios::binary) << previous;
            std::ofstream(other / relative, std::ios::binary) << previous;
        }
        Io::Detail::WindowsFileOperations operations;
        operations.Flush = changeDirectoryOnFlush;
        require(Io::Detail::ReplaceWindowsFile(relative, Io::Utf8Path(relative), mode, data.data(), data.size(), operations),
                "Changing the current directory interrupted a relative write");
        require(existing ? readFile(other / relative) == previous : !std::filesystem::exists(other / relative),
                "Changing the current directory redirected a relative write");
        require(readFile(directory / relative) == expected, "The original destination has incorrect bytes");
        require(stages(directory).empty(), "Changing the current directory leaked temporary files");
    }
}

void run(const std::filesystem::path& root, const std::ios::openmode mode, const std::string& data, const std::string& expected) {
    using Io::Detail::ReplaceWindowsFile;
    using Io::Detail::WindowsFileOperations;
    const auto setup = [&](const std::string& name) {
        const auto directory = root / name;
        std::filesystem::create_directory(directory);
        probe = {};
        probe.Target = directory / std::filesystem::path(u8"output-\u65e5\u672c.bin");
        std::ofstream(probe.Target, std::ios::binary) << previous;
        return directory;
    };
    const auto write = [&](const WindowsFileOperations& operations) {
        return ReplaceWindowsFile(probe.Target, Io::Utf8Path(probe.Target), mode, data.data(), data.size(), operations);
    };
    {
        const auto directory = setup("private");
        makePrivate(probe.Target);
        const auto original = daclBytes(probe.Target);
        WindowsFileOperations operations;
        operations.Replace = privateReplacement;
        require(write(operations), "A private output could not be replaced");
        require(readFile(probe.Target) == expected && daclBytes(probe.Target) == original, "The replacement changed private output data or permissions");
        require(stages(directory).empty(), "The private output left a stage behind");
    }
    {
        const auto directory = setup("backup-cleanup");
        makePrivate(directory);
        makePrivate(probe.Target, FILE_ALL_ACCESS & ~(DELETE | FILE_DELETE_CHILD));
        require(write({}), "A file deletable through its parent could not be replaced");
        require(readFile(probe.Target) == expected, "Backup cleanup changed the completed bytes");
        require(stages(directory).empty(), "Replacement retained a backup without delete access");
    }
    {
        const auto directory = setup("locked-backup");
        WindowsFileOperations operations;
        operations.Replace = lockBackup;
        std::string message;
        try {
            write(operations);
        } catch (const Domain::RelinkerException& error) {
            message = error.what();
        }
        require(probe.BackupHandle != INVALID_HANDLE_VALUE, "Cannot lock the recovery backup");
        require(CloseHandle(probe.BackupHandle) != 0, "Cannot release the recovery backup");
        require(message.find(Io::Utf8Path(probe.Backup)) != std::string::npos, "A backup cleanup failure did not report its path");
        require(readFile(probe.Target) == expected, "A backup cleanup failure changed the completed output");
        require(readFile(probe.Backup) == previous, "A backup cleanup failure lost the previous output");
        require(stages(directory).size() == 1, "A backup cleanup failure retained unrelated temporary files");
    }
    {
        const auto directory = setup("denied-write");
        makePrivate(probe.Target, FILE_ALL_ACCESS & ~FILE_WRITE_DATA);
        WindowsFileOperations operations;
        operations.Replace = observeReplace;
        failure([&] { write(operations); });
        require(probe.Replaces == 0, "Replacement bypassed the destination write permission");
        require(readFile(probe.Target) == previous, "Replacement changed an output without write permission");
        require(stages(directory).empty(), "A denied output left a stage behind");
    }
    {
        const auto directory = setup("short");
        WindowsFileOperations operations;
        operations.Write = shortWrite;
        operations.Replace = observeReplace;
        require(write(operations), "Short writes did not produce an output");
        require(probe.Writes > 1 && probe.Bytes == expected.size() && probe.Replaces == 1, "Short-write progress was lost");
        require(readFile(probe.Target) == expected, "Short writes changed the completed bytes");
        require(stages(directory).empty(), "Successful short writes leaked a stage");
    }
    for (const auto& name : {"zero", "partial", "flush", "close"}) {
        const auto directory = setup(name);
        WindowsFileOperations operations;
        operations.Replace = observeReplace;
        if (name == std::string("zero")) operations.Write = zeroWrite;
        if (name == std::string("partial")) operations.Write = partialWrite;
        if (name == std::string("flush")) operations.Flush = failFlush;
        if (name == std::string("close")) operations.Close = failClose;
        const auto error = failure([&] { write(operations); });
        require(error == "Failed to write file: " + Io::Utf8Path(probe.Target), "A staged write failure has the wrong diagnostic");
        require(readFile(probe.Target) == previous, "A staged write failure changed the original output");
        require(probe.Replaces == 0, "An incomplete stage reached replacement");
        require(stages(directory).empty(), "A staged write failure leaked its temporary output");
        if (name == std::string("partial")) require(probe.Bytes == 2 && probe.Writes == 2, "The partial-write probe did not write before failing");
    }
    for (const auto& name : {"replace1176", "restore1177", "retained1177"}) {
        const auto directory = setup(name);
        WindowsFileOperations operations;
        operations.Replace = name == std::string("replace1176") ? failReplacement : moveOriginalThenFail;
        if (name == std::string("retained1177")) operations.Move = failRecovery;
        const auto error = failure([&] { write(operations); });
        require(probe.Replaces == 1, "The replacement-failure probe was not reached");
        require(!std::filesystem::exists(probe.Replacement), "Replacement failure retained the incomplete new output");
        if (name == std::string("retained1177")) {
            require(probe.Moves == 1, "The recovery-failure probe was not reached");
            require(!std::filesystem::exists(probe.Target), "The recovery-failure fixture did not move the old output");
            require(readFile(probe.Backup) == previous, "Failed recovery deleted the old output backup");
            require(error.find(Io::Utf8Path(probe.Backup)) != std::string::npos, "Failed recovery did not report the backup path");
            require(stages(directory).size() == 1, "Failed recovery did not keep its backup directory");
        } else {
            require(error == "Cannot open output file: " + Io::Utf8Path(probe.Target), "Replacement failure has the wrong diagnostic");
            require(readFile(probe.Target) == previous, "Replacement failure did not restore the original output");
            require(stages(directory).empty(), "A recoverable replacement failure leaked a stage");
        }
    }
    for (const bool existing : {false, true}) {
        const auto directory = setup(existing ? "reuse-replaced" : "reuse-moved");
        if (!existing) std::filesystem::remove(probe.Target);
        WindowsFileOperations operations;
        operations.Move = reuseMovedPath;
        operations.Replace = reuseReplacedPath;
        require(write(operations), "The staged file could not be promoted");
        require(readFile(probe.Target) == expected, "Promotion changed the completed bytes");
        require(readFile(probe.Replacement) == "another writer", "Cleanup deleted the reused staging name");
        std::filesystem::remove(probe.Replacement);
        require(stages(directory).empty(), "Successful promotion leaked a stage");
    }
    {
        const auto directory = setup("race");
        std::filesystem::remove(probe.Target);
        WindowsFileOperations operations;
        operations.Move = competingOutput;
        const auto error = failure([&] { write(operations); });
        require(error == "Cannot open output file: " + Io::Utf8Path(probe.Target), "A competing output has the wrong diagnostic");
        require(probe.Moves == 1 && readFile(probe.Target) == "competing output", "A newly created output overwrote a competing file");
        require(stages(directory).empty(), "A competing output leaked a stage");
    }
}

}

int main(int argc, char** argv) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("anyps5-windows-output-failures-" + std::to_string(GetCurrentProcessId()) + "-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        require(argc == 2, "Expected binary or text");
        std::filesystem::create_directory(directory);
        const std::string mode(argv[1]);
        const std::string data("first\n\0last\n", 12);
        if (mode == "binary") {
            run(directory, std::ios::binary, data, data);
            runLongPaths(directory, std::ios::binary, data, data);
            runCurrentDirectory(directory, std::ios::binary, data, data);
        } else if (mode == "text") {
            const std::string expected("first\r\n\0last\r\n", 14);
            run(directory, std::ios::out, data, expected);
            runLongPaths(directory, std::ios::out, data, expected);
            runCurrentDirectory(directory, std::ios::out, data, expected);
        }
        else throw std::runtime_error("Expected binary or text");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
        return 1;
    }
    std::filesystem::remove_all(directory);
    std::cout << "Windows output failure and path cases passed\n";
    return 0;
}
