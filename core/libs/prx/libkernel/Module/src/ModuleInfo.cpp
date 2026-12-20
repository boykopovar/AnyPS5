#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PageZeroAlias.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Module/EhFrame.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <filesystem>
#else
#include <dlfcn.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include "prx/libc/include/specifics/linux/ElfTypes.hpp"
#else
#include <link.h>
#endif
#include <mutex>
#include <unistd.h>
#include <unordered_map>
#endif

extern "C" std::int32_t ModuleIdForImage_nid_no_patch(const void* native);

extern "C" bool ModuleHandleNamesImage_nid_no_patch(std::int32_t handle, const void* native);

namespace {

constexpr char Caller[] = "sceKernelGetModuleInfoFromAddr";
constexpr char GuestModuleSuffix[] = ".guest.prx";
constexpr std::uint64_t TerminatorSize = 4;
constexpr std::int32_t ProtRead = 1;
constexpr std::int32_t ProtWrite = 2;
constexpr std::int32_t ProtExecute = 4;

template<typename TInfo>
constexpr bool Extended = std::is_same_v<TInfo, ModuleInfoEx>;

std::uint32_t ToU32(std::uint64_t value, const char* field) {
    if (value > std::numeric_limits<std::uint32_t>::max())
        throw std::runtime_error(std::string("module info: ") + field + " exceeds 32 bits");
    return static_cast<std::uint32_t>(value);
}

std::string ModuleName(std::string fileName) {
    if (fileName.size() > sizeof(GuestModuleSuffix) - 1 && fileName.ends_with(GuestModuleSuffix))
        fileName.resize(fileName.size() - (sizeof(GuestModuleSuffix) - 1));
    return fileName;
}

template<typename TInfo>
void SetName(TInfo& info, const std::string& name) {
    if (name.size() >= sizeof(info.name))
        throw std::runtime_error("module info: module name too long: " + name);
    std::memcpy(info.name, name.c_str(), name.size() + 1);
}

struct GuestImage {
    const void* native;
    std::uintptr_t address;
};

std::uint64_t PageSpan(std::uint64_t address, std::uint64_t size) {
    constexpr std::uint64_t pageMask = PS5_PAGE_SIZE - 1;
    return ((address + size + pageMask) & ~pageMask) - (address & ~pageMask);
}

#if defined(__APPLE__)
struct MachImage {
    const mach_header_64* header;
    std::uintptr_t slide;
    const char* path;
};

std::vector<MachImage> MachImages() {
    std::vector<MachImage> images;
    const auto count = _dyld_image_count();
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto* header = reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(index));
        if (header == nullptr || header->magic != MH_MAGIC_64) continue;
        const MachImage image{header, static_cast<std::uintptr_t>(_dyld_get_image_vmaddr_slide(index)), _dyld_get_image_name(index)};
        if (header->filetype == MH_EXECUTE) images.insert(images.begin(), image);
        else images.push_back(image);
    }
    return images;
}

template<typename TVisit>
void ForEachSegment(const MachImage& image, TVisit&& visit) {
    const auto* command = reinterpret_cast<const load_command*>(image.header + 1);
    for (std::uint32_t i = 0; i < image.header->ncmds; ++i) {
        if (command->cmd == LC_SEGMENT_64) visit(*reinterpret_cast<const segment_command_64*>(command));
        command = reinterpret_cast<const load_command*>(reinterpret_cast<const std::uint8_t*>(command) + command->cmdsize);
    }
}

bool GuestSegment(const segment_command_64& segment) {
    return std::strncmp(segment.segname, "__ELF", 5) == 0;
}

bool Relinked(const MachImage& image) {
    bool relinked = false;
    ForEachSegment(image, [&](const segment_command_64& segment) { relinked = relinked || GuestSegment(segment); });
    return relinked;
}

bool Reported(const segment_command_64& segment, bool relinked) {
    if (segment.vmsize == 0 || (segment.initprot & (VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE)) == 0) return false;
    return relinked ? GuestSegment(segment) : std::strncmp(segment.segname, SEG_LINKEDIT, sizeof(segment.segname)) != 0;
}

