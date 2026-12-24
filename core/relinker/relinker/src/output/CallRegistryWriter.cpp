#include <relinker/output/CallRegistryWriter.hpp>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace Relinker {

static void AppendJsonString(std::string& out, std::string_view s, std::string_view context) {
    out.push_back('"');
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            if (c == '"') out += "\\\"";
            else if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else if (c < 0x20) {
                constexpr char digits[] = "0123456789abcdef";
                out += "\\u00";
                out.push_back(digits[c >> 4]);
                out.push_back(digits[c & 0x0f]);
            } else out.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        unsigned count;
        std::uint32_t codepoint;
        std::uint32_t minimum;
        if (c >= 0xC2 && c <= 0xDF) {
            count = 1;
            codepoint = c & 0x1F;
            minimum = 0x80;
        } else if (c >= 0xE0 && c <= 0xEF) {
            count = 2;
            codepoint = c & 0x0F;
            minimum = 0x800;
        } else if (c >= 0xF0 && c <= 0xF4) {
            count = 3;
            codepoint = c & 0x07;
            minimum = 0x10000;
        } else {
            throw RelinkerException("Invalid UTF-8 lead byte in " + std::string(context));
        }
        if (count > s.size() - (i + 1)) {
            throw RelinkerException("Truncated UTF-8 sequence in " + std::string(context));
        }
        for (unsigned index = 0; index < count; ++index) {
            const auto byte = static_cast<unsigned char>(s[i + 1 + index]);
            if ((byte & 0xC0) != 0x80) {
                throw RelinkerException("Invalid UTF-8 continuation byte in " + std::string(context));
            }
            codepoint = (codepoint << 6) | (byte & 0x3F);
        }
        if (codepoint < minimum || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
            throw RelinkerException("Invalid UTF-8 codepoint in " + std::string(context));
        }
        out.push_back(static_cast<char>(c));
        out.append(s, i + 1, count);
        i += count + 1;
    }
    out.push_back('"');
}

std::string EncodeJsonString(std::string_view s, std::string_view context) {
    std::string out;
    out.reserve(s.size() + 2);
    AppendJsonString(out, s, context);
    return out;
}

static void _appendJsonString(std::string& out, std::string_view value) {
    AppendJsonString(out, value, "call registry string");
}

static void _appendHexOffset(std::string& out, FileByteOffset v) {
    out += "\"0x";
    if (v == 0) {
        out += "0\"";
        return;
    }
    constexpr char digits[] = "0123456789ABCDEF";
    char buf[16];
    std::size_t pos = sizeof(buf);
    while (v != 0) {
        buf[--pos] = digits[v & 0xF];
        v >>= 4;
    }
    out.append(buf + pos, sizeof(buf) - pos);
    out.push_back('"');
}

std::string CallRegistryWriter::WriteCallRegistry(const std::vector<CallRegistryEntry>& entries) {
    std::size_t totalCallSites = 0;
    for (const auto& e : entries)
        totalCallSites += e.CallSites.size();
    std::string out;
    out.reserve(4 + entries.size() * 256 + totalCallSites * 16);
    out += "[\n";

    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        out += "  {\n    \"nid\": ";
        _appendJsonString(out, e.Nid);
        out += ",\n    \"library\": ";
        _appendJsonString(out, e.Library);
        out += ",\n    \"relocationType\": ";
        _appendJsonString(out, e.RelocationTypeString);
        if (!e.LinuxLookup.empty()) {
            out += ",\n    \"linuxLookup\": ";
            _appendJsonString(out, e.LinuxLookup);
        }
        out += ",\n    \"relocationOffset\": ";
        _appendHexOffset(out, e.RelocationOffset);
        out += ",\n    \"targetSection\": ";
        _appendJsonString(out, e.TargetSection);
        out += ",\n    \"targetOffset\": ";
        _appendHexOffset(out, e.TargetOffset);
        out += ",\n    \"callSites\": [";

        for (std::size_t j = 0; j < e.CallSites.size(); ++j) {
            if (j > 0) out += ", ";
            _appendHexOffset(out, e.CallSites[j]);
        }

        out += "],\n    \"callSitesResolved\": ";
        out += (e.CallSitesResolved ? "true" : "false");
        out += ",\n    \"weak\": ";
        out += (e.Weak ? "true" : "false");
        if (!e.GuestLibcFallback.empty()) {
            out += ",\n    \"guestLibcFallback\": ";
            _appendJsonString(out, e.GuestLibcFallback);
        }
        out += "\n  }";
        if (i + 1 < entries.size()) out.push_back(',');
        out.push_back('\n');
    }

    out += "]\n";
    return out;
}

