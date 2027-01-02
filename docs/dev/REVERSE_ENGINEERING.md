# Reading titles and libraries

Many exports have no source that gives their signature or behaviour. Two places still hold them: the code of a title
that calls the export (its call sites) and the code of the library itself. This page covers how to read both, what each
one settles, and how to cite it.

## Sources, strongest first

1. **A console measurement**: a homebrew payload that calls the function and records what it returns, with the
   firmware version (for example `sceVoiceQoSEnd`, #1407).
2. **The library's own code**: a firmware module, or a copy of an SDK module that a title ships in `sce_module/`. It gives
   behaviour, error codes, layouts and validation order ([libSceJobManager](debt/libSceJobManager.md),
   [libSceRtc](debt/libSceRtc.md), [libSceHttp](debt/libSceHttp.md)). A module a title ships is not reimplemented
   ([CONTRIBUTING](../../CONTRIBUTING.md)); it can still be read to learn how a system library behaves.
3. **Other implementations and SDK bindings**: KytyPS5, shadPS4, fpPS4, SharpProspero, Orbital. PS4 sources may differ
   from the PS5 ABI.
4. **A title's call sites**: the arguments, their widths, buffer sizes, which pointers are outputs and which results the
   title checks. They show what the caller expects, not what the library does.

When sources disagree, say so in the pull request and in the debt entry.

[prosper](https://github.com/mattias800/prosper)'s console oracle has published such measurements for libSceRtc, libc, libSceHttp, libSceNet, libSceUserService, libkernel and libSceAgc's packet builders. `python3 tools/library-oracle/library_oracle.py` replays them against the built modules, after `cmake --build build --target library_oracle_replay libs`, which builds the replay executable and the unpatched modules it loads from `build/core/libs/libs/unpatched`: it downloads the measurements from a pinned commit, checks their digest and fails on a result that is not in [known.tsv](../../tools/library-oracle/known.tsv). A listed difference covers only the values in its last column, where `*` stands for any value, so another wrong result of the same call still fails. A pull request that fixes a listed case removes its line, and one that adds or changes a difference explains it there; `--write-known` fills in the values. The `agcbuild` measurements pass at most six arguments; [agcargs.golden.tsv](../../tools/library-oracle/agcargs.golden.tsv) (family `agcargs`, not downloaded) holds console calls of packet builders with all of their arguments set, and [agccmd.golden.tsv](../../tools/library-oracle/agccmd.golden.tsv) (family `agccmd`, likewise) calls of further builders.

A row in a `golden.tsv` file can end with `errno=N`, the `errno` the console had after the call: the replay sets `errno` to 0 before the call and reports a different value. Use it only when the probe cleared `errno` right before the call. The flag `setup` in the `expect` column marks a call that only prepares later rows: it runs, but its result is not compared, so such a row cannot have `errno=N`.

To replay only libc with the [single-configuration Ninja build](BUILD.md#full-build), run `cmake --build build --target library_oracle_replay libc`. On Windows, copy the [MinGW runtime DLLs](BUILD.md#windows-setup-and-troubleshooting) from the compiler used for the build into `build/core/libs/libs/unpatched` beside `libc.prx`. Run `python tools/library-oracle/library_oracle.py libc` on Windows or `python3 tools/library-oracle/library_oracle.py libc` on Linux. If the module fails to load, its cases can report `MISSING` even when the file exists.

`python3 tools/run_job_manager_reference.py` runs the CPU JobManager fixtures of [JobManagerReference.cpp](../../core/libs/tests/JobManagerReference.cpp) through native relinker startup on Windows and Linux, against an owned `libSceJobManager.prx` (`--module`, a decrypted SELF or ELF) or the host fallback (`--host`). Configure with `BUILD_TESTING=ON` and build both `libs` and `job_manager_reference` before running it; the default build does not produce `job_manager_reference.prx`. It needs `--build` (a build directory with `core/libs/libs`) and `--relinker`, and on Windows `--toolchain`, the directory with the compiler runtime DLLs. By default or with `--suite all`, the runner runs every fixture available for the selected provider. The host list follows the [CPU case registrations](../../core/libs/prx/libSceJobManager/CMakeLists.txt) in this checkout, so rebuild the helper when those change. New fixtures are host-only until added to the shared list. If the registration is unavailable, host parity and explicit shared cases still run and report exclusions among shared cases only. The full host suite requires the registration. The runner's `--help` lists the host-only cases. Use `--cases` to select individual fixtures. On either provider, `--suite parity` runs the shared fixtures except `node_pool` and `worker_wait`, which stall with the owned module on host kernel services. Each fixture gets `--timeout` seconds (20 by default, at most 30) and prints one JSON result line. The per-fixture logs and `results.json` go to `--output`, which must not exist yet, or to a temporary directory whose path is printed. The exit status is 0 when every fixture passes, 1 when one fails or times out, and 2 when the arguments, staging or relinking fail.

## Public source baselines

Some libraries are builds of public projects. The library's debt file records which release its entries follow,
and an entry cites the file at that release. This can differ from the submodule the repository bundles, which some
adapters call into.

| Library | Project | Entries follow | Bundled submodule |
| --- | --- | --- | --- |
| [libwebrtc](debt/libwebrtc.md) | WebRTC | code that is the same at M127 and M134 (its Source revision entry) | none |
| [libSceLibreSsl](debt/libSceLibreSsl.md) | LibreSSL | 2.5.4 | `3rdparty/libressl-openbsd` (OpenBSD 7.0) |
| [libSceLibreSsl3](debt/libSceLibreSsl3.md) | LibreSSL | 4.0.0 | `3rdparty/libressl-openbsd` (OpenBSD 7.0) |
| [libSceFreeType](debt/libSceFreeType.md), [libSceFreeTypeOt](debt/libSceFreeTypeOt.md) | FreeType | 2.13.3 | `3rdparty/freetype` (2.15.0) |
| [libfreetype](debt/libfreetype.md) | FreeType | 2.15.0 | `3rdparty/freetype` (2.15.0) |
| [libSceIcu](debt/libSceIcu.md) | ICU | 68 for names (`icu_68`), 78.1 for behaviour | `3rdparty/icu` (78.1) |
| [libharfbuzz](debt/libharfbuzz.md) | HarfBuzz | 10.0.1 | `3rdparty/harfbuzz` (10.0.1) |
| [libfontconfig](debt/libfontconfig.md) | Fontconfig | 2.15.0 | `3rdparty/fontconfig` (2.15.0) |
| [libSceJxr](debt/libSceJxr.md) | jxrlib | v2019.10.9 | `3rdparty/jxrlib` (v2019.10.9) |
| [libSceNKWebKit](debt/libSceNKWebKit.md) | WebKit | the PS5 firmware 11.x WebKit source | none |
| [libc](debt/libc.md), [libkernel](debt/libkernel.md), [libkernel_sys](debt/libkernel_sys.md), [libSceNet](debt/libSceNet.md), [libScePosixForWebKit](debt/libScePosixForWebKit.md), [libSceUsbd](debt/libSceUsbd.md) | FreeBSD | 11.4 | none |
| [libSceLibcInternal](debt/libSceLibcInternal.md) | FreeBSD, Microsoft STL (Dinkumware) | FreeBSD 11.4 for C functions, the Microsoft STL for C++ helpers | none |

The guest `std::string` is the 0x28-byte object in [GuestLocale.hpp](../../core/libs/prx/libc/include/GuestLocale.hpp),
not libc++'s 24-byte one. The layouts of the other standard containers are not settled yet (#18830).

## What a call site settles

The PS5 uses the System V AMD64 calling convention: integer and pointer arguments in `rdi`, `rsi`, `rdx`, `rcx`, `r8`,
`r9`, then the stack; floating-point arguments in `xmm0`-`xmm7`; the result in `rax` or `xmm0`.

| Seen at the call site | Settles |
| --- | --- |
| Registers written right before the `call` | The argument count. A register set long before the call, or for another use, is not an argument; check several call sites |
| `mov %esi` / `mov %rsi`, `movzwl`, `movsbl` | The argument width and signedness |
| `lea -0x2030(%rbp), %rsi` | A pointer to a caller buffer; the stack layout gives its size |
| A value stored at the pointer before the call and read after it | An in/out argument (capacity in, size out) |
| `test %eax, %eax` / `cmp`, `js` after the call | An `int32_t` result and which values the title treats as failure |
| The result is never read | Nothing: the return type is not established ([libSceAgc](debt/libSceAgc.md)) |
| A log string that names the function (`"sceXxx() failed. Error code %#x"`) | Which import the call is, and that failures are SCE error codes |
| A first call with a null buffer, then a second one with a buffer of the returned size | A size query ([libSceNpTrophy2](debt/libSceNpTrophy2.md)) |

A call site doesn't settle what the library writes, which error codes it returns, its side effects, or the values a
title happens to accept. "The title continues if it gets 0" is not "the console returns 0". Everything that the call
site and the other sources leave open throws (`NotImplemented_nid_no_patch`), as in
[libSceNpManager](debt/libSceNpManager.md): the signature came from a call site, what the library writes into the
buffer did not, so the export still throws. A silent stub is allowed only when it affects the UI
([CONTRIBUTING](../../CONTRIBUTING.md)): a read that always reports no data, or a write that drops its data, is not UI.

## Finding the call sites

1. For an fSELF executable, run `python3 tools/inspect_self.py eboot.bin` to inspect the container metadata. Skip this step for a plain ELF.
   In the JSON, `inner_elf`
   and `records[].offset` are byte offsets in the fSELF container. `program_headers[].offset` is the original ELF
   `p_offset`, and `vaddr` is the virtual address. The program header's `size` and `memory` are its
   file and memory sizes in bytes.
2. Pass the ELF or fSELF executable directly to [the relinker](../user/USAGE.md) with `--registry`. `app.registry.json` lists every import of the executable
   with its `nid`, `relocationType`, `targetOffset` (the GOT slot) and `callSites` (virtual addresses). Bundled modules'
   registries have no `callSites`. `tools/nid_names.py --name sceXxx` gives the NID of a name, and `--nid` the name of a
   NID (without the `#` suffix).
   - `R_X86_64_GLOB_DAT`: each call site is an instruction that reads the slot: a `call *slot(%rip)`, a tail call
     `jmp *slot(%rip)`, their far forms `lcall` and `ljmp`, a `push slot(%rip)`, or a 64-bit `mov slot(%rip), %reg`
     that loads the address for a later indirect call or a function pointer. Each of them may also carry the
     address-size prefix (`0x67`) and read the slot as `slot(%eip)`. At a `call` or a tail-call `jmp` the argument
     registers hold the import's arguments. A `push` or a `mov` only copies the address; the arguments are the
     registers at the instruction that later transfers control to it.
   - `R_X86_64_JUMP_SLOT`: the call site is the PLT stub (`jmp *slot(%rip)`); the callers are the `call <stub>`
     instructions.
3. For `readelf`, use the plain ELF as `eboot.elf` or extract it from fSELF with
   `python3 tools/unwrap_self.py eboot.bin eboot.elf`. The ELF has no section headers, so `objdump -d` prints nothing; take the executable
   `LOAD` segment from `readelf -lW`, cut it out at its file offset and disassemble it at its virtual address:

   ```sh
   readelf -lW eboot.elf                      # executable LOAD: offset 0x4000, vaddr 0x0, filesz 0x1f36afc
   tail -c +$((0x4000 + 1)) eboot.elf | head -c $((0x1f36afc)) > text.bin
   objdump -D -b binary -m i386:x86-64 --adjust-vma=0x0 text.bin > text.dis
   grep -nE 'call +0x1f2e480$' text.dis       # callers of the JUMP_SLOT stub at 0x1f2e480
   ```

   For a relinked module (`*.guest.prx`), `tools/annotate_module.py <module> --out <prefix>` does this cut and
   disassembly for every executable segment and writes `<prefix>.asm`, `<prefix>.imports.txt` and
   `<prefix>.exports.txt`. It names each import call, PLT stub, GOT reference and export entry from the module's NIDs
   through the database of `tools/nid_names.py`, which is downloaded on first use unless `--db` names a CSV or
   `--no-names` prints the NIDs instead. Disassembly requires GNU binutils `objdump` with x86-64 support. On ARM Linux,
   put `x86_64-linux-gnu-objdump` on `PATH` if the host `objdump` cannot disassemble x86-64.

   In the assembly listing, `LEA` instructions that compute the exact address of an exported function or data
   object relative to the instruction pointer show `; address of <name>`. This also covers zero-initialized
   objects in the module's memory image.

   On stripped modules, look for `unwind_<address>` in the assembly listing. These labels mark unnamed code ranges
   from the ELF unwind index when the listing has an instruction at that address. Direct calls and jumps to a
   labeled range start carry the same label. One function can have several ranges.

   To name symbols in Ghidra without disassembling or downloading a database:

   ```sh
   python3 tools/annotate_module.py module.guest.prx --symbols-ghidra --db aerolib.csv > module.symbols
   ```

   Save the ASCII output without a BOM. Load the same relinked ELF at its ELF virtual addresses and run
   [ImportSymbolsScript.py](https://github.com/NationalSecurityAgency/ghidra/blob/ac245cfdbd035c14180bb7a470e39348511b4ba2/Ghidra/Extensions/Jython/ghidra_scripts/ImportSymbolsScript.py)
   from Ghidra's Jython extension with this map. Function exports inside executable file-backed segments get `f`;
   aliases at the same address get `l`, keeping one function name. Unnamed `DT_INIT` and `DT_FINI` functions inside
   executable file-backed segments get `elf_init` and `elf_fini`; an existing function export keeps its name.
   Import slots are `imp_` labels. The Ghidra map and assembly listing omit labels for absolute symbols (including
   linker constants and ELF version names), TLS offsets and unallocated common symbols. The text and JSON export
   inventories retain these symbols. Names use ASCII letters, digits and
   underscores: other characters become underscores, a leading digit gets an underscore prefix, and names are limited
   to Ghidra's 2000 characters. Collisions get `_2`, `_3`, and so on within that limit.
   Initialization and cleanup arrays add `elf_init_array_<index>`, `elf_fini_array_<index>` and, for executables,
   `elf_preinit_array_<index>` function entries. The tool reads stored pointers and resolves `R_X86_64_RELATIVE`
   and defined, non-TLS, non-IFUNC `R_X86_64_64` targets. An absolute relocation target can identify an image address
   in a fixed-address executable. Entries requiring runtime resolution, conflicting or
   overlapping relocations, and targets without executable file backing are omitted. Existing function exports
   keep their names. This static map does not execute initializers or apply runtime symbol interposition.

   The assembly listing also labels these functions and the TLS descriptor trampoline (`elf_tlsdesc_plt`).
   Look for `; ===== elf_init_array_0` to find the first initializer and `; -> elf_init_array_0` to find
   direct calls and jumps to it. Disassembly restarts at `DT_INIT`, `DT_FINI` and `DT_TLSDESC_PLT` so that
   padding before an entry cannot hide its first instruction. It also restarts at an exported function
   that data before it would hide. Array targets get labels only at decoded
   instruction starts. Existing exports, import slots and stubs keep their names. If the array metadata
   is malformed, the listing skips array labels with a warning. The Ghidra export rejects malformed arrays.

   This mode reads only a local NID database or cache, prints to stdout and cannot be combined with `--symbols-json`
   or `--out`. Without a local database it uses NIDs; `--no-names` skips the database entirely.

   For machine-readable inspection, use `python3 tools/annotate_module.py module.guest.prx --symbols-json --no-names`.
   It prints `imports`, `exports` and `tls_exports` to stdout without running objdump. Each record has an
   `address`, the original `symbol` and its display `name`. Omit `--no-names` and supply `--db` to use a local NID database.

   Local `R_X86_64_IRELATIVE` resolver addresses inside executable file-backed segments get
   `irelative_resolver_<address>` function names unless a function export already names that address.
   These are the resolver functions, not the implementations they return. The tool does not execute them.

   A disassembler that loads the program headers (Ghidra, IDA) does the same segment loading.
4. Log strings near the call confirm which import it is: `strings -t x eboot.elf`, then the `lea` that loads that address.

The same steps work on a module: the code of a firmware module or of one in `sce_module/` gives the library's side of
the contract.

## Comparing measured calls

For two authorized measurements, save one JSON object per line in each capture. For example, a call that
returns the same handle it received could look like this:

```json
{"function":"lookup","args":[{"$handle":7}],"result":{"$handle":7},"thread":"worker"}
```

Run `python3 tools/behavior_replay.py reference.jsonl actual.jsonl`. A consistent change from handle 7 to
handle 12 in the second capture still matches. Give each lifetime a distinct identity. Use `$pointer` for
pointers and JSON `null` for a null pointer.

All comparison modes ignore the top-level `tid` and `time_us` fields. If elapsed time is part of the behavior
you want to compare, record it in both captures in a field such as `elapsed_us`.

The default comparison follows call order. Use `--per-thread` for stable logical thread names when interleaving
can vary, or `--cases` for independent records with unique string `case` IDs. The report gives the first
divergence in each mismatching track. Exit status 0 means the measurements match, 1 means they differ,
and 2 indicates an input or usage error.

For floating-point measurements, `python3 tools/behavior_replay.py reference.jsonl actual.jsonl --atol 0.125`
accepts `1.0` versus `1.125` but reports `1.0` versus `1.25`. The limit is absolute and applies to every
floating-point field, so check that the same tolerance makes sense for all recorded units. Integers still
compare exactly. A change from `1` to `1.0` changes the parsed type and still counts as a divergence.

### Turning an AudioOut capture into a test

The generator accepts a single signed 16-bit stereo stream (format 1). For a successful
`sceAudioOutOpen`, the fourth argument (grain) must be between 1 and 8192 inclusive.
Record Init, Open, Output and Close in
`audio.jsonl`. Tag the successful Open result with `$handle` and reuse that tag for Output and
Close. Use a tagged `$pointer` for a sample buffer or `null` for a null argument.

```sh
python3 tools/behavior_replay.py audio.jsonl --generate audio_case.cpp
```

Inspect the generated calls and result checks before registering the case in CTest. The scaffold
uses the handle returned by the local Open call and substitutes silence for captured sample data.
It cannot check the original audio content. Generation requires a new filename, so use a second path
to compare a fresh scaffold with a hand-edited test.

## Citing it

In the pull request and in the library's [debt](debt/) entry, say:

- Where it came from: the title ID and the call-site addresses (`PPSA03393, 0x76D132`), or the module and firmware
  version (`libSceRtc.sprx, firmware 13.60`).
- What each site showed: "`rsi` points to a 0x2000-byte stack buffer and `rdx` to its capacity, which the title reads
  back as the size".
- What was not verified: "read from disassembly, not measured on a console", "the return value is not read".

Quote only the instructions that show the claim, not whole functions. The code stays generic: a title ID belongs in the
debt entry, never in code or test names.

## Rules

- Work only from dumps of titles and firmware that you own. Never add, attach or link game files, firmware, decrypted
  binaries or keys in the repository, a pull request or an issue.
- Write the implementation from the contract you read (arguments, sizes, values, order, errors), not by translating the
  disassembly instruction by instruction or copying its structure. Rebuild data tables from a public source when one
  exists ([libSceIme](debt/libSceIme.md) rebuilds its codepage checks from Unicode's tables).
- The goal is interoperability: what a title needs from a system library to run. Nothing here is for bypassing
  licence, entitlement or online checks.

## Rechecking an import tracker

To revisit a startup log after updating your checkout, put the observed symbols in a Markdown file such as
`tracker.md`. Use one row per symbol and put any candidate AnyPS5 pull request URLs in the third column.

```markdown
| Symbol | Kind | PR links |
| --- | --- | --- |
| `sceAudioOutOpen` | Function | |
| `example_global` | Data | |
```

Run `python3 tools/import_retest.py tracker.md` from the checkout to inspect its `HEAD`. Pass
`--observed <full-lowercase-commit-id>` to record the revision that produced the log. To include candidate
states, pass `--prs pulls.json` with a saved `gh pr list --state all --json number,state,mergeable,body`
snapshot from the upstream repository. A linked PR absent from that snapshot has unknown status.

Data rows need manual review. A function match describes the source and can still leave some inputs
unimplemented. Rerun startup to confirm whether the original failure is gone.

## Export and NID tools

- `tools/export_gap.py --module <name> --nids <file> --db <nid-db>` lists the console exports an AnyPS5 library does not provide. To read a genstub export table, replace `--nids <file>` with `--export-table <dir>`, where `<dir>` contains `<name>.c`.
- With the console module in ELF format, use `--elf <module.prx>` in place of `--nids <file>`. This compares one module at a time. It reads NID-shaped names from the dynamic exports, including sectionless SCE symbol tables, and ignores imports and other names. An ELF without any matching exports produces an error.
- `tools/stubgen.py --module <name> --nids <file> --db <nid-db> --out <file>` writes an `Export.cpp` skeleton to the named file and prints the matching technical-debt lines. Pass `--td-out <file>` to save those lines separately.
  Keep the input NID list and name database separate from both destinations. The CLI rejects output paths that
  alias an input or each other before writing. Existing output files at distinct paths can be replaced.
- `tools/audit_nid_names.py <database>` audits the hash consistency of a local NID/name database using the stub generator's duplicate handling.
  It reports one selected name per NID. A later name replaces the first when the later name hashes to that NID
  and the earlier name does not. Exit 1 means at least one selected name still fails the hash check.
  For lookups using an existing database, pass `tools/nid_names.py --offline --db <database> --nid <nid>` to prevent downloads.
- `tools/pe_symbol_inventory.py <module>` inventories the code symbols and identity metadata of a PE module without reading samples.
  The `code` ranges are half-open and use RVAs, as do the symbol addresses. Add `image_base` for the preferred
  virtual address. `symbol_source` identifies the COFF table or the export fallback and can name the fallback
  even when no code symbols were found.
- `python3 tools/nid_names.py --from-file symbols.txt --json` computes NIDs for a UTF-8 list without a database.
  Put one symbol name per nonempty line. Repeat `--from-file` for several files or pass `--from-file -` to read stdin.
- `tools/sce_error.py <query>` looks up the SCE error codes defined in `core/libs/prx`. A query is a hexadecimal code,
  a signed decimal code or part of a name: `python3 tools/sce_error.py 0x80020016`,
  `python3 tools/sce_error.py EINVAL --library libkernel`.
  An unknown code lists the libraries that use its facility. `--facilities` lists every facility, and `--conflicts` lists
  names with more than one code and codes with more than one name in a library. Add `--json` for machine-readable output.
  `--facilities` and `--conflicts` are separate report modes and cannot be combined with each other or positional
  queries. `--library` and `--facility` continue to filter either report.
  Name queries are case-insensitive substring searches by default; add `--exact-name` to match a pasted identifier
  exactly, including case. Facility and library filters still apply.
  Save a `--conflicts --json` report and pass it with `--conflicts --baseline <report.json>` to fail only when new
  name-to-code disagreements appear. Same-code aliases remain informational, and moved definitions do not count as new.
- `tools/inspect_self.py <input>` prints the SELF record and inner ELF header metadata as JSON. It does not validate a conversion or decrypt segments.