std::int32_t Protection(const segment_command_64& segment) {
    return ((segment.initprot & VM_PROT_READ) ? ProtRead : 0) | ((segment.initprot & VM_PROT_WRITE) ? ProtWrite : 0) |
        ((segment.initprot & VM_PROT_EXECUTE) ? ProtExecute : 0);
}

std::string_view ImagePath(const MachImage& image) {
    return image.path ? image.path : "";
}

std::string ImageName(const MachImage& image) {
    const std::string path(ImagePath(image));
    return ModuleName(path.substr(path.find_last_of('/') + 1));
}

void* ImageHandle(const MachImage& image) {
    void* handle = ::dlopen(image.header->filetype == MH_EXECUTE ? nullptr : image.path, RTLD_LAZY | RTLD_NOLOAD);
    if (!handle) throw std::runtime_error("module info: cannot open a loaded image");
    ::dlclose(handle);
    return handle;
}

const MachImage* ImageContaining(const std::vector<MachImage>& images, std::uintptr_t address) {
    for (const auto& image : images) {
        bool found = false;
        ForEachSegment(image, [&](const segment_command_64& segment) {
            const auto start = image.slide + segment.vmaddr;
            if (segment.vmsize != 0 && std::strncmp(segment.segname, SEG_PAGEZERO, sizeof(segment.segname)) != 0 &&
                address >= start && address - start < segment.vmsize)
                found = true;
        });
        if (found) return &image;
    }
    return nullptr;
}

template<typename TInfo>
bool Fill(std::uintptr_t address, TInfo& info) {
    const auto images = MachImages();
    const auto* image = ImageContaining(images, address);
    if (!image) return false;
    SetName(info, ImageName(*image));
    const bool relinked = Relinked(*image);
    ForEachSegment(*image, [&](const segment_command_64& command) {
        if (!Reported(command, relinked) || info.segment_count >= std::size(info.segments)) return;
        auto& segment = info.segments[info.segment_count++];
        segment.address = image->slide + command.vmaddr;
        segment.size = ToU32(command.vmsize, "segment size");
        segment.prot = Protection(command);
    });
    if constexpr (Extended<TInfo>) {
        info.id = ModuleIdForImage_nid_no_patch(ImageHandle(*image));
        info.ref_count = 1;
        unsigned long size = 0;
        if (const auto* frames = getsectiondata(image->header, SEG_TEXT, "__eh_frame", &size); frames && size != 0) {
            info.eh_frame_addr = reinterpret_cast<std::uintptr_t>(frames);
            info.eh_frame_size = ToU32(size, "eh_frame size");
        }
        if (const auto* meta = getsectiondata(image->header, "__APS5DATA", "__meta", &size); meta && size >= 0x60) {
            std::uint64_t version = 0, loadBias = 0, count = 0;
            std::memcpy(&version, meta, sizeof(version));
            std::memcpy(&loadBias, meta + 0x08, sizeof(loadBias));
            std::memcpy(&count, meta + 0x58, sizeof(count));
            if (version == 2 && count <= (size - 0x60) / sizeof(Elf64_Phdr)) {
                for (std::uint64_t index = 0; index < count; ++index) {
                    Elf64_Phdr header;
                    std::memcpy(&header, meta + 0x60 + index * sizeof(header), sizeof(header));
                    if (header.p_type != PT_GNU_EH_FRAME) continue;
                    info.eh_frame_hdr_addr = loadBias + header.p_vaddr;
                    info.eh_frame_hdr_size = ToU32(header.p_memsz, "eh_frame_hdr size");
                    break;
                }
            }
        }
    }
    return true;
}

std::vector<GuestImage> GuestImages() {
    std::vector<GuestImage> images;
    for (const auto& image : MachImages()) {
        if (image.header->filetype != MH_EXECUTE && !ImagePath(image).ends_with(".prx")) continue;
        images.push_back({ImageHandle(image), reinterpret_cast<std::uintptr_t>(image.header)});
    }
    return images;
}