std::string CallRegistryWriter::WriteModuleImports(const std::vector<CallRegistryEntry>& entries) {
    std::string out;
    out.reserve(4 + entries.size() * 128);
    out += "[\n";

    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        out += "  {\n    \"nid\": ";
        _appendJsonString(out, e.Nid);
        out += ",\n    \"library\": ";
        _appendJsonString(out, e.Library);
        out += ",\n    \"targetOffset\": ";
        _appendHexOffset(out, e.TargetOffset);
        if (e.Weak) out += ",\n    \"weak\": true";
        if (!e.GuestLibcFallback.empty()) {
            out += ",\n    \"guestLibcFallback\": ";
            _appendJsonString(out, e.GuestLibcFallback);
        }
        out += "\n  }";
        if (i + 1 < entries.size()) out.push_back(',');
        out.push_back('\n');
    }

    out += "]\n";
    return out;
}

std::string CallRegistryWriter::WriteHookTable(const std::vector<CallRegistryEntry>& entries) {
    struct Hook {
        std::vector<FileByteOffset> targetOffsets;
        std::set<FileByteOffset> callSites;
        bool callSitesResolved = true;
        bool weak = false;
    };
    std::map<std::pair<std::string, std::string>, Hook> hooks;
    for (const auto& e : entries) {
        Hook& hook = hooks[{e.Nid, e.Library}];
        hook.targetOffsets.push_back(e.TargetOffset);
        hook.callSites.insert(e.CallSites.begin(), e.CallSites.end());
        hook.callSitesResolved = hook.callSitesResolved && e.CallSitesResolved;
        hook.weak = hook.weak || e.Weak;
    }

    std::string out;
    out += "[\n";
    std::size_t index = 0;
    for (const auto& [key, hook] : hooks) {
        out += "  {\n";
        out += "    \"hook\": ";
        out += std::to_string(index);
        out += ",\n    \"nid\": ";
        _appendJsonString(out, key.first);
        out += ",\n    \"library\": ";
        _appendJsonString(out, key.second);
        out += ",\n    \"targetOffsets\": [";
        for (std::size_t j = 0; j < hook.targetOffsets.size(); ++j) {
            if (j > 0) out += ", ";
            _appendHexOffset(out, hook.targetOffsets[j]);
        }
        out += "],\n    \"callSites\": [";
        bool first = true;
        for (const FileByteOffset site : hook.callSites) {
            if (!first) out += ", ";
            _appendHexOffset(out, site);
            first = false;
        }
        out += "],\n    \"callSitesResolved\": ";
        out += hook.callSitesResolved ? "true" : "false";
        out += ",\n    \"weak\": ";
        out += hook.weak ? "true" : "false";
        out += "\n  }";
        ++index;
        if (index < hooks.size()) out += ",";
        out += "\n";
    }
    out += "]\n";
    return out;
}

std::string CallRegistryWriter::WriteNeededLibraries(const std::vector<std::string>& libraries) {
    std::string out;
    out.reserve(4 + libraries.size() * 32);
    out += "[\n";
    for (std::size_t index = 0; index < libraries.size(); ++index) {
        out += "  ";
        _appendJsonString(out, libraries[index]);
        if (index + 1 < libraries.size()) out.push_back(',');
        out.push_back('\n');
    }
    out += "]\n";
    return out;
}

}
