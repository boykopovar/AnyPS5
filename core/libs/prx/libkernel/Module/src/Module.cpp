#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/PageZeroAlias.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/specifics/linux/ElfTypes.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Module/EhFrame.hpp"
#include "prx/libkernel/Module/ModuleArgs.hpp"
#ifdef _WIN32
#include <mutex>
#include <unordered_map>
#include <windows.h>
#include <winternl.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#elif !defined(__EMSCRIPTEN__)
#include <string_view>
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif

#ifdef _WIN32
namespace {
struct UnwindImage {
  DWORD size = 0;
  bool hasTables = false;
  EhFrame::Tables tables;
  std::string name;
};

std::mutex unwindImagesMutex;
std::unordered_map<std::uintptr_t, UnwindImage>& UnwindImages() {
  static auto& images = *new std::unordered_map<std::uintptr_t, UnwindImage>();
  return images;
}

std::string MappedFileName(const void* address) {
  using QueryFunction = LONG(NTAPI*)(HANDLE, PVOID, int, PVOID, SIZE_T, SIZE_T*);
  static const auto query = reinterpret_cast<QueryFunction>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryVirtualMemory")));
  if (query == nullptr) throw std::runtime_error("sceKernelGetModuleInfoForUnwind: ntdll.dll has no NtQueryVirtualMemory");
  constexpr int memoryMappedFilenameInformation = 2;
  std::vector<std::uint64_t> buffer((sizeof(UNICODE_STRING) + 32768 * sizeof(wchar_t)) / sizeof(std::uint64_t) + 1);
  if (query(GetCurrentProcess(), const_cast<void*>(address), memoryMappedFilenameInformation, buffer.data(), buffer.size() * sizeof(std::uint64_t), nullptr) < 0) return {};
  const auto* name = reinterpret_cast<const UNICODE_STRING*>(buffer.data());
  const int characters = name->Length / sizeof(wchar_t);
  if (characters == 0) return {};
  const int bytes = WideCharToMultiByte(CP_ACP, 0, name->Buffer, characters, nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<std::size_t>(bytes), '\0');
  if (bytes == 0 || WideCharToMultiByte(CP_ACP, 0, name->Buffer, characters, result.data(), bytes, nullptr, nullptr) != bytes) return {};
  return result;
}

void WriteUnwindInfo(const UnwindImage& image, const std::uint8_t* base, ModuleInfoForUnwind* info) {
  if (image.hasTables) {
    info->eh_frame_hdr_addr = image.tables.header;
    info->eh_frame_addr = image.tables.frames;
    info->eh_frame_size = image.tables.framesSize + sizeof(std::uint32_t);
    info->seg0_addr = reinterpret_cast<std::uint64_t>(base);
    info->seg0_size = image.size;
  }
  std::strncpy(info->name, image.name.c_str(), sizeof(info->name) - 1);
  info->name[sizeof(info->name) - 1] = '\0';
}

void FillUnwindImage(void* allocationBase, ModuleInfoForUnwind* info) {
  const auto* base = static_cast<const std::uint8_t*>(allocationBase);
  const auto key = reinterpret_cast<std::uintptr_t>(base);
  {
    std::lock_guard lock(unwindImagesMutex);
    const auto found = UnwindImages().find(key);
    if (found != UnwindImages().end()) {
      WriteUnwindInfo(found->second, base, info);
      return;
    }
  }
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) throw std::runtime_error("sceKernelGetModuleInfoForUnwind: image without a DOS header");
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) throw std::runtime_error("sceKernelGetModuleInfoForUnwind: image without an NT header");
  UnwindImage fresh;
  fresh.size = nt->OptionalHeader.SizeOfImage;
  fresh.hasTables = EhFrame::ReadEhmeta(key, *nt, "sceKernelGetModuleInfoForUnwind", fresh.tables);
  fresh.name = MappedFileName(allocationBase);
  std::lock_guard lock(unwindImagesMutex);
  const auto& image = UnwindImages().insert_or_assign(key, std::move(fresh)).first->second;
  WriteUnwindInfo(image, base, info);
}