std::uint64_t GuestSegmentBytes() {
    constexpr auto allAccess = VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE;
    std::uint64_t bytes = 0;
    for (const auto& image : MachImages()) {
        if (image.header->filetype != MH_EXECUTE && !ImagePath(image).ends_with(GuestModuleSuffix)) continue;
        const bool relinked = Relinked(image);
        ForEachSegment(image, [&](const segment_command_64& segment) {
            const bool header = std::strncmp(segment.segname, SEG_TEXT, sizeof(segment.segname)) == 0;
            if (Reported(segment, relinked) && (relinked || !header) && (segment.initprot & allAccess) != allAccess)
                bytes += PageSpan(segment.vmaddr, segment.vmsize);
        });
    }
    return bytes;
}

bool SystemImage(const GuestImage& image) {
    const auto* header = reinterpret_cast<const mach_header_64*>(image.address);
    if (header->filetype == MH_EXECUTE) return false;
    Dl_info symbol{};
    if (!::dladdr(header, &symbol) || symbol.dli_fname == nullptr) return true;
    return !std::string_view(symbol.dli_fname).ends_with(GuestModuleSuffix);
}
#elif !defined(_WIN32)
template<typename TInfo>
struct ImageSearch {
    std::uintptr_t address;
    TInfo* info;
    bool found;
};

bool Contains(const dl_phdr_info& image, std::uintptr_t begin, std::uint64_t size) {
    for (std::uint16_t i = 0; i < image.dlpi_phnum; ++i) {
        const auto& header = image.dlpi_phdr[i];
        if (header.p_type != PT_LOAD) continue;
        const std::uintptr_t start = image.dlpi_addr + header.p_vaddr;
        if (begin >= start && begin - start <= header.p_memsz && size <= header.p_memsz - (begin - start)) return true;
    }
    return false;
}

struct FrameTableCache {
    std::mutex mutex;
    unsigned long long unloads = 0;
    std::unordered_map<std::uintptr_t, EhFrame::Tables> tables;
};

EhFrame::Tables FrameTables(const dl_phdr_info& image, std::uintptr_t header) {
    static auto& cache = *new FrameTableCache();
    std::lock_guard lock(cache.mutex);
    if (cache.unloads != image.dlpi_subs) {
        cache.tables.clear();
        cache.unloads = image.dlpi_subs;
    }
    if (const auto found = cache.tables.find(header); found != cache.tables.end()) return found->second;
    const auto contains = [&](std::uintptr_t begin, std::uint64_t size) { return Contains(image, begin, size); };
    return cache.tables.emplace(header, EhFrame::ReadTables(contains, header, Caller)).first->second;
}

std::string ImageName(const dl_phdr_info& image) {
    std::string path = image.dlpi_name ? image.dlpi_name : "";
    if (path.empty()) {
        char executable[4096];
        const auto length = ::readlink("/proc/self/exe", executable, sizeof(executable) - 1);
        if (length < 0) throw std::runtime_error("sceKernelGetModuleInfoFromAddr: cannot resolve the executable path");
        path.assign(executable, static_cast<std::size_t>(length));
    }
    return ModuleName(path.substr(path.find_last_of('/') + 1));
}

