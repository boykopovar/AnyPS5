# Coding Conventions

### C++ Naming Conventions

- Interface names (classes containing only pure virtual methods with no implementation) start with `I`, as in C#.
- Class names and public method names use PascalCase.
- Private method and field names use camelCase.
- Function argument names use camelCase.
- Template parameter names follow the C# style: `TKey`, `TValue`, `TIterator`.

---

Comments in code can only be added to indicate areas of [technical debt](TechnicalDebt.md) (only by a human), the end of `#endif`, the end of namespace, and the licence and copyright notice of code adapted from an upstream source, as described in [AGENTS.md](../../AGENTS.md).

[Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/)

There's no need to add image files to the repository. You can add images to the [gist](https://gist.github.com/boykopovar/0e53f2e1426f29ecd41e3b51540b8a90) comments and paste a link into the md file.

### Host writes into guest memory

Host code that writes into guest memory through the kernel or a native library must hold a `GuestArena::HostWrite` ([GuestArena.hpp](../../core/libs/prx/libc/include/GuestArena.hpp)) over the destination range for the whole write. This covers file reads (`ReadFile`, `read`, `pread`), socket receives, `DeviceIoControl` and other calls that fill a caller's buffer.

The write watch can leave guest pages read-only between collections: every watched page on macOS, and on Windows the pages of shared views (shared memory, shared file mappings, and direct memory mapped at more than one guest address), which it tracks by write protection (see the write-watch and Windows direct-memory backing entries in [debt/libc.md](debt/libc.md)). A kernel-mode write into such a page doesn't fault into the watch. It fails instead, with `EFAULT` on macOS and `ERROR_NOACCESS` on Windows. `HostWrite` opens the pages and makes sure the write is recorded.

- A write that completes later on another thread (overlapped I/O, completion ports, asynchronous reads) is bracketed where the bytes land, not where the request was issued.
- Ordinary CPU stores from host C++ code need no bracket: the write watch records them (through a fault where the page is protected).
- `GuestWritable_nid_no_patch` answers with the guest's protection, so it accepts a page that only the write watch or a read trap keeps from being written. It opens no bracket: a kernel or library write that follows it still needs one.
- A GPU import of guest memory uses `HostImportAccess`, not `HostWrite`.
- Third-party code that writes guest memory on its own (driver threads, library worker threads) can't be bracketed. List it in that library's debt file.

`python3 tools/guest_pointer_audit.py [library ...]` lists exported functions that read or write a guest pointer parameter directly (`->`, `[]`, `*`, or a raw `mem*`, `str*` or `std::copy` call) instead of through `GuestCopyIn_nid_no_patch`, `GuestCopyOut_nid_no_patch` or the `CopyGuest*` helpers in [General.hpp](../../core/libs/prx/libc/include/General.hpp), which report unmapped or unwritable memory instead of faulting. The error such an export returns is decided per function; `--json` prints the findings for scripts. It is a report by default; `--require-zero` exits 1 when the named libraries report any finding, and one CTest uses it for `libSceVideoOut` only. Taking a field or element address (`&param->field`, `&param[i]`) for a non-exported library helper whose parameter only checks for null and forwards to those safe copy helpers (directly or through other such helpers) is not reported. A callee that only compares the address it receives is listed in the tool (`FreeTypeIsRegisteredBitmap_nid_no_patch`, an `extern "C"` function), and passing `&param->field` to it is not reported either. By default it sees only accesses in the export's own body. `--follow-helpers` also follows a pointer that is passed on by name to a non-exported function of the same library and names the call chain that accesses it. The called function is looked up by name and number of arguments; namespaces are not compared, so check the named helper when several share a name. Assignments are not tracked either: a parameter that the export or a helper points at its own checked copy before the access is still listed. Member calls, functions of other libraries and pointers copied to a local are not followed, so an empty report does not prove a library safe.

A JSON finding gives the library, repository-relative source file, function, and parameter name. Its `line` points to
the first access found for that parameter in the definition. `kinds` lists the distinct access forms found there, so
several uses of one parameter can share a finding. With `--follow-helpers`, `kinds` can also hold `helper call`, `line`
can point to that call, and `helpers` then lists the call chains as in `Push > Emit`.

The checked copies cost more than a plain store. On Linux x86_64, `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` use a copy guarded by a fault handler (`GuestFaultCopy`) once its handlers are installed. With `APS5_GUEST_COPY_SYSCALL` set, when the handlers fail to install, and on other Linux hosts, they fall back to a `process_vm_readv` or `process_vm_writev` system call. On that system call path a write measured about 330 ns per output in [#20589](https://github.com/boykopovar/AnyPS5/pull/20589) (`modf` and `modff` on an i7-13700K, against 1.3-1.4 ns for a plain store); reads and the fault-guarded copy are not measured. On Windows both directions first try the guest arena's own copy (`GuestArenaCopyOwned_nid_no_patch`, `GuestArenaStoreOwned_nid_no_patch`); when that does not apply, a `GuestCopyIn_nid_no_patch` call goes through `CopyGuestBytes` to one `ReadProcessMemory` call, and a `GuestCopyOut_nid_no_patch` call walks the range with `VirtualQuery` before it writes (neither measured). There, a `GuestCopyOut_nid_no_patch` call of at most 4096 bytes to the calling thread's own host stack is a single guarded store that does not take the guest mappings lock (its record in the write log does, when `APS5_DIGEST_EPOCH_MEMO` or `APS5_VERIFY_DIGEST_EPOCH_MEMO` is set): 8 bytes measured 21 ns alone and 20 ns beside three threads that copy into the arena, against 91 ns and 541 ns with the `GuestArena::HostWrite` that every other destination needs (Ryzen 9 7900X). A stack in guest memory (the guest main thread's, or a fiber's that the title allocated there) still takes that lock. Build an output in a host buffer and write it with one copy rather than one per element or per character. A frequently called export can still receive an invalid pointer, so keep a direct guest access only where its cost is measured and the library's debt file records the pointer assumption.
### Host-only test executables

A host-only test executable (one that links no guest library) whose sources inherit the `-fno-asynchronous-unwind-tables` policy of `core/libs/CMakeLists.txt`, and that is built for MinGW, must call `configure_host_test_executable(<target>)` (root `CMakeLists.txt`) after `add_test_executable`. On MinGW only, it adds `-fasynchronous-unwind-tables` to the executable's compile options and `-static -static-libgcc -static-libstdc++` to its link options, and nothing else.

The guest `libc` provides `__gxx_personality_v0`; a host-only link doesn't get it. On a DWARF-exception MinGW toolchain an object with a landing pad then fails to link. Test executables defined in the root `CMakeLists.txt` do not inherit that policy, so they do not need the helper; nor do test executables that link a guest library, or non-MinGW hosts.