bool FillKnownUnwindImage(std::uint64_t address, ModuleInfoForUnwind* info) {
  PVOID allocationBase = nullptr;
  if (RtlPcToFileHeader(reinterpret_cast<PVOID>(address), &allocationBase) == nullptr || allocationBase == nullptr) return false;
  const auto* base = static_cast<const std::uint8_t*>(allocationBase);
  std::lock_guard lock(unwindImagesMutex);
  const auto found = UnwindImages().find(reinterpret_cast<std::uintptr_t>(base));
  if (found == UnwindImages().end() || !found->second.hasTables) return false;
  info->st_size = sizeof(ModuleInfoForUnwind);
  WriteUnwindInfo(found->second, base, info);
  return true;
}
}

extern "C" void ForgetUnloadedUnwindImages_nid_no_patch() {
  std::vector<std::uintptr_t> bases;
  {
    std::lock_guard lock(unwindImagesMutex);
    for (const auto& image : UnwindImages()) bases.push_back(image.first);
  }
  std::vector<std::uintptr_t> unloaded;
  for (const auto base : bases) {
    HMODULE loaded = nullptr;
    const bool present = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(base), &loaded) != 0 &&
                         reinterpret_cast<std::uintptr_t>(loaded) == base;
    if (!present) unloaded.push_back(base);
  }
  if (unloaded.empty()) return;
  std::lock_guard lock(unwindImagesMutex);
  for (const auto base : unloaded) UnwindImages().erase(base);
}
#elif !defined(__APPLE__) && !defined(__EMSCRIPTEN__)

namespace {
struct ImageSearch {
  std::uint64_t address;
  bool found;
  bool relinked;
};

int FindRelinkedImage(dl_phdr_info* image, std::size_t, void* data) {
  auto& search = *static_cast<ImageSearch*>(data);
  bool contains = false;
  for (std::uint16_t index = 0; index < image->dlpi_phnum; ++index) {
    const auto& header = image->dlpi_phdr[index];
    const auto start = image->dlpi_addr + header.p_vaddr;
    if (header.p_type == PT_LOAD && search.address >= start && search.address - start < header.p_memsz) contains = true;
  }
  if (!contains) return 0;
  const std::string_view name = image->dlpi_name != nullptr ? image->dlpi_name : "";
  search.found = true;
  search.relinked = name.empty() || name.ends_with(".guest.prx");
  return 1;
}

ImageSearch FindLoadedImage(std::uint64_t address) {
  ImageSearch search{address, false, false};
  dl_iterate_phdr(FindRelinkedImage, &search);
  return search;
}

void FillGuestUnwindInfo(std::uint64_t address, ModuleInfoForUnwind* info) {
  ModuleInfoEx module{};
  module.st_size = sizeof(ModuleInfoEx);
  if (sceKernelGetModuleInfoFromAddr(address, 1, &module) != 0)
    throw std::runtime_error("sceKernelGetModuleInfoForUnwind: failed to query guest module information");
  info->eh_frame_hdr_addr = module.eh_frame_hdr_addr;
  info->eh_frame_addr = module.eh_frame_addr;
  info->eh_frame_size = module.eh_frame_size;
}
}
#endif

namespace {
constexpr int kRtldNow = 2;

std::optional<std::string> SystemLibraryPath(std::string_view path) {
    const std::string sandbox = std::string("/") + sceKernelGetFsSandboxRandomWord() + "/common/lib/";
    for (const std::string_view prefix : {std::string_view("/system/common/lib/"), std::string_view(sandbox)}) {
        if (!path.starts_with(prefix)) continue;
        const auto name = path.substr(prefix.size());
        if (name.size() <= 5 || !name.ends_with(".sprx") || name.find('/') != std::string_view::npos) return std::nullopt;
        return "libs/" + std::string(name.substr(0, name.size() - 5)) + ".prx";
    }
    return std::nullopt;
}
}