template<typename TInfo>
void Fill(const dl_phdr_info& image, TInfo& info) {
    SetName(info, ImageName(image));
    if constexpr (Extended<TInfo>) info.tls_index = ToU32(image.dlpi_tls_modid, "TLS module index");
    for (std::uint16_t i = 0; i < image.dlpi_phnum; ++i) {
        const auto& header = image.dlpi_phdr[i];
        const std::uintptr_t address = image.dlpi_addr + header.p_vaddr;
        if (header.p_type == PT_LOAD && !IsPageZeroAlias(image, header) && info.segment_count < std::size(info.segments)) {
            auto& segment = info.segments[info.segment_count++];
            segment.address = address;
            segment.size = ToU32(header.p_memsz, "segment size");
            segment.prot = ((header.p_flags & PF_R) ? ProtRead : 0) | ((header.p_flags & PF_W) ? ProtWrite : 0) | ((header.p_flags & PF_X) ? ProtExecute : 0);
        } else if constexpr (Extended<TInfo>) {
            if (header.p_type == PT_TLS) {
                info.tls_init_addr = address;
                info.tls_init_size = ToU32(header.p_filesz, "TLS image size");
                info.tls_size = ToU32(header.p_memsz, "TLS size");
                info.tls_align = ToU32(header.p_align, "TLS alignment");
            } else if (header.p_type == PT_GNU_EH_FRAME) {
                const auto tables = FrameTables(image, address);
                info.eh_frame_hdr_addr = address;
                info.eh_frame_hdr_size = ToU32(header.p_memsz, "eh_frame_hdr size");
                info.eh_frame_addr = tables.frames;
                info.eh_frame_size = ToU32(tables.framesSize + TerminatorSize, "eh_frame size");
            } else if (header.p_type == PT_DYNAMIC) {
                for (const auto* entry = reinterpret_cast<const ElfW(Dyn)*>(address); entry->d_tag != DT_NULL; ++entry) {
                    if (entry->d_tag == DT_INIT) info.init_proc_addr = image.dlpi_addr + entry->d_un.d_ptr;
                    else if (entry->d_tag == DT_FINI) info.fini_proc_addr = image.dlpi_addr + entry->d_un.d_ptr;
                }
            }
        }
    }
    if constexpr (Extended<TInfo>) info.ref_count = 1;
}

template<typename TInfo>
int FindImage(dl_phdr_info* image, std::size_t, void* data) {
    auto& search = *static_cast<ImageSearch<TInfo>*>(data);
    if (!Contains(*image, search.address, 1)) return 0;
    Fill(*image, *search.info);
    search.found = true;
    return 1;
}

int CollectGuestImage(dl_phdr_info* image, std::size_t, void* data) {
    const std::string_view name = image->dlpi_name ? image->dlpi_name : "";
    if (!name.empty() && !name.ends_with(".prx")) return 0;
    for (std::uint16_t i = 0; i < image->dlpi_phnum; ++i) {
        const auto& header = image->dlpi_phdr[i];
        if (header.p_type != PT_LOAD || IsPageZeroAlias(*image, header)) continue;
        static_cast<std::vector<std::uintptr_t>*>(data)->push_back(image->dlpi_addr + header.p_vaddr);
        return 0;
    }
    return 0;
}

std::vector<GuestImage> GuestImages() {
    std::vector<std::uintptr_t> addresses;
    dl_iterate_phdr(CollectGuestImage, &addresses);
    std::vector<GuestImage> images;
    for (const auto address : addresses) {
        Dl_info symbol{};
        link_map* native = nullptr;
        if (!dladdr1(reinterpret_cast<const void*>(address), &symbol, reinterpret_cast<void**>(&native), RTLD_DL_LINKMAP) || !native)
            throw std::runtime_error("sceKernelGetModuleList: no link map for a loaded image");
        images.push_back({native, address});
    }
    return images;
}

int AddGuestSegmentBytes(dl_phdr_info* image, std::size_t, void* data) {
    const std::string_view name = image->dlpi_name ? image->dlpi_name : "";
    if (!name.empty() && !name.ends_with(GuestModuleSuffix)) return 0;
    constexpr auto allAccess = PF_R | PF_W | PF_X;
    for (std::uint16_t i = 0; i < image->dlpi_phnum; ++i) {
        const auto& header = image->dlpi_phdr[i];
        if (header.p_type != PT_LOAD || header.p_offset == 0 || IsPageZeroAlias(*image, header) || (header.p_flags & allAccess) == allAccess) continue;
        *static_cast<std::uint64_t*>(data) += PageSpan(header.p_vaddr, header.p_memsz);
    }
    return 0;
}

std::uint64_t GuestSegmentBytes() {
    std::uint64_t bytes = 0;
    dl_iterate_phdr(AddGuestSegmentBytes, &bytes);
    return bytes;
}

bool SystemImage(const GuestImage& image) {
    const auto* name = static_cast<const link_map*>(image.native)->l_name;
    const std::string_view path = name ? name : "";
    return !path.empty() && !path.ends_with(GuestModuleSuffix);
}
#else
bool SectionNamed(const IMAGE_SECTION_HEADER& section, const char* name) {
    return std::strncmp(reinterpret_cast<const char*>(section.Name), name, IMAGE_SIZEOF_SHORT_NAME) == 0;
}

std::int32_t SectionProtection(const IMAGE_SECTION_HEADER& section) {
    const auto characteristics = section.Characteristics;
    return ((characteristics & IMAGE_SCN_MEM_READ) ? ProtRead : 0) | ((characteristics & IMAGE_SCN_MEM_WRITE) ? ProtWrite : 0) | ((characteristics & IMAGE_SCN_MEM_EXECUTE) ? ProtExecute : 0);
}

std::wstring ModulePath(HMODULE module) {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const auto length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) throw std::runtime_error("module info: GetModuleFileNameW failed with error " + std::to_string(GetLastError()));
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

std::string ImageName(HMODULE module) {
    const auto path = ModulePath(module);
    const auto fileName = std::filesystem::path(path).filename().u8string();
    return ModuleName(std::string(fileName.begin(), fileName.end()));
}

template<typename TInfo>
bool Fill(std::uintptr_t address, TInfo& info) {
    MEMORY_BASIC_INFORMATION memory{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(address), &memory, sizeof(memory)) != sizeof(memory) || memory.Type != MEM_IMAGE) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    SetName(info, ImageName(reinterpret_cast<HMODULE>(base)));
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    const auto sectionCount = nt->FileHeader.NumberOfSections;
    bool relinked = false;
    for (unsigned i = 0; i < sectionCount; ++i) relinked = relinked || SectionNamed(sections[i], ".elf0");
    EhFrame::Tables tables;
    const bool hasEhmeta = EhFrame::ReadEhmeta(base, *nt, Caller, tables);
    if constexpr (Extended<TInfo>) {
        if (hasEhmeta) {
            info.eh_frame_hdr_addr = tables.header;
            info.eh_frame_hdr_size = ToU32(tables.headerSize, "eh_frame_hdr size");
            info.eh_frame_addr = tables.frames;
            info.eh_frame_size = ToU32(tables.framesSize + TerminatorSize, "eh_frame size");
        }
    }
    for (unsigned i = 0; i < sectionCount; ++i) {
        const auto& section = sections[i];
        const auto start = base + section.VirtualAddress;
        if (SectionNamed(section, ".ehmeta")) continue;
        if (SectionNamed(section, ".ehfram") && !hasEhmeta) {
            if constexpr (Extended<TInfo>) {
                const std::uint64_t imageSize = nt->OptionalHeader.SizeOfImage;
                const auto contains = [&](std::uintptr_t begin, std::uint64_t size) { return begin >= base && begin - base <= imageSize && size <= imageSize - (begin - base); };
                info.eh_frame_addr = start;
                info.eh_frame_size = ToU32(EhFrame::FramesSize(contains, start, Caller) + TerminatorSize, "eh_frame size");
            }
            continue;
        }
        if (relinked && std::strncmp(reinterpret_cast<const char*>(section.Name), ".elf", 4) != 0) continue;
        const auto prot = SectionProtection(section);
        if (prot == 0 || info.segment_count >= std::size(info.segments)) continue;
        auto& segment = info.segments[info.segment_count++];
        segment.address = start;
        segment.size = ToU32(section.Misc.VirtualSize, "segment size");
        segment.prot = prot;
    }
    if constexpr (Extended<TInfo>) {
        info.id = ModuleIdForImage_nid_no_patch(reinterpret_cast<const void*>(base));
        info.ref_count = 1;
    }
    return true;
}