#if !defined(__EMSCRIPTEN__)
namespace {

#if defined(_WIN32)
bool FirstSegmentForData(std::uint64_t address, std::uint64_t& first) {
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
      reinterpret_cast<LPCWSTR>(address), &module)) return false;
  const auto base = reinterpret_cast<std::uint64_t>(module);
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
  const auto* sections = IMAGE_FIRST_SECTION(nt);
  const auto count = nt->FileHeader.NumberOfSections;
  bool relinked = false;
  for (unsigned index = 0; index < count; ++index)
    relinked = relinked || std::strncmp(reinterpret_cast<const char*>(sections[index].Name), ".elf0", IMAGE_SIZEOF_SHORT_NAME) == 0;
  bool hasFirst = false;
  for (unsigned index = 0; index < count; ++index) {
    const auto& section = sections[index];
    if (relinked && std::strncmp(reinterpret_cast<const char*>(section.Name), ".elf", 4) != 0) continue;
    const auto start = base + section.VirtualAddress;
    if (!hasFirst) first = start;
    hasFirst = true;
    if (address < start || address - start >= section.Misc.VirtualSize) continue;
    return (section.Characteristics & IMAGE_SCN_MEM_WRITE) != 0 && (section.Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0;
  }
  return false;
}
#else
struct DataSegmentSearch {
  std::uint64_t address;
  std::uint64_t first;
  bool contains;
  bool data;
};

int FindDataSegment(dl_phdr_info* image, std::size_t, void* data) {
  auto& search = *static_cast<DataSegmentSearch*>(data);
  const Elf64_Phdr* first = nullptr;
  for (std::uint16_t index = 0; index < image->dlpi_phnum; ++index) {
    const auto& header = image->dlpi_phdr[index];
    if (header.p_type != PT_LOAD) continue;
    if (first == nullptr && !IsPageZeroAlias(*image, header)) first = &header;
    const auto start = image->dlpi_addr + header.p_vaddr;
    if (search.address < start || search.address - start >= header.p_memsz) continue;
    search.contains = true;
    search.data = search.data || ((header.p_flags & PF_W) != 0 && (header.p_flags & PF_X) == 0);
  }
  if (!search.contains) return 0;
  if (first == nullptr) search.data = false;
  else search.first = image->dlpi_addr + first->p_vaddr;
  return 1;
}

bool FirstSegmentForData(std::uint64_t address, std::uint64_t& first) {
  DataSegmentSearch search{address, 0, false, false};
  dl_iterate_phdr(FindDataSegment, &search);
  if (search.contains) {
    first = search.first;
    return search.data;
  }
#if defined(__APPLE__)
  Dl_info image{};
  if (!dladdr(reinterpret_cast<void*>(address), &image) || image.dli_fbase == nullptr) return false;
  const auto* header = static_cast<const mach_header_64*>(image.dli_fbase);
  first = reinterpret_cast<std::uint64_t>(header);
  const auto forEachSegment = [header](auto visit) {
    const auto* command = reinterpret_cast<const load_command*>(header + 1);
    for (std::uint32_t index = 0; index < header->ncmds; ++index) {
      if (command->cmd == LC_SEGMENT_64) visit(*reinterpret_cast<const segment_command_64*>(command));
      command = reinterpret_cast<const load_command*>(reinterpret_cast<const std::uint8_t*>(command) + command->cmdsize);
    }
  };
  std::uint64_t slide = 0;
  forEachSegment([&](const segment_command_64& segment) {
    if (std::strncmp(segment.segname, SEG_TEXT, sizeof(segment.segname)) == 0) slide = first - segment.vmaddr;
  });
  bool data = false;
  forEachSegment([&](const segment_command_64& segment) {
    const auto start = slide + segment.vmaddr;
    if (address >= start && address - start < segment.vmsize)
      data = (segment.initprot & VM_PROT_WRITE) != 0 && (segment.initprot & VM_PROT_EXECUTE) == 0;
  });
  return data;
#else
  return false;
#endif
}
#endif