std::vector<GuestImage> GuestImages() {
    const HANDLE process = GetCurrentProcess();
    std::vector<HMODULE> modules(64);
    for (;;) {
        DWORD needed = 0;
        const auto size = static_cast<DWORD>(modules.size() * sizeof(HMODULE));
        if (!EnumProcessModules(process, modules.data(), size, &needed))
            throw std::runtime_error("sceKernelGetModuleList: EnumProcessModules failed with error " + std::to_string(GetLastError()));
        modules.resize(needed / sizeof(HMODULE));
        if (needed <= size) break;
    }
    const HMODULE executable = GetModuleHandleW(nullptr);
    constexpr std::wstring_view suffix = L".prx";
    std::vector<GuestImage> images;
    for (const auto module : modules) {
        if (module != executable) {
            const auto path = ModulePath(module);
            if (path.size() < suffix.size() || CompareStringOrdinal(path.data() + path.size() - suffix.size(), static_cast<int>(suffix.size()), suffix.data(), static_cast<int>(suffix.size()), TRUE) != CSTR_EQUAL)
                continue;
        }
        images.push_back({module, reinterpret_cast<std::uintptr_t>(module)});
    }
    return images;
}

std::uint64_t ImageSegmentBytes(std::uintptr_t base) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    const auto sectionCount = nt->FileHeader.NumberOfSections;
    bool relinked = false;
    for (unsigned i = 0; i < sectionCount; ++i) relinked = relinked || SectionNamed(sections[i], ".elf0");
    std::uint64_t bytes = 0;
    for (unsigned i = 0; i < sectionCount; ++i) {
        const auto& section = sections[i];
        if (SectionProtection(section) == 0 || (relinked && std::strncmp(reinterpret_cast<const char*>(section.Name), ".elf", 4) != 0)) continue;
        bytes += PageSpan(section.VirtualAddress, section.Misc.VirtualSize);
    }
    return bytes;
}

std::uint64_t GuestSegmentBytes() {
    const auto executable = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    constexpr std::wstring_view suffix = L".guest.prx";
    std::uint64_t bytes = 0;
    for (const auto& image : GuestImages()) {
        if (image.address != executable) {
            const auto path = ModulePath(reinterpret_cast<HMODULE>(image.address));
            if (path.size() < suffix.size() || CompareStringOrdinal(path.data() + path.size() - suffix.size(), static_cast<int>(suffix.size()), suffix.data(), static_cast<int>(suffix.size()), TRUE) != CSTR_EQUAL)
                continue;
        }
        bytes += ImageSegmentBytes(image.address);
    }
    return bytes;
}

bool SystemImage(const GuestImage& image) {
    if (image.address == reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))) return false;
    constexpr std::wstring_view suffix = L".guest.prx";
    const auto path = ModulePath(reinterpret_cast<HMODULE>(image.address));
    return path.size() < suffix.size() || CompareStringOrdinal(path.data() + path.size() - suffix.size(), static_cast<int>(suffix.size()), suffix.data(), static_cast<int>(suffix.size()), TRUE) != CSTR_EQUAL;
}
#endif

template<typename TInfo>
int FillModuleInfo(KernelModule handle, TInfo* info, bool titleOnly) {
    if (!info) return SCE_KERNEL_ERROR_EFAULT;
    std::uint64_t size = 0;
    if (!GuestCopyIn_nid_no_patch(&size, &info->st_size, sizeof(size))) return SCE_KERNEL_ERROR_EFAULT;
    if (size != sizeof(TInfo)) return SCE_KERNEL_ERROR_EINVAL;
    for (const auto& image : GuestImages()) {
        if (!ModuleHandleNamesImage_nid_no_patch(handle, image.native)) continue;
        if (titleOnly && SystemImage(image)) return SCE_KERNEL_ERROR_EPERM;
        TInfo result{};
        result.st_size = sizeof(TInfo);
#if defined(_WIN32) || defined(__APPLE__)
        if (!Fill(image.address, result)) return SCE_KERNEL_ERROR_ESRCH;
        if constexpr (std::is_same_v<TInfo, ModuleInfoEx>) result.id = handle;
#else
        ImageSearch<TInfo> search{image.address, &result, false};
        dl_iterate_phdr(FindImage<TInfo>, &search);
        if (!search.found) return SCE_KERNEL_ERROR_ESRCH;
        if constexpr (std::is_same_v<TInfo, ModuleInfoEx>) result.id = handle;
#endif
        if (!GuestCopyOut_nid_no_patch(info, &result, sizeof(result))) return SCE_KERNEL_ERROR_EFAULT;
        return 0;
    }
    return SCE_KERNEL_ERROR_ESRCH;
}