int FindModuleInfoForUnwind(uint64_t addr, ModuleInfoForUnwind* info) {
#if defined(_WIN32)
  if (FillKnownUnwindImage(addr, info)) return 0;
  MEMORY_BASIC_INFORMATION mbi{};
  if (!VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) || mbi.Type != MEM_IMAGE) return SCE_KERNEL_ERROR_ESRCH;
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
      reinterpret_cast<LPCWSTR>(addr), &module) || module != mbi.AllocationBase) return SCE_KERNEL_ERROR_ESRCH;
  info->st_size = sizeof(ModuleInfoForUnwind);
  info->eh_frame_hdr_addr = 0;
  info->eh_frame_addr = 0;
  info->eh_frame_size = 0;
  info->seg0_addr = reinterpret_cast<std::uint64_t>(mbi.BaseAddress);
  info->seg0_size = mbi.RegionSize;
  FillUnwindImage(mbi.AllocationBase, info);
  return 0;
#elif defined(__APPLE__)
  struct Search {
    std::uint64_t address;
    ModuleInfoForUnwind* info;
    bool found;
  } search {addr, info, false};
  dl_iterate_phdr([](dl_phdr_info* image, std::size_t, void* data) {
    auto& search = *static_cast<Search*>(data);
    const Elf64_Phdr* first = nullptr;
    const Elf64_Phdr* frames = nullptr;
    bool contains = false;
    for (std::uint16_t index = 0; index < image->dlpi_phnum; ++index) {
      const auto& header = image->dlpi_phdr[index];
      const auto start = image->dlpi_addr + header.p_vaddr;
      if (header.p_type == PT_LOAD && !IsPageZeroAlias(*image, header) && first == nullptr) first = &header;
      if (header.p_type == PT_LOAD && search.address >= start && search.address - start < header.p_memsz) contains = true;
      if (header.p_type == PT_GNU_EH_FRAME) frames = &header;
    }
    if (!contains) return 0;
    auto* info = search.info;
    info->st_size = sizeof(ModuleInfoForUnwind);
    std::strncpy(info->name, image->dlpi_name != nullptr ? image->dlpi_name : "", sizeof(info->name) - 1);
    info->name[sizeof(info->name) - 1] = '\0';
    info->eh_frame_hdr_addr = frames != nullptr ? image->dlpi_addr + frames->p_vaddr : 0;
    info->eh_frame_addr = 0;
    info->eh_frame_size = 0;
    if (frames != nullptr) {
      const auto loaded = [image](std::uintptr_t begin, std::uint64_t size) {
        for (std::uint16_t index = 0; index < image->dlpi_phnum; ++index) {
          const auto& header = image->dlpi_phdr[index];
          const std::uintptr_t start = image->dlpi_addr + header.p_vaddr;
          if (header.p_type == PT_LOAD && begin >= start && begin - start <= header.p_memsz && size <= header.p_memsz - (begin - start)) return true;
        }
        return false;
      };
      const auto tables = EhFrame::ReadTables(loaded, info->eh_frame_hdr_addr, "sceKernelGetModuleInfoForUnwind");
      info->eh_frame_addr = tables.frames;
      info->eh_frame_size = tables.framesSize + sizeof(std::uint32_t);
    }
    info->seg0_addr = image->dlpi_addr + first->p_vaddr;
    info->seg0_size = first->p_memsz;
    search.found = true;
    return 1;
  }, &search);
  if (search.found) return 0;
  Dl_info image {};
  if (!dladdr(reinterpret_cast<void*>(addr), &image) || image.dli_fbase == nullptr) return SCE_KERNEL_ERROR_ESRCH;
  unsigned long textSize = 0;
  getsegmentdata(static_cast<const mach_header_64*>(image.dli_fbase), "__TEXT", &textSize);
  info->st_size = sizeof(ModuleInfoForUnwind);
  std::strncpy(info->name, image.dli_fname != nullptr ? image.dli_fname : "", sizeof(info->name) - 1);
  info->name[sizeof(info->name) - 1] = '\0';
  info->eh_frame_hdr_addr = 0;
  info->eh_frame_addr = 0;
  info->eh_frame_size = 0;
  info->seg0_addr = reinterpret_cast<std::uint64_t>(image.dli_fbase);
  info->seg0_size = textSize;
  return 0;