int FillModuleList(KernelModule* handles, std::size_t count, std::size_t* actual, bool titleOnly) {
    if (!handles) return SCE_KERNEL_ERROR_EFAULT;
    auto images = GuestImages();
    if (titleOnly) std::erase_if(images, SystemImage);
    std::vector<KernelModule> localHandles;
    const std::size_t copyCount = std::min(images.size(), count);
    localHandles.reserve(copyCount);
    for (std::size_t i = 0; i < copyCount; ++i) localHandles.push_back(ModuleIdForImage_nid_no_patch(images[i].native));
    if (copyCount > 0 && !GuestCopyOut_nid_no_patch(handles, localHandles.data(), copyCount * sizeof(KernelModule))) return SCE_KERNEL_ERROR_EFAULT;
    if (images.size() > count) return SCE_KERNEL_ERROR_ENOMEM;
    if (!actual) return SCE_KERNEL_ERROR_EFAULT;
    const std::size_t actualSize = images.size();
    if (!GuestCopyOut_nid_no_patch(actual, &actualSize, sizeof(actualSize))) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

}

extern "C" {

int APS5_VABI sceKernelGetModuleInfoFromAddr(std::uint64_t address, int flags, ModuleInfoEx* info) {
    if (flags != 1 && flags != 2) {
        if (!info) throw std::invalid_argument("sceKernelGetModuleInfoFromAddr: null info with flags " + std::to_string(flags));
        ModuleInfoEx empty{};
        if (!GuestCopyOut_nid_no_patch(info, &empty, sizeof(empty))) return SCE_KERNEL_ERROR_EFAULT;
        return SCE_KERNEL_ERROR_EINVAL;
    }
    if (!info) return SCE_KERNEL_ERROR_EFAULT;
    ModuleInfoEx result{};
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION memory{};
    const bool found = Fill(static_cast<std::uintptr_t>(address), result) &&
        VirtualQuery(reinterpret_cast<LPCVOID>(address), &memory, sizeof(memory)) == sizeof(memory);
    const GuestImage image{nullptr, found ? reinterpret_cast<std::uintptr_t>(memory.AllocationBase) : 0};
#elif defined(__APPLE__)
    Dl_info symbol{};
    const bool found = Fill(static_cast<std::uintptr_t>(address), result) &&
        ::dladdr(reinterpret_cast<const void*>(address), &symbol) != 0 && symbol.dli_fbase != nullptr;
    const GuestImage image{nullptr, found ? reinterpret_cast<std::uintptr_t>(symbol.dli_fbase) : 0};
#else
    Dl_info symbol{};
    link_map* native = nullptr;
    ImageSearch<ModuleInfoEx> search{static_cast<std::uintptr_t>(address), &result, false};
    if (dladdr1(reinterpret_cast<const void*>(address), &symbol, reinterpret_cast<void**>(&native), RTLD_DL_LINKMAP) && native)
        dl_iterate_phdr(FindImage<ModuleInfoEx>, &search);
    const bool found = search.found;
    if (found) result.id = ModuleIdForImage_nid_no_patch(native);
    const GuestImage image{native, 0};
#endif
    if (!found || (flags == 2 && SystemImage(image))) {
        ModuleInfoEx empty{};
        if (!GuestCopyOut_nid_no_patch(info, &empty, sizeof(empty))) return SCE_KERNEL_ERROR_EFAULT;
        return SCE_KERNEL_ERROR_ESRCH;
    }
    if (!GuestCopyOut_nid_no_patch(info, &result, sizeof(result))) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceKernelGetModuleList(KernelModule* handles, std::size_t count, std::size_t* actual) {
    return FillModuleList(handles, count, actual, false);
}

int APS5_VABI sceKernelGetModuleList2(KernelModule* handles, std::size_t count, std::size_t* actual) {
    return FillModuleList(handles, count, actual, true);
}

int APS5_VABI sceKernelGetModuleInfo(KernelModule handle, ModuleInfo* info) {
    return FillModuleInfo(handle, info, false);
}

int APS5_VABI sceKernelGetModuleInfo2(KernelModule handle, ModuleInfo* info) {
    return FillModuleInfo(handle, info, true);
}

KernelModule APS5_VABI sceKernelGetExecutableModuleHandle() {
    const auto images = GuestImages();
    if (images.empty()) throw std::runtime_error("sceKernelGetExecutableModuleHandle: the main program is not loaded");
    return ModuleIdForImage_nid_no_patch(images.front().native);
}

int GetModuleInfoExByHandle_nid_no_patch(KernelModule handle, ModuleInfoEx* info) {
    return FillModuleInfo(handle, info, false);
}

std::int32_t APS5_VABI sceKernelGetLibkernelTextLocation_nid_no_patch(void** address, std::size_t* size) {
    if (!address || !size) GuestFault_nid_no_patch(__func__);
    const auto images = GuestImages();
    if (images.empty()) throw std::runtime_error("sceKernelGetLibkernelTextLocation: the main program is not loaded");
    ModuleInfo info{};
#if defined(_WIN32) || defined(__APPLE__)
    const bool found = Fill(images.front().address, info);
#else
    ImageSearch<ModuleInfo> search{images.front().address, &info, false};
    dl_iterate_phdr(FindImage<ModuleInfo>, &search);
    const bool found = search.found;
#endif
    if (!found || info.segment_count == 0)
        throw std::runtime_error("sceKernelGetLibkernelTextLocation: the main program has no segments");
    void* localAddress = reinterpret_cast<void*>(static_cast<std::uintptr_t>(info.segments[0].address));
    std::size_t localSize = info.segments[0].size;
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(address, &localAddress, sizeof(localAddress)) ||
        !GuestCopyOut_nid_no_patch(size, &localSize, sizeof(localSize))) {
        errno = savedErrno;
        throw std::invalid_argument("sceKernelGetLibkernelTextLocation: unmapped argument");
    }
    errno = savedErrno;
    return 0;
}
std::int32_t APS5_VABI sceKernelGetLibkernelTextLocation_nid_postfix(void** address, std::size_t* size) {
    return sceKernelGetLibkernelTextLocation_nid_no_patch(address, size);
}


std::int32_t APS5_VABI sceKernelInternalMemoryGetModuleSegmentInfo_nid_no_patch(InternalSegmentInfo* result) {
    if (!result) throw std::invalid_argument("sceKernelInternalMemoryGetModuleSegmentInfo: result is null");
    void* address = nullptr;
    std::size_t size = 0;
    const auto status = sceKernelGetLibkernelTextLocation_nid_postfix(&address, &size);
    if (status != 0) return status;
    const InternalSegmentInfo localResult{reinterpret_cast<std::uintptr_t>(address), size};
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(result, &localResult, sizeof(localResult))) {
        errno = savedErrno;
        throw std::invalid_argument("sceKernelInternalMemoryGetModuleSegmentInfo: unmapped result");
    }
    errno = savedErrno;
    return 0;
}
std::int32_t APS5_VABI sceKernelInternalMemoryGetModuleSegmentInfo_nid_postfix(InternalSegmentInfo* result) {
    return sceKernelInternalMemoryGetModuleSegmentInfo_nid_no_patch(result);
}


std::uint64_t GuestImageSegmentBytes_nid_no_patch() {
    return GuestSegmentBytes();
}

}