#else
  const auto image = FindLoadedImage(addr);
  if (!image.found) return SCE_KERNEL_ERROR_ESRCH;
  const auto mapping = HostMapping::Find(addr, "sceKernelGetModuleInfoForUnwind");
  if (!mapping) return SCE_KERNEL_ERROR_ESRCH;
  info->st_size = sizeof(ModuleInfoForUnwind);
  std::strncpy(info->name, mapping->path.c_str(), sizeof(info->name) - 1);
  info->name[sizeof(info->name) - 1] = '\0';
  info->eh_frame_hdr_addr = 0;
  info->eh_frame_addr = 0;
  info->eh_frame_size = 0;
  info->seg0_addr = mapping->start;
  info->seg0_size = mapping->end - mapping->start;
  if (image.relinked) FillGuestUnwindInfo(addr, info);
  return 0;
#endif
}

struct ErrnoGuard {
  int saved = errno;
  ~ErrnoGuard() { errno = saved; }
};

bool CopyUnwindSize(const ModuleInfoForUnwind* info, std::uint64_t& size) {
  return GuestCopyIn_nid_no_patch(&size, &info->st_size, sizeof(size));
}

bool StoreUnwindInfo(ModuleInfoForUnwind* info, const ModuleInfoForUnwind& value) {
  const GuestArena::HostWrite guard(info, sizeof(value));
  if (!guard.Open() || !GuestWritable_nid_no_patch(info, sizeof(value))) return false;
  return GuestCopyOut_nid_no_patch(info, &value, sizeof(value));
}

}
#endif

extern "C" {

int APS5_VABI sceKernelDlsym(KernelModule handle, const char* symbol, void** addr) {
 if (!symbol || !addr) return SCE_KERNEL_ERROR_EFAULT;
 void* module = handle == 0 ? dlopen_nid_postfix(nullptr, kRtldNow) : reinterpret_cast<void*>(static_cast<intptr_t>(handle));
 void* found = dlsym_nid_postfix(module, symbol);
 if (handle == 0 && module) dlclose_nid_postfix(module);
 if (!found) {
  constexpr int guestNoSuchProcess = 3;
  if (handle == 0 || handle == -1) *__error_nid_postfix() = guestNoSuchProcess;
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (!GuestCopyOut_nid_no_patch(addr, &found, sizeof(found))) return SCE_KERNEL_ERROR_EFAULT;
 return 0;
}

int APS5_VABI sceKernelGetModuleInfoForUnwind(uint64_t addr, int flags, ModuleInfoForUnwind* info) {
#if defined(__EMSCRIPTEN__)
  static_cast<void>(addr);
  static_cast<void>(flags);
  if (!info) return SCE_KERNEL_ERROR_EFAULT;
  NotImplemented_nid_no_patch(__func__);
#else
  const ErrnoGuard restoreErrno;
  if (flags != 1 && flags != 2) {
    if (!info) GuestFault_nid_no_patch(__func__);
    constexpr ModuleInfoForUnwind empty{};
    if (!StoreUnwindInfo(info, empty)) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_KERNEL_ERROR_EINVAL;
  }
  if (!info) return SCE_KERNEL_ERROR_EFAULT;
  std::uint64_t size = 0;
  if (!CopyUnwindSize(info, size)) return SCE_KERNEL_ERROR_EFAULT;
  if (size < sizeof(ModuleInfoForUnwind)) return SCE_KERNEL_ERROR_EINVAL;
  ModuleInfoForUnwind local{};
  std::uint64_t search = addr;
  if ((flags == 2 && !FirstSegmentForData(addr, search)) || FindModuleInfoForUnwind(search, &local) != 0) {
    constexpr ModuleInfoForUnwind empty{};
    if (!StoreUnwindInfo(info, empty)) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_KERNEL_ERROR_ESRCH;
  }
  local.st_size = size;
  if (!StoreUnwindInfo(info, local)) return SCE_KERNEL_ERROR_EFAULT;
  return 0;
#endif
}

namespace {

thread_local PendingModuleArgs pendingModuleArgs;
thread_local int pendingModuleInitResult = 0;

class ModuleStartScope {
public:
    ModuleStartScope(std::size_t args, const void* argp)
        : previousArgs(pendingModuleArgs), previousResult(pendingModuleInitResult) {
        pendingModuleArgs = {args, argp};
        pendingModuleInitResult = 0;
    }

    ~ModuleStartScope() {
        pendingModuleArgs = previousArgs;
        pendingModuleInitResult = previousResult;
    }

private:
    const PendingModuleArgs previousArgs;
    const int previousResult;
};

bool StoreModuleResult(int* result, int value) {
    const int savedErrno = errno;
    const bool stored = GuestCopyOut_nid_no_patch(result, &value, sizeof(value));
    errno = savedErrno;
    return stored;
}

}

extern "C" {

const void* __aps5_get_pending_module_args_nid_no_patch() {
    return &pendingModuleArgs;
}

void __aps5_set_module_init_result_nid_no_patch(int result) {
    pendingModuleInitResult = result;
}

}

KernelModule APS5_VABI sceKernelLoadStartModule(const char* module_file_name, size_t args, const void* argp, uint32_t flags, const KernelLoadModuleOpt* opt, int* res) {
 if (flags != 0 || opt != nullptr) return static_cast<KernelModule>(SCE_KERNEL_ERROR_EINVAL);
 if (res && !StoreModuleResult(res, 0)) return static_cast<KernelModule>(SCE_KERNEL_ERROR_EFAULT);
 if (!module_file_name) return static_cast<KernelModule>(SCE_KERNEL_ERROR_EFAULT);
 std::string guestPath;
 if (CopyGuestPath_nid_no_patch(module_file_name, guestPath)) return static_cast<KernelModule>(SCE_KERNEL_ERROR_EFAULT);
 const ModuleStartScope start(args, argp);
 const auto systemLibrary = SystemLibraryPath(guestPath);
 void* handle = dlopen_nid_postfix(systemLibrary ? systemLibrary->c_str() : guestPath.c_str(), kRtldNow);
 if (res) StoreModuleResult(res, pendingModuleInitResult);
 if (!handle) return static_cast<KernelModule>(SCE_KERNEL_ERROR_ENOENT);
 return static_cast<KernelModule>(reinterpret_cast<intptr_t>(handle));
}

int APS5_VABI sceKernelStopUnloadModule(KernelModule handle, size_t args, const void* argp, uint32_t flags, const KernelUnloadModuleOpt* opt, int* res) {
 (void)args;
 (void)argp;
 if (flags != 0 || opt != nullptr || handle == 0) return SCE_KERNEL_ERROR_EINVAL;
 if (res) {
  const int savedErrno = errno;
  const GuestArena::HostWrite write(res, sizeof(*res));
  const bool writable = write.Open() && GuestWritable_nid_no_patch(res, sizeof(*res));
  errno = savedErrno;
  if (!writable) return SCE_KERNEL_ERROR_EFAULT;
 }
 if (dlclose_nid_postfix(reinterpret_cast<void*>(static_cast<intptr_t>(handle))) != 0) return SCE_KERNEL_ERROR_ESRCH;
 if (res) StoreModuleResult(res, 0);
 return 0;
}

}

extern "C" {

int APS5_VABI __elf_phdr_match_addr_nid_postfix(const ModuleInfoEx* module, void* addr) {
    if (module == nullptr) throw std::invalid_argument("__elf_phdr_match_addr: module info is null");
    static_assert(offsetof(ModuleInfoEx, segment_count) == offsetof(ModuleInfoEx, segments) + sizeof(ModuleInfoEx::segments));
    struct {
        ModuleSegmentInfo segments[std::size(ModuleInfoEx{}.segments)];
        std::uint32_t segment_count;
    } table{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&table, &module->segments, sizeof(table.segments) + sizeof(table.segment_count));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("__elf_phdr_match_addr: module info is unreadable");
    const auto address = reinterpret_cast<std::uintptr_t>(addr);
    for (std::uint32_t i = 0; i < table.segment_count && i < std::size(table.segments); ++i) {
        const auto& segment = table.segments[i];
        if ((segment.prot & 4) == 0 || segment.size < sizeof(addr)) continue;
        if (segment.address <= address && address - segment.address <= segment.size - sizeof(addr)) return 1;
    }
    return 0;
}

}
