# Relinker usage

[**Web converter**](https://boykopovar.github.io/AnyPS5/) - files stay on your device.

The web converter also relinks ELF and fSELF modules directly inside `Media/Modules/` and `Media/Plugins/`, and `.prx`, `.sprx`, `.suprx` and `.debug_prx` modules beside the executable, with the same initialization behavior as the native relinker's `--module-dir` option.

### Browser folder input

Drop one app folder on the page or use **Choose folder**. Both read every file below the folder. A folder cannot be combined with other folders or ZIP archives.

### Browser folder output

The online converter can save Linux output as an uncompressed folder in supported browsers. It does not overwrite an existing destination folder. If conversion fails or is cancelled, it aborts the active file and attempts to remove the newly created output folder. If the browser prevents cleanup, the error names the folder that may contain incomplete files.

### Browser game patches

When converting one app, use **Game patch (optional)** to select one UTF-8 TOML file of up to 1 MiB. The browser uses the same patch parser and byte checks as the command line. Use the original executable file name or the module path relative to the app directory as the patch target. A patch that cannot be applied stops the conversion before packaging the output. The patch stays on your device.

### Browser batch conversion

Select or drop multiple app ZIP archives to convert them into one ZIP bundle. The converter inspects each app separately and puts its executable, libraries and `app0/` files in a numbered folder, so archives with the same filename remain separate. Batch output uses ZIP mode; saving to an uncompressed folder remains available for one Linux app at a time. The 256 MiB memory-download limit applies to the whole bundle, so use **Save ZIP to disk** for larger batches. If a batch is cancelled or any app fails, the converter aborts the incomplete bundle; any cleanup failure is reported instead of offering it as a completed result.

For **Save ZIP to disk**, Cancel is available until the browser starts committing the completed ZIP.

### Browser conversion receipt

Each exported app includes `anyps5-conversion.json` next to the executable. The receipt records the release `tag` and full commit `revision`, the `target`, and whether the Intel translation option was enabled (`toIntel`). A batch ZIP has one receipt in each numbered app folder. The receipt contains no paths or input filenames. The converter also shows the release tag and revision when it finishes. If the release manifest has no valid revision, the receipt records `null` for `revision`.

## Verify a release download

Download the file from the [official AnyPS5 releases](https://github.com/boykopovar/AnyPS5/releases). Under **Assets** for that release, copy the `sha256:` digest next to the exact file name. If the file downloaded successfully, calculate its SHA-256 hash before opening it:

- Windows PowerShell: `Get-FileHash -Algorithm SHA256 -LiteralPath "path\to\downloaded-file"`
- Linux: `sha256sum -- "path/to/downloaded-file"`

- macOS: `shasum -a 256 -- "path/to/downloaded-file"`

Compare the hash with the part after `sha256:`, ignoring letter case. If it differs, discard the file. A matching hash confirms that the file matches the published asset.

If a browser or antivirus blocks the download, leave it blocked. Report the release link, file name, exact warning and the browser or antivirus that showed it. Include the file size in bytes and the hash if the file is available.

## Input and conversion

The relinker accepts both ELF and fSELF for the executable (such as `eboot.bin`) and bundled PRX modules. You can mix the two formats. The relinker detects each file’s format from its contents and reads fSELF directly. It does not extract or decrypt packages.

### fSELF size limit

The relinker rejects an fSELF file if aligning its segments requires more than 64 MiB of padding in total. Segment data does not count toward this limit.

### Where to put the files

Put bundled PRX modules in `sce_module/`, `sce_modules/`, or `prx/` beside the input executable, or under the parent directory selected with `--sce-module-path <path>`.

- `--sce-module-path` accepts absolute paths and paths relative to the current working directory. Give the parent directory, not the `sce_module` directory itself.
- Only files directly inside the module directories are processed.
- Backup copies are skipped with a message, both on the command line and in the online converter. A module counts as a backup when its file name extends the name of another module in the same directory and both have the same SONAME, or, when neither has a SONAME, both export the same module names. Example: a dumper's `libX.prx.esbak` or `libX.prxbak` beside an ELF `libX.prx`. A single `.esbak` beside a SELF container is relinked under the SELF's name: `X.esbak` stands in for `X`, the output is `X.guest.prx`, and excluding `X.esbak` still keeps it out.
- `prx/` can exist together with either `sce_module/` or `sce_modules/`.
- Having both `sce_module/` and `sce_modules/` is an error.
- Having none of the three is an error, unless you give an explicit `--module-dir`.

### Module start-up on Linux, macOS and Windows

If the executable imports `sceKernelLoadStartModule`, a bundled module that neither the executable nor a required module needs is not started at launch. It initializes when the title loads it, with the arguments from `sceKernelLoadStartModule`. Without that import, every bundled module starts at launch. On macOS, loading a deferred module this way has not been run.

### Layout and command

```text
source/
    input.elf
    sce_module/
        <bundled PRX modules>
```

```text
relinker [options] <input> <output>
```

### Dry run

`relinker --dry-run [options] <input> <output>` runs the conversion in memory, including bundled modules, extra executables, import analysis and byte patches.

- It lists every planned output: registry files, needed-library files, patch manifests, Windows diagnostics and Linux desktop metadata.
- It creates no directories, writes no files and changes no permissions. Existing outputs are kept.
- Conversion failures return `2`, as in a normal run.
- The output path is still required because it decides the layout.
- It does not check write access to the destination, and it does not probe filesystem aliases of files that do not exist yet. Only a normal conversion does those checks.
- `--dry-run` conflicts with `--autorun` and `--verify-patches`.

### Module directories without a standard name

An explicit `--module-dir` also works when the module parent has no `sce_module`, `sce_modules` or `prx` directory. For a homebrew bundle with shared libraries beside its executable, use `--module-dir .`. No empty standard directory is needed. A file in a module directory that is an ELF or fSELF but not a module, such as the original `eboot.bin` beside an unwrapped `eboot.elf`, is skipped with a message unless its name ends in a module suffix (`.prx`, `.sprx`, `.suprx` or `.debug_prx`). Without an explicit module directory, the standard-directory requirement remains.

Use `--dry-run-json` in place of `--dry-run` for scripts. A successful conversion plan writes one UTF-8 JSON object to stdout. Progress and warnings go to stderr. Conversion failures keep the dry-run exit code and leave stdout empty. Paths in the plan must be valid UTF-8. A stdout write error exits nonzero and may leave a partial JSON document.

- `schemaVersion` is `1`. Check it before reading other fields.
- `target` is `linux`, `windows` or `macos`.
- `convertedExecutables` and `convertedModules` count the converted executables and shared guest modules. `externalPrxReferences` counts the main executable's external PRX references.
- `outputs` lists the same planned files in the same order as the text dry run. Each entry has an absolute `path` in the host's path syntax and a `kind` of `executable`, `module`, `registry`, `needed-libraries`, `patch-manifest`, `desktop-icon`, `desktop-entry`, `windows-diagnostics` or `other` for an additional output type.

### Needed modules that were not converted

A module the executable needs but that is not converted is looked for under the module parent directory, outside the module directories. A file counts as a match if it is an fSELF container or an `ET_SCE_DYNAMIC` ELF whose name matches, up to the `.prx`, `.sprx`, `.suprx` or `.debug_prx` suffix. Case is ignored with `--windows`, as in the guest module match.

- Each match is reported after the conversion, together with the `--module-dir` that would include it.
- The output still refers to a host library of that name.
- A file that cannot be read is not reported.

### Example commands

Linux output:

```sh
relinker source/input.elf app.elf
```

Windows output:

```sh
relinker --windows source/input.elf app.exe
```

macOS output (x86-64 Mach-O, which runs under Rosetta on Apple silicon):

```sh
relinker --macos source/input.elf eboot
```

The executable and the module libraries carry an ad-hoc code signature that is marked linker-signed, so they run without `codesign` and `strip` re-signs them instead of invalidating them. One `install_name_tool -add_rpath` attempt on the output failed with `larger updated load commands do not fit` because the writer reserves no header padding; other edits were not measured on the output, and a binary with the same signature layout accepted both `-add_rpath` and `-delete_rpath` while staying valid. Signing one again with `codesign -s - -f` or your own identity replaces the signature and drops the linker-signed mark.

Add `--to-intel` for Intel hosts, or `--to-rosetta` for Rosetta. A title that runs under Rosetta on Apple silicon is relinked with `--macos --to-rosetta`.

- `--to-intel` rewrites AMD-specific instructions found in the executable and bundled modules. It cannot translate AMD-specific instructions that a title generates at runtime, so such titles need an AMD host. Without it, the first such instruction on a CPU that lacks it ends the run, and the crash report names the instruction on Linux and Windows. Every relink, with or without a conversion option, replaces the memory forms of the cache flushes CLFLUSH, CLFLUSHOPT and CLWB with NOPs of the same length wherever it scans code; read-only data keeps its flush-shaped bytes. On the host a guest cache flush does nothing the runtime needs, and CLFLUSHOPT and CLWB are absent on many x86 CPUs.
- The output format defaults to Linux ELF whatever the filename is. `.exe` alone does not select Windows.

### Security warning

A converted title is an ordinary program. It runs with your user account's permissions and can read and write whatever your account can. It has none of the console's sandbox. Convert and run only titles and modules you trust. Run them as a separate user, or in a container or virtual machine, to keep them away from your files.

Its executable is also not placed by address space layout randomization:

- **Linux:** loaded at `0x400000` or at the `--linux-fixed-base` address, unless the deprecated `--lazy-binding` keeps it position independent.
- **Windows:** the lowest ELF load page is loaded at the preferred `0x400000` when that range is free, or at the `--windows-fixed-base` address, without `DYNAMIC_BASE`.
- **macOS:** the lowest ELF load page is loaded at `0x400000` or at the `--macos-fixed-base` address; the executable is written without `MH_PIE`. Below 4 GiB (`0x100000000`), the address range after the image stays taken: it is reserved (`__APS5LOW`, no access) up to `__LINKEDIT`, which ends at 4 GiB when it fits below it, so dyld, malloc and Rosetta place their memory above it, as they did when the image itself started at `0x140010000`.

### CPU requirements

Titles run natively, so the host CPU needs the extensions of the PS5's Zen 2 CPU that compiled code uses without checking. Among them are AVX2, FMA, F16C, BMI1, BMI2, LZCNT and MOVBE.

On Linux and Windows, a converted title logs the host CPU's extensions at start-up. If one is absent, it stops before running any title code and names the CPU and the missing extensions ([list](../dev/debt/libkernel.md)).

### Linux system requirements

The Linux system libraries need glibc 2.38 or later and the C++ library of GCC 13 or later (`GLIBCXX_3.4.31`), as in Ubuntu 24.04, Debian 13, Fedora 39 and their later releases. On an older system, such as Ubuntu 22.04, Debian 12 or Fedora 38, none of them loads, and the title stops before it starts with a line such as:

```text
./app.elf: /lib/x86_64-linux-gnu/libc.so.6: version `GLIBC_2.38' not found (required by /path/to/libs/libc.prx)
```

The v0.1.4 and v0.1.5 `prx-linux` archives need glibc 2.43, as in Ubuntu 26.04 and Fedora 44.

The Linux `relinker-<version>` release file is linked statically and also runs on older systems. A browser download has no execute permission, so run `chmod +x relinker-<version>` once.

### Output file collisions

The executable, registry, Windows import diagnostics, icon and desktop entry output files must not refer to the input executable or to a bundled module being converted. This includes hard links and symbolic links.

- These collisions fail before any output is written.
- An existing output file can be replaced if it is separate from those inputs.
- An output path that is an existing directory also fails before any output is written.

On Linux and macOS, replacing a regular output file requires write access to its directory. If creating the temporary file or replacing the old file fails, you get an error. The previous file is never overwritten in place.

On Windows, the relinker writes regular, unencrypted outputs to a temporary file before replacing the destination. A write, flush or close failure preserves the previous output. Replacing a regular file requires write access to the destination and permission to create and replace files in its directory. If a replacement error prevents restoring the original name, the error reports the path where the previous output is retained. If the process is terminated during a write, temporary files or recovery directories beginning with `.anyps5-` can remain beside the destination. Check them for a recoverable previous output before removing them.

## Options

All switches are disabled by default. `unused-filter` defaults to `0`; `--rpath` defaults to `$ORIGIN/libs`.

| Option                        | Effect                                                                                                                                                                                                                                                                                                                                                                                                                                                                      |
|-------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `--help`                      | Print usage to stdout and exit with code `0`; input and output paths are not required.                                                                                                                                                                                                                                                                                                                                                                                      |
| `--version`                  | Print the relinker build revision reported by `git describe` to stdout and exit with code `0`; input and output paths are not required. |
| `--`                          | Treat all remaining arguments as paths, including names that start with `-`. |
| `--windows`                   | Produce a Windows PE executable.                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| `--macos`                     | Produce an x86-64 Mach-O executable, with bundled modules as Mach-O libraries under `app0/`, each in the directory it was found in (`sce_module`, `sce_modules`, `prx` or a `--module-dir`). Conflicts with `--windows`.                                                                                                                                                                                                                                                                                                                                             |
| `--windows-diagnostics`       | Write startup dependency diagnostics to `windows-diagnostics-imports.txt` beside the output executable. Requires `--windows`.                                                                                                                                                                                                                                                                                                                                               |
| `--windows-gui`               | Select the Windows GUI subsystem instead of the console subsystem. Requires `--windows`.                                                                                                                                                                                                                                                                                                                                                                                    |
| `--windows-fixed-base <address>` | Map the lowest ELF load page at this fixed Windows address instead of the preferred `0x400000`, given in decimal or hexadecimal (`0x`). Requires `--windows`, a 64 KiB-aligned address from `0x20000` through `0x7fffffff0000`, and a complete image fitting in the user address space. The main executable has no ASLR or base relocations; an occupied address fails to load. Bundled modules keep their normal placement. |
| `--trace-imports`             | Pass each function import through the libc.prx call tracer, see [tracing system library calls](#tracing-system-library-calls). Windows, Linux and macOS output; conflicts with `--lazy-binding`.                                                                                                                                                                                                                                                                             |
| `--linux-fixed-base <address>` | Load the Linux executable at this fixed address instead of the default `0x400000`, given in decimal or hexadecimal (`0x`): every virtual address of the image is offset by it, so virtual address 0 is placed at the address, as the console places an executable. Requires a 64 KiB-aligned address from `0x10000` through `0x7fffffff0000` that is a multiple of every `PT_LOAD` alignment, and an image that ends in the user address space. The executable is written as `ET_EXEC`, without ASLR, as it is at the default address. Bundled modules keep their normal placement. Conflicts with `--windows`, `--macos` and `--lazy-binding`. |
| `--linux-page-zero-alias` | Linux: when an input `PT_LOAD` has `p_vaddr` 0 and nonzero `p_memsz` and the image is rebased to a non-zero fixed base (`--linux-fixed-base` or the default address), map one page of it at address 0 as well, as an extra `PT_LOAD` sharing the file bytes of that load. If the fixed base is non-zero but no such load exists, the relinker warns and skips the alias. The alias is a private mapping: writes through one address do not appear at the other. The module segment list, image address and segment accounting ignore it. The output only starts when `vm.mmap_min_addr` is 0: the kernel refuses the page-0 mapping otherwise. Conflicts with `--windows` and `--macos`. |
| `--macos-fixed-base <address>` | Map the lowest ELF load page of the macOS executable at this fixed address instead of the default `0x400000`, given in decimal or hexadecimal (`0x`). Requires `--macos`, a 64 KiB-aligned address from `0x20000` through `0x7fffffff0000`, and an image that ends in the macOS user address space. `__PAGEZERO` ends 64 KiB below the address and the Mach-O header occupies those 64 KiB. The executable has no ASLR; an address the process cannot map fails to load. Bundled modules keep their normal placement. |
| `--to-intel`                  | Convert supported AMD-only instructions in the executable and bundled modules. Unsupported instructions, cache flushes with a LOCK prefix or unreachable conversion stubs cause an error.                                                                                                                                                                                                 |
| `--to-rosetta`                | Convert as `--to-intel` does and also lower what Rosetta lacks: ANDN becomes scalar NOT/AND, BLSI, BLSMSK and BLSR become scalar LEA/AND/XOR/NEG sequences, SHLX, SHRX, SARX and RORX become flag-preserving scalar shifts and rotates, BZHI and BEXTR become scalar shift-and-mask sequences, RDSEED becomes RDRAND, XSAVEOPT becomes XSAVE, and RDPID and the ECX of RDTSCP return processor 0. Implies `--to-intel`. Independent of `--macos`: `--macos` alone leaves these instructions as they are. Conflicts with `--windows`. |
| `--rosetta-report-host-features` | With `--to-rosetta`, makes each CPUID site that carries only an operand-size or REX prefix run the real CPUID and set the bits Rosetta executes although it reports them clear (a site with any other prefix, such as GS, keeps the original bits): FMA, MOVBE, XSAVE, OSXSAVE, AVX, F16C and RDRAND in leaf 1 ECX, BMI1, AVX2 and BMI2 in leaf 7 EBX, and LZCNT in leaf 0x80000001 ECX; The flag adds none of ADX, RDSEED, SHA, XSAVEOPT, XSAVEC or AVX-512; those bits keep the value the real CPUID returns. A CPUID site with no movable instruction after it for the jump is kept unchanged. When a required lowering can only use bytes a CPUID trampoline already claimed, the conversion fails instead of dropping that site; convert that input without the flag. An older Rosetta host raises SIGILL for a reported feature where the unchanged CPUID takes its SSE fallback, so use the output only on a tested host. Requires `--to-rosetta`. Conflicts with `--to-avx`. |
| `--to-avx`                    | Convert as `--to-intel` does and also lower what a CPU with AVX but without AVX2 lacks: ANDN, BLSI, BLSMSK, BLSR, SHLX, SHRX, SARX, RORX, BZHI, BEXTR, MULX and RDPID as `--to-rosetta` lowers them, TZCNT and LZCNT become BSF and BSR with a CMOV for a zero source, and MOVBE becomes MOV and BSWAP. VINSERTI128, VEXTRACTI128, VPERM2I128, VPBLENDD, VBROADCASTI128 and the memory forms of VPBROADCASTD and VPBROADCASTQ become their AVX equivalents VINSERTF128, VEXTRACTF128, VPERM2F128, VBLENDPS, VBROADCASTF128, VBROADCASTSS and VBROADCASTSD or VMOVDDUP in place, and 256-bit lane-local integer instructions (additions, logic, compares, packs, unpacks, shuffles within a lane, shifts by an immediate or by an XMM count, VPBLENDVB, VMPSADBW and VPMOVMSKB) run as two 128-bit halves in a stub, and the cross-lane permutes VPERMQ, VPERMPD, VPERMD and VPERMPS, the 256-bit widening moves VPMOVZX and VPMOVSX, the register-source and byte or word broadcasts, the F16C conversions VCVTPH2PS and VCVTPS2PH, the variable shifts (VPSLLVD, VPSLLVQ, VPSRLVD, VPSRLVQ and VPSRAVD) and the gathers run in AVX stubs, as do the FMA forms (PS, SS, PD and SD) of VFMADD, VFMSUB, VFNMADD, VFNMSUB, VFMADDSUB and VFMSUBADD, with one rounding as on an FMA host; an unmasked floating-point exception does not trap there, the result is written and the MXCSR flag set. VPMASKMOVD and VPMASKMOVQ become VMASKMOVPS and VMASKMOVPD, and 256-bit VMOVNTDQA becomes VMOVDQA. The Rosetta workarounds for 256-bit stores, scalar compares, scalar results, masked stores, RDTSCP, XSAVEOPT and RDSEED are not applied. PDEP and PEXT are not lowered yet ([list](../dev/debt/relinker.md)). Implies `--to-intel`. Requires `--macos`, because only the macOS runtime starts without checking the host CPU. |
| `unused-filter=0`             | Keep all imported NID references.                                                                                                                                                                                                                                                                                                                                                                                                                                           |
| `unused-filter=1`             | Filter unused non-PLT imports using control-flow and GOT access analysis, treating address-taken code and exception landing pads as reachable; preserve PLT imports. Exception tables the relinker cannot read cause an error.                                                                                                                                                                                                                                              |
| `unused-filter=2`             | Apply strict unused-import analysis and compact the PLT. Unsupported analysis cases cause an error.                                                                                                                                                                                                                                                                                                                                                                         |
| `--registry`                  | Write `<output-stem>.registry.json` beside the output executable, and `<output-stem>.<module>.registry.json` for each converted bundled module.                                                                                                                                                                                                                                                                                                                             |
| `--rpath <path>`              | Set the system library search path. Quote `$ORIGIN` to prevent shell expansion, for example `--rpath '$ORIGIN/libs'` in Bash or PowerShell. On Linux and macOS every colon-separated entry must be nonempty, and with guest modules each must be absolute or begin with `$ORIGIN`. Windows requires a nonempty ASCII path and supports `$ORIGIN` as the executable directory.                                                                                               |
| `--omit-unavailable-dependencies` | Linux output: leave out a bundled module's dependency that no converted module provides, from which the module imports nothing, and that no `--rpath` directory holds when converting. Every run path directory must exist at that time. Without the switch such a dependency is kept and the conversion prints a note naming it. Use it only when the run path holds every system library: a library found later through `LD_LIBRARY_PATH` is no longer loaded. Cannot be used with `--windows` or `--macos`. |
| `--autorun`                   | Run the output after conversion, print its exit code, and wait for Enter. Set `ANYPS5_AUTORUN_NO_PAUSE=1` to skip the wait. Requires the target OS and prepared runtime layout.                                                                                                                                                                                                                                                                                                                                               |
| `--dry-run`                   | Convert in memory, including bundled modules, extra executables, import analysis and byte patches, and list the planned outputs without creating directories, writing files or changing permissions. Conversion failures return `2`; the output path is still required. Conflicts with `--autorun` and `--verify-patches`.                                                                                                                                                                                                |
| `--sce-module-path <path>`    | Parent of the module directories, not the module directory itself. Default: input file parent; relative input paths resolve from the process working directory. Explicit absolute path: used directly. Explicit relative path (including `.` and `..`): relative to the process working directory. Output path has no effect. Requires one nonempty value; repeats, nonexistent or nondirectory paths, access failures, and combination with `--skip-sce-module` are errors. |
| `--module-dir <dir>`          | Relink the ELF and fSELF modules of a directory under the module parent directory, besides `sce_module`/`sce_modules`/`prx`; outputs keep the relative path. Needed modules are mapped at startup. On Linux, modules in these extra directories initialize when explicitly loaded, with the arguments from `sceKernelLoadStartModule` (for example Unity plugins in `Media/Plugins`), or, with the same arguments, just before a module that needs them and initializes the same way. On Windows, such a module initializes when explicitly loaded, after the modules it needs that initialize the same way (they receive the same start arguments), unless a module outside these directories needs it, directly or through other modules, then it initializes at startup; the first explicit load of any such module also initializes, best effort, the others that a module depends on. On macOS, a module another module or the executable needs initializes at startup. Other modules initialize when loaded. Repeatable; `.` is the parent itself, without the input ELF. Conflicts with `--skip-sce-module`.  |
| `--executable <path>`         | Also convert another executable of the title, which it starts with `sceSystemServiceLoadExec`; the path is relative to the module parent directory, for example `picker/picker.bin`. It is written beside the output, named after the path with `/` replaced by `.` and given the output's extension (`picker.picker.bin.exe`), and uses the same `libs/`, `app0/` and guest modules. It is an error if a guest module converts differently for it. Repeatable. Conflicts with `--skip-sce-module` and `--executable-module`. |
| `--executable-module <name>` | Resolve a bundled module's needed module of this name on the converted executable instead of loading a library, for a module that names the title's own executable as a dependency: the unwrapped executable keeps no module name of its own, so it is given here. The name is compared case-sensitively, with or without a module suffix (`.prx`, `.sprx`, `.suprx`, `.debug_prx`), and must not contain `/`, `\`, `:`, `$` or a line break. Such a module is not loaded as a host library: it is left out of the bundled modules' needed lists, of the libraries they add to the executable (`DT_NEEDED`, `LC_LOAD_DYLIB`) and of the `.needed.json` files written with `--registry`. On Windows the startup code takes the executable's handle with `GetModuleHandleW(NULL)` for it and resolves its imports through the executable's export table; on Linux and macOS the dynamic linker finds them in the executable. Conversion fails when a referenced import from that module that is not weak is not exported by the executable (on Windows an absolute symbol is not exported), when it or the executable's symbol is TLS, when both carry a symbol type and the types differ, when a needed module it matches is a bundled module, when the executable itself needs a library of that name, and when a matched needed module, read as its host library name (`.sprx`, `.suprx` and `.debug_prx` as `.prx`, `libSceSsl2.prx` as `libSceSsl.prx`), is also a host library the output loads: one the executable loads, on Linux and macOS also one any bundled module loads (on Linux `libkernel.prx` for a module with an initializer and `libc.prx` next to `libSceLibcInternal.prx`), and on macOS always `libkernel.prx` and `libc.prx`. A line is printed for each needed module resolved this way, and a warning for a name that matches no needed module. Repeatable. Conflicts with `--skip-sce-module` and `--executable`; not accepted with `--verify-patches`. |
| `--patches <file>`            | Apply the byte patches of this file during conversion, see [game patches](#game-patches). Overrides `relinker-patches.toml` discovery. Conflicts with `--no-patches`. |
| `--no-patches`                | Do not apply patches, and do not load `relinker-patches.toml` from the input directory. |
| `--verify-patches <file>`     | Check a patch file against `<path>` without writing anything, see [game patches](#game-patches). Takes one path and no output path. |
| `--verify-output`             | With `--verify-patches`, treat `<path>` as a converted Linux or Windows output instead of an input executable. |
| `--function-symbol-roots`     | Treat defined function symbols as code entry points instead of trusting their `st_size` ranges during export validation and Windows/macOS code analysis. For modules whose symbol sizes describe different code, such as generated loader companions. Function entries must remain executable and file-backed; data, TLS and unwind ranges keep their checks. The original symbol sizes are preserved. |
| `--skip-sce-module`           | Deprecated. Disable bundled module processing and module directory checks. Conflicts with explicit `--sce-module-path`.                                                                                                                                                                                                                                                                                                                                                     |
| `--exclude-sce-module <file>` | Deprecated. Exclude a bundled module by exact filename, not path. Repeat for multiple files; a missing filename is an error. Conflicts with `--skip-sce-module`.                                                                                                                                                                                                                                                                                                            |
| `--skip-syscall-check`        | Deprecated. Disable syscall scanning in the executable and bundled modules.                                                                                                                                                                                                                                                                                                                                                                                                 |
| `--trap-sdk-syscall-stubs`    | Deprecated. For debugging only. Replace the exact ps5-payload-dev generic and numbered syscall wrapper stubs and the recognized inline mmap/mprotect sequences from SDK libc/mman.c, and the inlined `__syscall6` stubs (`mount`, `nmount`, `unmount`) from SDK libc/mount.c with `UD2`, so unused wrappers do not block relinking. Other syscall instructions still cause an error, except an `int 0x80; ret` between the `int 0x7f; ret` and `int 0x81; ret` entries of a software interrupt table, which is replaced with `UD2` even without this option. If a trapped wrapper runs, it raises an illegal-instruction exception. (Note: the ps5-payload-dev numbered stubs 9, 57, 58 and 191, `link`, `symlink`, `readlink` and `pathconf`, are routed to the libkernel export of the same name and do not require this flag, through the image's import of the function or a `libkernel_sys` import the relinker adds.) |
| `--frame-red-zone`            | Windows only: give leaf functions that keep values below RSP (the System V red zone) a frame, so an exception Windows delivers on a guest thread cannot overwrite them. Covers leaves with a `push rbp; mov rbp, rsp; push ...` prologue, leaves that only push registers, with or without a `sub` allocation after the pushes, and leaves with neither; a prologue or exit shorter than a jump takes in the instructions next to it. In leaves without a frame pointer, RSP is lowered only as far as the leaf reaches below it and their RSP operands are moved with it, in place or, when their encoding cannot hold the moved displacement, in a stub. Function bounds come from the executable's `.eh_frame`, and the relinker stops with an error when it has none. The relinker prints how many it framed and why it skipped the others, and refuses a game patch over a framed site. |
| `--lazy-binding`              | Deprecated. Enable lazy symbol binding instead of eager binding. Incompatible with bundled ELF modules. The Linux executable stays position independent (`ET_DYN`) instead of being placed at `0x400000`. Windows and Linux output only. |

Specify `unused-filter=0|1|2` without `--`, at most once. Unknown options and extra positional arguments are errors. Use `relinker --help` to print the usage syntax to stdout and exit with code `0` without converting files. Invoking `relinker` without arguments prints the usage syntax to stderr and exits with code `1`.

The `--skip-sce-module`, `--exclude-sce-module <file>`, `--skip-syscall-check`, `--lazy-binding` and `--trap-sdk-syscall-stubs` flags are deprecated. If the application runs with these flags enabled, it will be extremely unstable and unsuitable for general use. These flags are only for debugging.

`--trap-sdk-syscall-stubs` is also for debugging. It preserves a runtime failure if a syscall wrapper is called; it does not implement FreeBSD syscalls or make these applications generally safe to run. The ps5-payload-dev numbered syscalls 9 (`link`), 57 (`symlink`), 58 (`readlink`) and 191 (`pathconf`) are routed to the libkernel exports at relink time, through the image's import of the function or a `libkernel_sys` import the relinker adds; a stub is refused, or trapped with this flag, only when the image has no usable import and either has no room for an 8-byte import slot after a writable segment or is a bundled module while `libkernel_sys` is bundled too, since no import of a bundled module is added.

## Game patches

A patch file changes bytes of the input executable or of a bundled module before conversion, for a title that hard-codes a value the host cannot meet. The relinker checks the bytes it replaces, so a patch for another version of the title fails instead of corrupting it. With no patch file the output is unchanged.

The advisor and catalog validator require Python 3.11 or newer. To check a local patch catalog, run:

```sh
python3 tools/suggest_patches.py --catalog <directory> --param-json <sce_sys/param.json> --input <input.elf> --relinker <relinker> [--sce-module-path <directory>] [--module-dir <directory>]... [--executable <path>]... [--skip-sce-module] [--timeout-seconds <seconds>] [--list-verified] [--json]
```

To check every entry in a catalog before sharing it, without app files or a relinker, run:

```sh
python3 tools/validate_patch_catalog.py --catalog <directory>
```

The validator checks the index format, duplicate JSON keys, required and optional fields, relative patch and target paths, patch-file presence, TOML structure, target-hash coverage, and duplicate `id` entries that could match the same title build. Entries with the same `id` and content version may coexist when a shared target has different hashes, making their matches mutually exclusive. To publish a new `revision` for the same build, remove the old entry. An empty `entries` array is valid and reports `0 entries valid`.

Use `--json` to get the per-entry results on stdout with `entries`, `total` and `invalid`. Each entry includes its
one-based index, patch path when available, validation status and error. If the index cannot be read or validated,
the JSON instead contains a top-level `error`.

Add `--summary` to count valid entries with and without declared test evidence and to summarize valid entries by stage and result. An entry counts once in each stage/result bucket, even if it has repeated records in that bucket. Invalid entries are excluded and reported as excluded. These are contributor-provided catalog claims; the summary does not independently verify launch or gameplay. With `--json --summary`, the same counts appear in `evidenceSummary` alongside the existing per-entry results. Without `--summary`, the existing output is unchanged.

The validator reports each invalid entry and exits `2` if any entry is invalid; a valid catalog exits `0`. This is a structural check: the relinker accepts a stricter subset of TOML, and only `relinker --verify-patches` with the title files can establish whether the patch parses and matches those files. The validator does not read target files, download anything, or apply patches.

The advisor reads `titleId` and `contentVersion` from the specified `param.json`, checks the SHA-256 of every file targeted by a candidate patch, then calls the relinker specified by `--relinker` to run `--verify-patches`. A relative path such as `--relinker ./relinker` resolves to that local file. The explicit metadata path also works when `param.json` and the unwrapped ELF files are stored separately. The catalog directory must contain an `index.json` with `format: 1` and an `entries` array. Each entry has `titleId`, `contentVersion`, a relative `patch` path, and `targets` mapping every patch target to its SHA-256. Hexadecimal digests are case-insensitive. For example:

```json
{
  "format": 1,
  "entries": [{
    "titleId": "TEST00001",
    "contentVersion": "01.000.000",
    "patch": "patch.toml",
    "targets": {"Media/Modules/module.prx": "<SHA-256 in hexadecimal>"}
  }]
}
```

Catalog entries may also contain these optional fields. Catalogs without them keep the same behavior and `format: 1`. Older advisor versions reject matching entries containing these fields; use an advisor version that supports them.

| Field | Value |
|-------|-------|
| `id` | Stable patch identifier matching `[a-z0-9][a-z0-9_-]*`. It may be reused for another content version. Verified entries with the same ID for one title and version are rejected. |
| `name` | User-facing name for the whole patch file. |
| `category` | One of `compatibility`, `fps`, `graphics`, `memory` or `other`. |
| `description` | What the patch file changes. |
| `tested` | Nonempty array of test records, described below. |
| `notes` | Limits or instructions for the user. |
| `contributors` | Nonempty array of distinct contributor names. |
| `source` | HTTPS link to the patch's provenance. The advisor only displays it; it does not fetch it. |
| `revision` | Positive integer revision of the patch definition, separate from the app's `contentVersion`. |

`category` describes the patch's area, not whether its effect is a fix or an enhancement; use `description` to explain the effect. `revision` does not select the newest entry automatically. To replace a patch definition with the same `id` for one title and content version, remove the old entry from the catalog. If both revisions verify, the advisor rejects both as duplicate IDs.

`name`, `description` and `notes` are nonempty single-line text when present. They describe the catalog entry as a whole; `name` and `description` inside a patch TOML's `[[patch]]` describe individual byte changes. Each `tested` record requires `stage` (`verification`, `conversion`, `launch` or `gameplay`), `result` (`passed`, `failed` or `partial`) and nonempty single-line `evidence`. Optional `environment` is single-line text, and optional `date` is a calendar date in `YYYY-MM-DD` form. For example:

```json
{
  "tested": [{
    "stage": "verification",
    "result": "passed",
    "environment": "CachyOS Linux",
    "date": "2026-10-26",
    "evidence": "Relinker reported 1 ok, 0 not-checked, 0 mismatch"
  }]
}
```

The advisor validates these fields for matching catalog entries and reports a malformed entry without stopping the remaining entries. It prints metadata only for entries that pass the hash and relinker checks. Test records are contributor-provided claims; the advisor does not independently confirm launch or gameplay evidence.

The advisor validates patch files only for entries matching the requested title and version. It reports and skips a malformed matching entry or a relinker verification error, so another valid entry can still be recommended. Verification times out after 120 seconds per entry by default; use `--timeout-seconds <positive integer>` to change the limit. For synthetic inputs without system modules, use `--skip-sce-module` if conversion also uses it; this option conflicts with `--sce-module-path`. No matching entry or no verified patch exits `1`; invalid input or no verified patch after a relinker error exits `2`. If multiple entries verify, the advisor recommends none because it cannot choose or combine them, and points to `--list-verified` to inspect the matches. The tool does not fetch or apply patches. A recommendation prints `--patches` and the module and executable options to use when converting. Keep catalog patch files outside the input executable's directory to avoid automatic `relinker-patches.toml` discovery.

With `--list-verified`, the advisor prints every entry that passes metadata, hash and relinker checks, in catalog order. Each result includes its catalog number, patch file, target hashes and conversion options. It exits `0` when at least one entry verifies, even if another entry was rejected; with no verified entries, the existing `1` or `2` exit status still applies. Without this option, a single verified entry is recommended and multiple verified entries remain ambiguous. The listing tells users to choose one patch file. It does not combine patch files or apply them during conversion; review the chosen patch before applying it.

Use `--json` for one machine-readable result on stdout. `schemaVersion` is `1` for every result, including errors; consumers should check it before reading other fields. The existing `status`, `entries`, `recommended_entry` and exit codes keep their meanings. Each entry with `status: "verified"` also has `conversion_options`: an array of individual arguments such as `["--patches", "/absolute/catalog/patch.toml", "--skip-sce-module"]`. These are the same options printed by the text mode, in the same order; they do not include the relinker program or input ELF. Relative module paths retain the meaning they had in the advisor invocation. Rejected entries have no conversion options. The array describes one verified patch file, not a combination of entries, and does not apply a patch automatically. Argument parsing errors still use argparse's stderr output and exit status.

The target hashes identify the exact unwrapped files changed by a patch, which might not include the main executable. Different dump tools could produce different bytes for the same title version; the advisor then rejects a patch even if it would work. It has not been confirmed that all dump tools produce identical files. The hashes do not authenticate a catalog or establish that a patch is safe or that the title is fully playable. Use catalogs from sources you trust and review the patch before applying it.

If the patch targets another title executable, pass `--executable <path>` to the advisor for each additional executable, using paths relative to the module parent directory, such as `picker/picker.bin`. The advisor hashes those target files and forwards the same options to `relinker --verify-patches`. Use the same `--executable` options when converting with `--patches`.

`relinker-patches.toml` in the directory of the input executable is loaded automatically and announced as `Patches: <path>`. `--patches <file>` names another file, and `--no-patches` loads none. Each applied patch is reported:

```
Patch: <target> [<name>] va=0x<address> off=0x<offset> <old> -> <new> (<description>)
```

The file is a subset of TOML; any other TOML syntax is an error that names the line. It is UTF-8, with blank lines, `#` comments outside strings, `[[patch]]` entries and `key = value` lines. Integers are decimal or `0x` hexadecimal, strings are double-quoted without escapes, and keys match `[A-Za-z0-9_]+`.

```toml
format = 1

[[patch]]
name        = "pool_size"
target      = "eboot.elf"
va          = 0x1234
type        = "i32"
expected    = 0x10000000
value       = 0x18000000
max         = 0x7f000000
align       = 0x1000
description = "pool size"
```

`format = 1` is required. The top-level keys `relinker_version`, `relinker_commit`, `config`, `config_sha256`, `main_target`, `linux_base`, `settings` and `settings_sha256` are accepted in any file; only `main_target` and `linux_base` are used, by `--verify-output`. Any other top-level key is an error.

| Entry key | Meaning |
|-----------|---------|
| `name` | Optional. A setting name of `[a-z0-9_]`, unique within the file and not one of the reserved top-level key names (`format` and the eight keys above). Shown in the progress line, the manifest and the verify report. |
| `target` | Required. The main executable's file name, or for `--executable` files and bundled modules the path relative to the module parent directory, for example `sce_module/libc.prx`. |
| `va` | Required. The virtual address of the ELF as a disassembler shows it. |
| `output_rva` | Optional, from `0` to `0xffffffff`. Written to the manifest by a `--windows` conversion: the address of the entry's first byte in the PE output, relative to its image base. Used only by `--verify-output`; a conversion ignores it and writes its own. |
| `type` | Optional: `u8 u16 u32 u64 i8 i16 i32 i64`. Then `expected`, `value`, `min`, `max` and `align` are integers, range-checked and written little-endian. Without it, `expected` and `value` are hexadecimal byte strings of the same length. |
| `expected` | Required. The bytes the input must hold. |
| `value` | Required. The bytes to write. |
| `min`, `max`, `align` | Optional, typed entries only; checked against `value`. |
| `description` | Optional. Reported and copied to the manifest. |

x86 `mov r/m64, imm32` and `add`/`sub`/`cmp r/m64, imm32` sign-extend their immediate. To patch a 64-bit field through an imm32 use `type = "i32"`, and add `min` to keep negative values out.

Entries apply in file order. A patch range must lie in the file bytes of one `PT_LOAD` and outside the ELF header and program header table. The conversion fails before writing any output if bytes differ from `expected`, a range is not valid, two entries overlap, a target matches no file or more than one file, or a range overlaps bytes the relinker itself rewrites (`--to-intel` replacements and trampolines, relinker patches, syscall traps) or bytes that a relocation of the file writes (4 for `R_X86_64_32` and `R_X86_64_PC32`, 16 for `R_X86_64_TLSDESC`, 8 for the others).

A PLT stub of the executable or of a bundled module that no longer starts with the linked `jmp` through its GOT entry is reported during the conversion, because the import of that entry is not called through it:

```
Replaced PLT stub: [<target>] va=0x<address> <linked> -> <found> [(jump to 0x<address>)]; import <NID> is not called through it; a --patches entry with expected = "<found>" and value = "<linked>" restores the linked stub
```

`<target>` is the module's patch target and is left out for the executable. The bytes are the 6-byte jump, or the whole 16-byte stub when its `push` and `jmp` to the PLT header differ as well. The conversion is otherwise unchanged and converts the replacement as it is. A table in which no stub is linked that way is not reported. When a syscall instruction is refused in the code such a stub jumps to, before that code's first return or jump, the error names the stub. Restoring the stub leaves that code unreferenced but still scanned, so a second entry has to overwrite it before the file converts.

When at least one patch is applied, `<output-stem>.patches.toml` is written beside the output. It lists every applied entry for every converted file, with `main_target`, `linux_base` (the address a Linux `ET_EXEC` output is placed at) and `config` (the patch file path in forward-slash form, reduced to its file name when the path holds a `"`, backslash or control character; the conversion fails before writing any output when even that cannot be held); typed entries keep their `type`, integers and `min`, `max` and `align`, and `--patches` accepts it to reproduce the conversion. The manifest must not replace the patch file it was read from.

`--verify-patches <file> <path>` writes nothing and exits `0` when no entry is a mismatch. Without `--verify-output`, `<path>` is the input executable of any type, modules are found as in a conversion (module options and `--executable` apply), and each entry is `applicable` (the input holds `expected`) or `mismatch`. A target that matches nothing is an error that suggests `--verify-output`.

With `--verify-output`, `<path>` is a converted Linux ELF or Windows PE; Mach-O outputs are refused. The file must have `main_target`, so verify the generated manifest, not a hand-written file. Entries are checked at their `va` plus the manifest's `linux_base` in an `ET_EXEC` output, which requires `linux_base`; an `ET_DYN` output, from `--lazy-binding`, requires a manifest without it. In a PE output, which also requires a manifest without `linux_base`, each entry is checked at its `output_rva`, which every checked entry must have; bytes of a section past its file data are the zeros the loader maps there, and the report says when a range holds only such bytes. The entry whose target is `main_target` is checked against `<path>`, and entries for the `--executable` strings given are checked against the output file derived as in a conversion; an entry holding `value` is `applied`. Every other entry is `not-checked (module, or executable not named with --executable)`, including a mistyped module target. Two targets with the same name, such as an `--executable` equal to `main_target`, are an `ambiguous patch target` error. Module discovery options are rejected with `--verify-output`.

Verify mode rejects the conversion options (`--windows`, `--macos`, `--to-intel`, `--rpath`, `--patches`, `--no-patches` and the like) and a second path.

## Runtime layout

The Windows executable has no `DYNAMIC_BASE` and prefers to load with its lowest ELF load page at `0x400000`, where Ruffle (PPSA68091), VLC (PPSA85300) and XPSemu (PPSA97358) expect their image when they read their `app0/imports.txt`; the PE headers occupy the preceding 64 KiB (preferred base `0x3f0000`). Relocations are kept, so Windows can relocate it if that range is taken. When the executable requires an exact address, use `relinker --windows --windows-fixed-base <address> source/input.elf app.exe`, which maps the lowest ELF load page at that address without relocations, so an occupied address fails to load. Modules keep `DYNAMIC_BASE`. This option does not change macOS output.

macOS output places the lowest ELF load page at `0x400000` without an option, where Ruffle (PPSA68091), VLC (PPSA85300) and XPSemu (PPSA97358) expect their image when they read their `app0/imports.txt`; `--macos-fixed-base` selects another address. Linux output places virtual address 0 at `0x400000` without an option, inside the 40-bit window that a title's own `sceLibcMspaceCreate` checks; `--linux-fixed-base` selects another address, and with `--lazy-binding` the executable stays position independent.

The `--linux-fixed-base` and `--macos-fixed-base` addresses also apply to executables selected with `--executable`; `--windows-fixed-base` applies only to the main executable, and the others keep the preferred base with relocations. Bundled PRX modules are not rebased.

Paths are relative to the output executable:

```text
app.elf (Linux) or app.exe (Windows)
libs/
    *.prx
app0/
    <app resources>
    eboot.bin
    sce_module/
        <converted modules>
```

On Windows, a title that launches a child process can fail if its working directory is too long.
The launcher tries the directory's 8.3 short name when the ordinary path exceeds 258 characters.
If the log reports a `GetShortPathNameW of the launch directory` error or says the 8.3 name is
still too long, stage the converted title under a shorter root such as `C:\games` and keep its
resources and libraries in the same relative layout.

Use `sce_modules/` or `prx/` instead of `sce_module/` if that is the input directory name. Relinker preserves each module's directory under `app0/` and prints its exact path. Place app resources in `app0/` separately, including the title's original `eboot.bin`: titles test `/app0/eboot.bin` to find their own directory, as it is always present on the console (ProsperoTV, ProsperoRadio, ProsperoLight and ProsperoLichess fall back to an empty `/data/homebrew/<title id>` and fail to load their fonts without it). Only the converted executable runs. On Linux, a symbolic link inside the `app0/` tree is listed with the type of the file or directory it points to, so a linked directory is walked like a real one. Links inside a linked directory whose target is outside `app0/` keep the link type; for nested trees, link only the top-level entries or use copies or hard links. Copy the built system libraries from `build/core/libs/libs/*.prx` into `libs/`; use libraries built for the target OS. A custom `--rpath` changes the system library location.

Some applications also need their original `app0/sce_sys/param.json` at runtime. AnyPS5 reads this file for the title ID and display name; it must contain a non-empty `titleId` string and a non-empty `localizedParameters` object with a language entry that has a non-empty `titleName`. It selects the entry named by `defaultLanguage` (inside `localizedParameters`, or at the top level); if that entry is absent, it tries `en-US`, then the first object-valued language entry. Preserve the values from the title's own metadata and place the file under the same `app0/` directory as the other app resources. At startup, its presence in the working directory creates `data/homebrew/` and `mnt/sandbox/<titleId>_000/`, which homebrew looks for on `/data/homebrew` and `/mnt/sandbox`; a non-zero `downloadDataSize` also creates `download0/`. Without `param.json`, AnyPS5 reads `app0/sce_sys/param.sfo` (`TITLE`, `TITLE_ID` and `DOWNLOAD_DATA_SIZE`) instead, with the same effect on these directories; without either file, none of them is created. If both are missing or the one read is invalid, metadata calls such as title/window setup can fail with a `param.json` or `param.sfo` error.

Resources can also be packed into `app0.zar` beside `app0/`, a [ZArchive](https://github.com/Exzap/ZArchive) whose root is the `app0/` directory. A file present in `app0/` is read from there. Other files are read from the archive. Keep the executable, `sce_module/` and `sce_sys/` in `app0/`. Directory listings combine loose and archived entries, with loose entries taking precedence when names match. Archive reads work through `sceKernelOpen`/`open`, the read, seek and stat calls on its descriptors, `sceKernelStat`, the APR file reads (`sceKernelAprResolveFilepathsToIds` and the read commands), `fopen` for reading, `access` and `sceNgs2ParseWaveformFile`. Opening an archived file for writing fails. See [technical debt](../dev/debt/libkernel.md) for other limitations. An archive that cannot be opened stops the title at its first file access.

For bundled title modules, use the `.guest.prx` files the relinker writes into `app0/` and lists in the layout it prints. `libs/` is for AnyPS5 system libraries, not the original PS5 `.prx` files. Placing an original PS5 module in `libs/` on Windows makes Windows try to load it as a DLL and can fail with error 193 (not a valid Win32 application). A module the title loads while it runs that was not relinked, such as one in a directory not given to `--module-dir`, is not loaded either: the title gets an error and continues, and the runtime prints `[module] dlopen: <path> was not relinked: ...` once for each file. Relink that module's directory with `--module-dir <dir>`.

On Windows, a self-built `libs/` also needs `libgcc_s_seh-1.dll`, `libstdc++-6.dll` and `libwinpthread-1.dll` from the `mingw64/bin` directory of the toolchain that built the libraries; the release archives already contain them. The libraries are loaded without searching `PATH`, so a copy elsewhere on the system is not used, and a library that needs one of them fails with error 126 (the specified module could not be found) although its `.prx` file is present. With `APS5_MIMALLOC` present in the environment, even with an empty value or `0`, the title loads `mimalloc.dll` and `mimalloc-redirect.dll` from `libs/` and allocates through mimalloc. Copy both from `build/core/libs/libs`; the release archives contain them. Without them the title keeps the C runtime's heap and prints nothing.

On Linux and macOS, `APS5_MIMALLOC=1` enables mimalloc. An unset or empty value, `0`, `false`, `off` or `no` disables it. The words are case-insensitive. Other nonempty values enable it. Unset `APS5_MIMALLOC` to disable it on every platform.

On macOS, when mimalloc is enabled, the title starts again at once with `libmimalloc.dylib` from `libs/` loaded and allocates through mimalloc; the self-built `build/core/libs/libs` already contains it. Without the file the title keeps the system allocator and prints nothing.

On Linux, when mimalloc is enabled, the title starts again at once with `libmimalloc.so` from `libs/` in `LD_PRELOAD` and allocates through mimalloc; the release archives and the self-built `build/core/libs/libs` contain it. Without the file the title keeps the system allocator and prints nothing. A `libs/` path with a space or a colon cannot be listed in `LD_PRELOAD`: the title then prints one line and keeps the system allocator. After the restart `APS5_MIMALLOC` and `LD_PRELOAD` stay set, so the title's own environment and every process it starts carry them. mimalloc keeps more memory than the system allocator: in PPSA21564 about 0.9 GiB less host memory was available with it.

On Windows, direct memory (`sceKernelAllocateDirectMemory`, up to 13824 MiB per title) is committed when the title maps it, not when the title allocates it or first uses its pages. The system commit limit (installed memory plus page file size, the second value of Committed in Task Manager) must cover the mapped direct memory together with all other committed memory. Otherwise `sceKernelMapDirectMemory` throws `replace guest placeholder with resident direct memory` with the Windows error (`commit direct memory pages` when a page is mapped at a second address, `keep unmapped direct memory` when it is unmapped); enlarge the page file or close other applications.

On Linux, when the Vulkan driver imports dma-buf memory (not the NVIDIA proprietary driver), shared direct memory is imported through `/dev/udmabuf`, and the user who runs the app needs read-write access to it. Many distributions create it as `root:kvm` with mode `0660`: add the user to the `kvm` group and log in again (an ACL such as `setfacl -m u:$USER:rw /dev/udmabuf` lasts until the next reboot). Without access, startup prints `[gpu] open /dev/udmabuf: Permission denied`, these ranges are copied instead of imported, and GPU stores to them through FLAT/GLOBAL addresses fail with `BDA access failed`. A range larger than 64 MiB is imported as one sparse buffer over 64 MiB udmabuf buffers when the device binds sparse memory (RADV, ANV). Without sparse binding, or when the device's sparse block size is larger than 64 KiB, ranges above udmabuf's `size_limit_mb` (64 MiB by default) are copied as well.

Linux:

```sh
./app.elf
```

The relinker writes `app.elf` and each `Executable file:` it lists with execute permission. A copy that lost its file mode, such as a browser download, needs `chmod +x` on each of them first; without it a title that starts another executable stops with `sceSystemServiceLoadExec: execv failed: Permission denied`.

Windows PowerShell:

```powershell
.\app.exe
```

A Windows executable started without a standard output or error handle, such as a `--windows-gui` build started from Explorer, writes that output to `anyps5.log` beside it, replacing the previous run's file. Without write access to that directory it runs without the log.

### Display resolution and window size

The app chooses its video-output resolution; AnyPS5 uses that mode for rendering. The display window can be resized or switched to fullscreen, which scales the presented image to fit the window. F11 switches between window and fullscreen and returns the window to the size it had before. Set `ANYPS5_FULLSCREEN` to `1` or `borderless` to open the window fullscreen at the desktop resolution from the start, or to `0` or `windowed` (the default) to keep it windowed. Any other non-empty value, such as `true` or `yes`, still opens it fullscreen as before, and a warning on stderr names the value. Fullscreen goes to the display the window is on, which is the one `ANYPS5_DISPLAY_INDEX` selects at start. The mouse cursor is hidden while the window is fullscreen unless the app has opened a mouse; with `APS5_NO_PAD_INPUT` set it is hidden either way. F2 switches the window to borderless windowed: no title bar or borders, sized to cover the display it is on. Borderless is not exclusive fullscreen, so the display keeps its mode. On Wayland the compositor places windows, so the window becomes fullscreen instead. Pressing F2 again returns the window to its normal size and position, and F11 leaves borderless first. Set `ANYPS5_WINDOW_MODE` to `borderless` to start borderless; any other value, or unset, starts a normal window. A fullscreen start from `ANYPS5_FULLSCREEN` takes precedence over `ANYPS5_WINDOW_MODE`. Set `ANYPS5_WINDOW_SIZE` to `<width>x<height>`, such as `1920x1080`, to open the window at that size instead of 60 % of the display; a value that is not two whole numbers from 1 to 16384 joined by `x` keeps the default size, and a warning on stderr says so. Changing the window size does not change the app's render resolution. The only host setting that changes the resolution an app reads is `APS5_OUTPUT_RESOLUTION`, described below; otherwise AnyPS5 provides no render-resolution override, so use an app's own display setting when it offers one.

Set `ANYPS5_ASPECT=stretch` to fill the window, or the screen in fullscreen, with the presented image, for example on an ultrawide display, instead of keeping the app's aspect ratio with black bars. The image is then scaled separately along each axis, so it looks wider or taller than the app drew it. On Windows, a window resized by its edges is no longer held to the app's aspect ratio. Mouse motion is scaled along each axis to match the picture. With `ANYPS5_UPSCALE=fsr`, EASU scales each axis to the window; when the window is larger than the display buffer on one axis and smaller on the other, it also shrinks the smaller one.

Set `ANYPS5_ASPECT=native` to center the display buffer at its own size when it fits. For example, a 1920×1080 display buffer occupies the central 1920×1080 pixels of a 3840×2160 window, with black borders. A smaller window scales the buffer down proportionally to fit. This mode also leaves FSR inactive. Unset, empty or `keep` fits the display buffer to the window while keeping its aspect ratio. An unknown value stops the app with an error that names the variable. F12 screenshots keep the display buffer's own size in all three modes.

`APS5_OUTPUT_RESOLUTION=<width>x<height>`, for example `APS5_OUTPUT_RESOLUTION=1920x1080`, makes the app's video output status report class 2 (3840×2160) when the width is at least 2560 and the height at least 1440, and class 1 (1920×1080) otherwise, instead of using the class of the display's current mode. For example, 2560×1440 (a standard 1440p mode) and 3440×1440 (an ultrawide mode) select class 2; 2560×1080 and 3840×1080 select class 1. The input numbers must be positive integers separated by `x` or `X`. An empty value is the same as an unset one; any other value stops the app with an error that names the variable.

`ANYPS5_DISPLAY_INDEX=<n>` opens the window centred on display `n`, counted from 0 in the order SDL lists the displays. Unset, the first display is used. A value that is not the index of a connected display, including an empty value, stops the app at start with an error that names the variable.

On Linux, set `ANYPS5_HEADLESS=1` to present without creating a visible Vulkan window. This requires SDL's offscreen video driver and the Vulkan `VK_EXT_headless_surface` extension.

On Linux, the bundled SDL2 requests server-side window decorations when the Wayland compositor advertises xdg-decoration. Compositors without xdg-decoration, including GNOME, use libdecor when it is available. If libdecor fails to configure the window within three seconds, AnyPS5 retries with xdg-shell. The retry can open without decorations, and startup reports an error if the compositor fails to configure that window too. Set `SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR=0` to disable libdecor, `SDL_VIDEO_WAYLAND_PREFER_LIBDECOR=1` to try it first, or `SDL_VIDEODRIVER=x11` to select X11 or XWayland.

### Settings file

Create `anyps5-settings.ini` beside the converted app's executable to keep its display settings, so you do not have to set environment variables at each start:

```ini
# Fullscreen with FSR upscaling
ANYPS5_FULLSCREEN=1
ANYPS5_UPSCALE=fsr
```

The file accepts `ANYPS5_FULLSCREEN`, `ANYPS5_WINDOW_MODE`, `ANYPS5_WINDOW_SIZE`, `ANYPS5_DISPLAY_INDEX`, `ANYPS5_ASPECT`, `ANYPS5_UPSCALE`, `ANYPS5_FSR_SHARPNESS` and `APS5_OUTPUT_RESOLUTION`, one `NAME=value` per line, each at most once. The values are the same as for the [environment variables](#display-resolution-and-window-size) and the [upscaling settings](#upscaling). `#` or `;` starts a comment. Save the file as UTF-8.

- A variable that is already set in the environment wins over the file.
- The file is read once, when the app starts, so a change applies at the next start. A program that the app starts inherits the values, so it reports them as already set and does not see an edit made while the app runs.
- An unknown name, a repeated name, a missing value or any other invalid line stops the app at start with an error that names the file and the line. Values are not checked at that point: a wrong value has the same effect as in the environment variable.
- `APS5_OUTPUT_RESOLUTION` only sets the display class that the app is told about. The app chooses its own render size and can ignore it.

When the file is loaded, the app writes a line such as `[settings] anyps5-settings.ini: ANYPS5_FULLSCREEN=1 applied, ANYPS5_UPSCALE already set` to standard error, which a `--windows-gui` build started from Explorer writes to `anyps5.log`. If that line is missing, check that the file is beside the executable and that Windows did not save it as `anyps5-settings.ini.txt`.

### Pausing the display

Set `ANYPS5_PAUSE_KEY` to an SDL key name such as `F9` or `Pause` (the names `anyps5-input.ini` uses) to hold the game with that key: press it in the display window to pause and again to resume. Set `ANYPS5_PAUSE_ON_FOCUS_LOSS=1` to pause while the display window has lost focus or is minimized and resume when it regains focus; the two can be combined, and a pause from the key survives a focus round trip. Both are off when unset. Pick a key no pad action uses, since the key still reaches the pad mapping. An invalid value stops the game at its first video-out use with an error that names the variable. Each change prints one line on stderr, with the paused time on resume.

This is a host-side hold, not a freeze of the title. While paused AnyPS5 stops taking flips off the queue, so a title that waits on its flips stops once the queue is full (`sceVideoOutSubmitFlip` waits up to 60 s for room, as it does for a slow display, then returns the queue-full error; it does not wait longer while paused), and the main audio output and the AudioOut2 main mix play silence in place of the title's samples. The title's threads keep running: one that does not depend on flips, such as a simulation or loading thread, keeps working, vblank events keep arriving, and the title's clocks keep advancing, so a title that measures elapsed time sees the whole pause as one long frame on resume. The controller's own speaker and haptics and the microphone are not touched. `APS5_STALL_WATCHDOG_SECS`, when set, can fire during a long pause, because a GPU wait that only a held flip would release does not progress. A window that starts without focus is not paused until its first focus event. These limits are in the [libSceVideoOut technical debt](../dev/debt/libSceVideoOut.md).

### VR compatibility

AnyPS5 does not currently support PS VR2 headsets or PC VR headsets connected through an OpenXR runtime. It does not provide headset tracking, stereoscopic output or reprojection. A VR title may skip its headset setup when no device is detected, but that does not mean its VR gameplay is supported.

### Controller input for test runs

Set `APS5_PAD_INPUT_FILE` to an absolute path before launching the application to enable controller pulses from a local command file. Once the application is reading controller input, send a button with the helper from the repository root:

```sh
APS5_PAD_INPUT_FILE=/tmp/anyps5-pad ./app.elf
python3 tools/pad_input.py /tmp/anyps5-pad cross
python3 tools/pad_input.py /tmp/anyps5-pad down --hold-ms 500
python3 tools/pad_input.py /tmp/anyps5-pad release
python3 tools/pad_input.py /tmp/anyps5-pad release --left-stick 128 0 --hold-ms 2000
python3 tools/pad_input.py /tmp/anyps5-pad cross --left-stick 255 128 --right-stick 0 128
python3 tools/pad_input.py /tmp/anyps5-pad touch-right
python3 tools/pad_input.py /tmp/anyps5-pad l1+r1
```

For timed button sequences, see [Controller timelines](INPUT_MAPPING.md#controller-timelines).

Run the helper in a second terminal. Commands are polled at most every 100 ms during controller reads, and their buttons add to physical controller input. A press lasts 300 ms by default, starting when the application reads it, and releases automatically; `--hold-ms` accepts 1–5000 ms. `--left-stick X Y` and `--right-stick X Y` hold the sticks for the same time: each axis is 0-255, 128 is the centre, X grows to the right and Y grows downward. While such a command is active both sticks come from it instead of the physical controller, and a stick that was not named stays centred. `touch-left` and `touch-right` press the touchpad with a finger on its left or right half, as the `TouchLeft` and `TouchRight` keys do; in the command file they are bits `0x200000` and `0x400000` of the button field. Button names joined by `+`, such as `l1+r1`, are pressed together in one command; `release` cannot be joined. Wait for the application to observe a release before sending another press. The file holds only the latest command; rapid commands can replace one another. On POSIX, replacing an existing command file retains its permission mode; a privileged helper also retains its owner and group so the user running the app can still read it. Commands left over when the application first reads the controller are ignored. Without the environment variable, file input is disabled.

Set `APS5_NO_PAD_INPUT` to any value, an empty one included, to make the window ignore its keyboard and mouse events. The keyboard and mouse bindings, the mouse stick and the window keys (F10, F11 and F12 among them) then do nothing, a title that reads the console mouse or keyboard gets no input from them, and the pointer is not captured. Dialogs that AnyPS5 draws still accept the keyboard and mouse, and its text entry still accepts the keyboard. Controllers and the `APS5_PAD_INPUT_FILE` commands are not affected.

On Windows, AnyPS5 disables SDL's DirectInput controller backend by default. Set `SDL_DIRECTINPUT_ENABLED=1` to enable it for controllers that need DirectInput. Windows Gaming Input is enabled by default. Set `APS5_NO_WGI` to any value to disable it when the video output driver starts. An explicit `SDL_JOYSTICK_WGI` setting takes precedence, so `SDL_JOYSTICK_WGI=1` keeps it enabled.

### Host microphone selection

By default, `libSceAudioIn` captures from SDL's default host input device. Set `ANYPS5_AUDIO_IN_DEVICE` to an exact capture-device name reported by SDL to select another microphone. An unset or empty value, or `default`, keeps SDL's default. If the selected name is missing, appears more than once, or cannot be opened, the app's AudioIn open call returns the invalid-device error `0x8026010F`; AnyPS5 does not silently switch to another microphone. SDL2 identifies capture devices by name, so duplicate names cannot be selected individually. The setting is read each time the app opens an AudioIn port.

```sh
ANYPS5_AUDIO_IN_DEVICE="USB Microphone" ./app.elf
```

### Controller vibration strength

Set `ANYPS5_RUMBLE` to a whole number from `0` to `100` to scale how strongly the app's vibration reaches your controller. `100`, which is also the value when the variable is unset, passes the vibration exactly as the app asks. `0` turns vibration off: the motors never receive a nonzero request, and a rumble that was running is stopped. Values in between scale the motor strength by that percentage and apply to every connected controller.

```sh
ANYPS5_RUMBLE=50 ./app.elf
ANYPS5_RUMBLE=0 ./app.elf
```

The setting covers the rumble motors, the impulse-trigger rumble of controllers that have it, and the vibration an app plays as audio, both when it is played on a DualSense's own sound card and when it is turned into motor rumble. It does not change DualSense adaptive trigger effects (resistance and trigger vibration profiles), which still reach the controller as the app sends them. A value that is empty, signed, fractional or above 100 stops the app at start with an error naming `ANYPS5_RUMBLE`.

This is a host-side comfort setting, not console behaviour: it is applied by AnyPS5 between the app and your controller, it is read once at start, and there is no hotkey or overlay entry for it. It is not a model of any console setting.

### Vibration while the window has no focus

By default the controller stops vibrating while the AnyPS5 window has no focus, and vibrates again with the next pulse when the focus returns. Set `ANYPS5_RUMBLE_ON_FOCUS_LOSS=0` to keep vibration on while the window is in the background. Only the vibration motors are affected: the light bar and the controller's state are not changed, and identify pulses still work while the window has focus. Any value other than `0` or `1` stops the app at start with an error naming the variable.

### Controller connection and user 0

By default port 0 stays connected and the first user stays logged in even when the only controller is removed, so the app keeps reading the last state and never learns the pad is gone. Set `ANYPS5_PAD_PORT0_STATE=controller` to make the app see the controller instead:

```sh
ANYPS5_PAD_PORT0_STATE=controller ./app.elf
```

With `controller`, removing the controller bound to Player 1 makes the app see a disconnected pad with zeroed input, and user 0 logs out; plugging it back in connects the pad and logs the user in again. A change is applied only after the controller has stayed away or present for 500 ms, so the app ignores brief cable disconnections. Keyboard and mouse do not count as a controller in this mode: while no controller is bound to Player 1, their input is not given to the app. The value `default`, or leaving the variable unset, keeps the behaviour above. Any other value, including an empty one, stops the app when video output starts, with an error that names `ANYPS5_PAD_PORT0_STATE`.

Only port 0 and user 0 follow the controller. Players 2 to 4 keep reporting the state they had before.

### Controller identification pulse

Set `ANYPS5_PAD_IDENTIFY` to feel which physical controller is which player. `off`, the default, sends nothing. `connect` sends a short pattern to a controller when it is bound to a player slot: one pulse for player 1, two for player 2, up to four for player 4. `always` also sends the same pattern again every 30 seconds while the app is not sending vibration commands. The pattern starts once the app has sent no vibration commands for 500 ms. If the app sends a vibration command, the rest of the pattern stops at once and the app's vibration is sent as usual. The pattern is scaled by `ANYPS5_RUMBLE`, and a value of `0` sends nothing. A controller without rumble support logs one line and gets no pulse. The keyboard and mouse never get a pulse. A value other than `off`, `connect` or `always`, including an empty one, stops the app at start with an error naming the variable.

```sh
ANYPS5_PAD_IDENTIFY=connect ./app.elf
```

This is a host-side convenience, not console behaviour: the app does not send these pulses. The pulse timing and strength were chosen by AnyPS5 and have not been measured against real controllers.

### Video-out and pad telemetry

Set `APS5_VIDEOOUT_TELEMETRY_DIR` to a directory before launching the application to write the run's presents and pad changes to `<directory>/videoout.jsonl`, one JSON object per line, appended when the file already exists. Every line starts with `"v":1`, the host's steady-clock nanoseconds in `t_ns` and the event name in `ev`. A run starts with a `contract` line, `{"v":1,"t_ns":<ns>,"ev":"contract","contract":"v1-pad","commit":"<12 hex>","pid":<pid>,"prx":"libSceVideoOut"}`: `commit` is the source commit the libraries were built from (`unknown` when Git was not found at configuration) and `pid` tells apart the runs that appended to the same file. A `pad` line is written when the pad state the title reads changes in its buttons, sticks or triggers, `{"v":1,"t_ns":<ns>,"ev":"pad","n":<present>,"buttons":<bits>,"sticks":[<left x>,<left y>,<right x>,<right y>],"triggers":[<L2>,<R2>]}`, where `n` is the number of presents completed when the change was published, the count the window title shows. `buttons` is the button bit field in decimal, stick axes run 0-255 with 128 at the centre, and both triggers run 0-255. Motion, touch and the device kind are not compared, so a run that only moves the controller writes no `pad` line. The state a `pad` line reports is the controller and keyboard/mouse input read through SDL; input fed by `APS5_PAD_INPUT_FILE` is applied later, in `libScePad`, so a scripted run writes no `pad` line. A `present` line is written after the first present and every 30 presents after that, `{"v":1,"t_ns":<ns>,"ev":"present","n":<present>,"fps":<rate>}`, with the count and rate the window title shows. A background thread writes the lines and the title is not waited for: when it falls behind, the line is dropped and a `drops` line with the number dropped so far, `{"v":1,"t_ns":<ns>,"ev":"drops","dropped":<count>}`, is written every ten seconds while the count grows, and once at a normal exit, only when lines were dropped; an exit that skips static destructors writes no last line. A pad line the full queue refused counts as dropped even though a later publish writes the change. Without the variable no file is opened and no thread is started; an empty value is the same as an unset one, and a directory that cannot be written stops the title when video output starts, with an error naming the file.

To measure completed guest flip cadence, set `APS5_VIDEOOUT_FLIP_TIMING=FIRST:COUNT` and use a fresh `APS5_VIDEOOUT_TELEMETRY_DIR` for each run. For example, `601:600` records flips 601 through 1200. The first flip number is positive and the count is 2–100000. The capture uses the first main output that completes a flip. The contract adds `flip_start` and `flip_count`, and each `flip_complete` line gives the completion sequence `n`, output `generation`, and completion time `process_us` in microseconds since process start on the guest's process clock, which `APS5_TIME_SCALE` scales and which stands still while the guest clock is paused. The guest flip status can hold an earlier time, the one of the vblank the flip was shown at. Adjacent `process_us` values measure the interval between completed flips, including cleared frames.

Use one ordered, contiguous sequence covering the contract’s entire window in a single generation. Missing records indicate an incomplete capture, for example after a queue drop, output reopen, or early exit. Use the existing `drops` event to inspect lost telemetry records.

### Controller-speaker fallback audio

Set `APS5_PAD_SPEAKER_FALLBACK_DB` before launching the application to change the gain for AudioOut2 controller-speaker ports that are folded into the main stereo output when no controller speaker is present. The value is read once when a title creates its AudioOut2 context. The default is `0` dB, which leaves the mix unchanged. It accepts a number from `-60` to `0`, or `mute`, `off` or `-inf` for silence, with surrounding whitespace ignored. Any other value, including an empty one, an out-of-range number, a non-finite number or trailing text, stops the title with an error naming the variable and the value. It does not affect main-mix ports or a real controller speaker, and it does not apply to the legacy AudioOut controller-speaker port.

A title that plays a sound on both a main port and a controller-speaker port keeps the main-port copy when the fallback is muted. That copy follows the title's own volume settings, while the controller-speaker copy may not.

### System fonts

Leave `ANYPS5_SYSTEM_FONTS` unset to enable system font lookup. For each face in a system font set, AnyPS5 first checks `anyps5-fonts/` beside the output executable. It prefers the console file under its original name (such as `SST-Roman.otf`, `SST-Bold.otf` or `SSTJpPro-Regular.otf`), then the matching Noto file.

If neither file is there, AnyPS5 checks specific system fonts such as Arial on Windows and macOS. To use Noto on those platforms, put the files in `anyps5-fonts/` or the directory specified by `ANYPS5_SYSTEM_FONTS`. On Linux, AnyPS5 also searches standard package directories for Noto files when the variable is unset.

Setting `ANYPS5_SYSTEM_FONTS` restricts the search to that directory. It replaces `anyps5-fonts/` and disables the installed font search. AnyPS5 does not search subdirectories.

On Arch Linux, pointing `ANYPS5_SYSTEM_FONTS` at `/usr/share/fonts/noto` from `noto-fonts` leaves out Japanese, Chinese and Korean faces. The `noto-fonts-cjk` package puts them in `/usr/share/fonts/noto-cjk`. Leave the variable unset to search both directories. For a custom directory, link or copy the required files from both packages into it.

The [Noto project](https://github.com/notofonts/notofonts.github.io) distributes these substitutes under the SIL Open Font License. The Latin files are in `fonts/NotoSans/full/ttf` and the Arabic files in `fonts/NotoSansArabic/full/ttf`.

| Script or style | Substitute files |
| --- | --- |
| Latin and Vietnamese | `NotoSans-{Light,Regular,Medium,Bold}.ttf` |
| Italic | `NotoSans-{LightItalic,Italic,MediumItalic,BoldItalic}.ttf` |
| Typewriter | `NotoSansMono-{Light,Regular,Medium,Bold}.ttf` |
| Thai | `NotoSansThai-{Light,Regular,Medium,Bold}.ttf` |
| Arabic | `NotoSansArabic-{Light,Regular,Medium,Bold}.ttf` |
| Japanese, Chinese and Korean | `NotoSansCJK-{Light,Regular,Medium,Bold}.ttc` |

If `sceFontOpenFontSet` reports `[libSceFont] no file for system font set`, the primary face is missing. Some apps stop at startup. Check the directory and weight. For example, a custom directory with only `NotoSansCJK-Regular.ttc` cannot supply a request for `NotoSansCJK-Light.ttc`.

If the set opens but some characters are missing, check the other scripts in the set. Each may need a separate file such as `SSTThai-*.otf`, `SSTArabic-*.otf`, `SSTJpPro-*.otf`, `DFHEI5-SONY.ttf` or `SCEPS4Yoongd-*.otf`, or its substitute.

### Host DNS overrides

Set `ANYPS5_DNS_OVERRIDE` to a comma-separated list of `hostname=address` entries to answer the app's lookups of those names with a fixed IPv4 address, without asking the host resolver. Names match exactly and ignore case, so `Example.com` and `example.com` are the same name; `sub.example.com` is not matched by an entry for `example.com`. Other names still go to the host resolver. For a matching name, an IPv6 lookup finds no address, because the entry holds only an IPv4 address.

```sh
ANYPS5_DNS_OVERRIDE=api.example.test=192.0.2.10,cdn.example.test=192.0.2.11 ./app.elf
```

An entry whose address is not a dotted IPv4 address with four decimal parts from 0 to 255, or that has no hostname, is ignored and reported once on the console log. The variable is read when the first lookup happens.

Games that draw text through the GNM font backend (`sceFontSelectGraphicsGnm`) need `libSceFontGs.sprx` from your own console in an `anyps5-modules/` directory beside the output executable; set `ANYPS5_SYSTEM_MODULES` to use another directory. AnyPS5 does not ship it: the backend uploads the font shaders compiled into that module. Decrypt the module on your console to a plain ELF (an encrypted SELF is refused) and copy it there under the name `libSceFontGs.sprx`; the supported build is the one from PS4 firmware 10.71. Without it, creating the font graphics service stops the game with an error naming the file it needs.

### Console language

Apps ask for the console's language with `sceSystemServiceParamGetInt` and show their text in it when they have it. Without `ANYPS5_LANGUAGE`, or with `ANYPS5_LANGUAGE` empty or `auto` (in any letter case), the language comes from the host operating system: the first of `LC_ALL`, `LC_MESSAGES` and `LANG` that is set and not empty on Linux, with the entries of `LANGUAGE` first when that locale is not `C` or `POSIX`, the preferred display languages followed by the regional locale on Windows, and the preferred language list on macOS. Set `ANYPS5_LANGUAGE` to a console language number instead: 0 Japanese, 1 English (United States), 2 French, 3 Spanish, 4 German, 5 Italian, 6 Dutch, 7 Portuguese (Portugal), 8 Russian, 9 Korean, 10 Chinese (Traditional), 11 Chinese (Simplified), 12 Finnish, 13 Swedish, 14 Danish, 15 Norwegian, 16 Polish, 17 Portuguese (Brazil), 18 English (United Kingdom), 19 Turkish, 20 Spanish (Latin America), 21 Arabic, 22 French (Canada), 23 Czech, 24 Hungarian, 25 Greek, 26 Romanian, 27 Thai, 28 Vietnamese, 29 Indonesian, 30 Ukrainian (for example `ANYPS5_LANGUAGE=21` for Arabic). The regional variants the console has are kept (`en-GB` is English (United Kingdom), `fr-CA` French (Canada), `es-MX` Spanish (Latin America), `pt-PT` Portuguese (Portugal), `zh-TW`, `zh-HK` and `zh-Hant` Chinese (Traditional), `zh-CN` and `zh-Hans` Chinese (Simplified)), and a language without an entry for the region uses its main one. A host language the console has no entry for, and the `C` and `POSIX` locales, give English (United States) and print one escaped line on stderr naming the locale. The host is read once per process, and every query then answers the same language. Any other value stops the app at its first language query with an error that names the variable.

### Save data free space

By default an app's save data is never refused for lack of disk space, and the free blocks it sees are those of its own save. Set `ANYPS5_FREE_SPACE=host` to make a new save refuse to be created when the volume that holds the save data has less room than the save's size, so the app can report that the disk is full. A save of 16384 blocks, the size used when the app asks for none, needs 1 GiB. The free blocks an app reads for a save are then limited to the room its volume still has. `fixed`, the value used when the variable is unset, keeps today's behaviour, and any other value, including an empty one, stops the app at its next save mount or save search that finds a save, with an error naming `ANYPS5_FREE_SPACE`. On Windows an empty value counts as unset, because `set ANYPS5_FREE_SPACE=` in `cmd` and `$env:ANYPS5_FREE_SPACE = ""` in PowerShell remove the variable. Existing saves are opened as before in both modes. Whether a console refuses a save the same way is not measured; see the [technical debt](../dev/debt/libSceSaveData.native.md) of `libSceSaveData.native`.

### Host game mode

Set `APS5_GAME_MODE=on` to ask the host for its game or performance mode for as long as the title runs. It is `off` by default, which leaves the host untouched: nothing is loaded and nothing is requested.

On Linux the request goes to [Feral GameMode](https://github.com/FeralInteractive/gamemode): AnyPS5 loads `libgamemode.so.0` (then `libgamemode.so`) with `dlopen` when it starts, asks `gamemoded` to start game mode, and ends the request when the title exits. What `gamemoded` then changes (CPU governor, process priority, GPU settings) comes from its own configuration, `gamemode.ini`, not from AnyPS5. On macOS it holds a user-initiated, latency-critical `NSProcessInfo` activity, which keeps App Nap and timer coalescing away from the process. Windows has no request to make: AnyPS5 already asks it not to throttle the process timers or its execution speed when it loads, so a title keeps full speed while its window is covered or the screen is off.

`APS5_GAME_MODE=auto` makes the same request but says nothing when the host cannot take it (no GameMode library, no Foundation). With `on`, a missing library is logged once as `[host-performance]`. In both modes a request the daemon refuses, for example because `gamemoded` is not running, is logged once, and the title keeps running either way. Any other value stops the title at start with an error that names `APS5_GAME_MODE`.

### Add-ons

Apps ask whether an add-on (downloadable content) is installed with `sceNpEntitlementAccessGetAddcontEntitlementInfo` and list the installed ones with `sceNpEntitlementAccessGetAddcontEntitlementInfoList`. An add-on counts as installed only when its entitlement label is listed in `anyps5-entitlements.ini` beside the output executable, or in the file `ANYPS5_ENTITLEMENTS` names: one label per line, up to 16 characters, with `#` or `;` starting a comment. List the add-ons your copy includes. Every other label is reported as not installed, and the first query for each prints one line, such as `[entitlements] the title asked for the add-on EXAMPLEADDON0000, which anyps5-entitlements.ini does not list, so it is reported as not installed`. The line names the file as `anyps5-entitlements.ini`, or by the path `ANYPS5_ENTITLEMENTS` gives when it is set. Bytes of a label outside printable ASCII, and the backslash, are written as `\xNN`. After 64 such labels, one more line says that further ones are reported without a line. Some apps wait at start-up for an add-on they look for instead of going on without it: a title (PPSA26344, version 02.002.000) stays on its loading spinner until the add-on label it asks for is listed.

### Opening links in the host browser

An app that asks for a web page with `sceSystemServiceLaunchWebBrowser` gets a failure and nothing opens, unless `ANYPS5_OPEN_URLS` is set. `ANYPS5_OPEN_URLS=ask` shows the whole address in a message box with Cancel as the default button and opens it in the default browser only when you press Open; with no display to show the box, nothing opens. `ANYPS5_OPEN_URLS=always` opens it without asking, which is not recommended because the app picks the address. Unlike `ask`, where you see the address first, `always` opens any `http` or `https` host the app names, including `localhost` and private-network addresses such as a router's web page. `never`, an empty value and an unset variable keep the failure. Any other value stops the app at its first browser request with an error that names the variable.

Apps can also show a page in the console's web browser dialog (`sceWebBrowserDialogOpen`), for example their terms of service. The same variable and the same limits apply: with `ask` or `always` the page opens in the default browser, and the app is told that the player closed the dialog. When `ask` shows its box, the app's call returns only after you answer it, so the app can stand still until then; if no box appears, the call returns at once. It never waits for the browser. Without them the page does not open and the dialog closes at once. When no browser was started, you did not press Cancel and the request was not refused because an earlier one is still active, `ANYPS5_PSN_DIALOGS=show` can show the notice that the feature is not available, within the limits given under [PSN-only dialogs](#psn-only-dialogs). On Linux and macOS a page that fails to open after the system's opener has started shows no notice. A page an app opens together with a list of allowed addresses (`sceWebBrowserDialogOpenForPredeterminedContent`) never opens, whatever the setting.

Browser requests are limited for all addresses and all app threads together: a request that arrives while a box or a launch is still active is refused at once, at most three requests in any 60 seconds get a box or a launch, counted when they arrive and not when you answer, and after you press Cancel no further box or launch happens for 10 minutes. A box that could not be shown does not count as Cancel, but it does count toward the three. Refused requests fail like the default.

Only `http://` and `https://` addresses of at most 2048 bytes open. The host refuses addresses with a user name or password, a space, a control character, a character outside ASCII (use punycode and percent escapes), a malformed or control-character percent escape, an empty host or a port outside 1 to 65535, and `psno:` addresses. The browser is started without a shell: `xdg-open` on Linux, `open` on macOS and `ShellExecuteW` on Windows.

### Console date and time format

Apps also ask for the console's date format and time format with `sceSystemServiceParamGetInt`. Without any setting the date format is day, month, year and the time format is 24-hour. `ANYPS5_DATE_FORMAT` sets the date format to 0 (year, month, day), 1 (day, month, year) or 2 (month, day, year), and `ANYPS5_TIME_FORMAT` sets the time format to 0 (12-hour) or 1 (24-hour). For example, `ANYPS5_DATE_FORMAT=2` with `ANYPS5_TIME_FORMAT=0` gives month, day, year and a 12-hour clock. Either variable also accepts `auto` (in any letter case), and `ANYPS5_TIME_FORMAT` also accepts `host` (matching `libc`), which takes the choice from the host's short date and time patterns: on Linux the locale named by the first of `LC_ALL`, `LC_TIME` and `LANG` that is set and not empty (`LANGUAGE` and `LC_MESSAGES` do not count), on Windows the user's short date and time formats from the Region settings, and on macOS the current locale. Only the order of the day, month and year and whether the clock is 12-hour or 24-hour are used; separators and names are not. When the host has no preference (nothing set, the `C` and `POSIX` locales, a locale that is not installed) or its date pattern has an order the console has no format for, the value stays 1 and one line on stderr names the variable. The host is read once per process, so every query then answers the same. The time zone and summer time already follow the host. An empty value is the same as an unset one; any other value stops the app at its first query of that parameter with an error that names the variable.

### User name

`sceUserServiceGetUserName` reports the user name `Player` unless `ANYPS5_USER_NAME` is set, for example `ANYPS5_USER_NAME=Suery`. The name is passed as the bytes of the variable, at most 16; an empty value is the same as an unset one, and a longer one stops the game at its first user name query with an error that names the variable.

### Trophies

A game unlocks a trophy by posting a `_UnlockTrophy` event with an int32 `_trophy_id` property to `libSceNpUniversalDataSystem`, or through the statistics rules described below. The unlock is stored in `_trophy/<user id>_<service label>.txt` in the directory the game runs in (the one that holds `app0/`), one `<trophy id> <unlock time>` line per trophy; the time is an RTC tick, microseconds since 0001-01-01 UTC. Delete the file before starting the game to lock its trophies again. Each new unlock prints one line, such as `[trophy] PPSA01556 unlocked trophy 12 for user 268435456`; unlocking a trophy again prints nothing. `sceNpTrophy2GetTrophyInfo`, `sceNpTrophy2GetTrophyInfoArray` and `sceNpTrophy2GetGameInfo` report the stored unlocks and their times to the game. When the game's trophy data is loaded (see below), a posted unlock of a trophy that the data does not have, of the platinum, or of a progressive trophy is not stored and prints the reason, such as `[trophy] ignored the posted unlock of trophy 0 for user 268435456: it is the platinum, which unlocks with the last trophy that names it`; the platinum unlocks with the last trophy that names it, and a progressive trophy through its statistic. Without trophy data every posted id of 0 or more is stored, and the platinum is not unlocked when the other trophies are.

The trophy data comes from the game's own `app0/sce_sys/trophy2/trophyNN.ucp`, where `NN` is the service label (`00` for most games). The trophy queries report its names, descriptions and rewards in the console language (`ANYPS5_LANGUAGE`, see above), or in English (United States) or the data's default language when it has no text in that language, and its grades, groups, hidden flags, number of trophies and grade counts. A platinum trophy unlocks as soon as every trophy that names it in `platinumTrophyId` is unlocked. The first trophy query or event prints what was read, such as `[trophy] /app0/sce_sys/trophy2/trophy00.ucp: 52 trophies, 1 group, texts in en-US`.

Many games unlock trophies through statistics instead: `app0/sce_sys/uds/udsNN.ucp` names, for each event, the property whose value becomes a statistic, and a trophy's `unlockCondition` compares a statistic with a target. The latest value of each statistic is stored in `_trophy/<user id>_<service label>.stats.txt`, one `<stat id> <value>` line per statistic, and is kept across runs; delete it together with the unlock file to start over. A progressive trophy reports its statistic as progress. Only statistics that keep the latest (`"aggregation":"latest"`) or the largest value (`"max"`) as `uint32`, `uint64` or `int32`, and rules that copy one property of an event chosen by its name (`$.name` or `$.object.name`), optionally only when one property equals an integer (`_UpdateTrophyProgress` by its `_trophy_id`), are applied; the others are listed in `[trophy]` lines when the file is read.

`APS5_TRACE_UDS=1` prints every posted event, such as `[uds] context 1 posted _UnlockTrophy {"_trophy_id":12}`, every statistic an event sets, such as `[uds] stat 10 of user 268435456 is 10 (COLLECT $.counter)`, and a `[uds]` line for a missing `trophyNN.ucp` or `udsNN.ucp`. An event that is not used prints the reason in a `[trophy] ignored` line: an `_UnlockTrophy` event without an int32 `_trophy_id` of 0 or more, or posted to a context that does not exist; and, once per rule, an event whose property is missing, negative, not an integer or outside the statistic's range.

A missing or malformed `trophyNN.ucp` or `udsNN.ucp` turns off only what it provides, and a malformed one prints the reason once: without trophy data the queries report placeholders and statistics unlock nothing, and without statistics rules events change no statistic. Icons come from the same file: `sceNpTrophy2GetGameIcon`, `sceNpTrophy2GetGroupIcon`, `sceNpTrophy2GetTrophyIcon` and `sceNpTrophy2GetRewardIcon` return its `icon0_<language>.png`, `grNNNN_<language>.png`, `tropNNNN.png` and `rewardNNNN.png`, and `SCE_NP_TROPHY2_ERROR_ICON_FILE_NOT_FOUND` when it has none. Asking for the icon of a hidden trophy that is still locked, or giving a buffer smaller than the icon, stops the app with an error. So does an unlock or statistics file in `_trophy/` that is damaged (a line that is not a new `<id> <value>` pair, such as a line an edit left blank or ended with a carriage return) or cannot be read or written. No notification is shown, and callbacks registered with `sceNpTrophy2RegisterUnlockCallback` are not called.

### PlayGo dumps without metadata

When a dump has neither `sce_sys/playgo-chunk.dat` nor `sce_sys/playgo-scenario.json`, AnyPS5 cannot tell which nonzero PlayGo chunk IDs exist. By default, when `sce_sys` holds no `playgo-` file at all, chunk IDs 0 to 999 answer as installed (`LOCAL_FAST`) and IDs from 1000 up return `SCE_PLAYGO_ERROR_BAD_CHUNK_ID`; the bound of 1000 comes from title runs, not from a console. Set `APS5_PLAYGO_UNLISTED_CHUNKS` to choose another answer for that dump:

| Value | Answer for an unlisted chunk ID | Observed title that needs it |
|-------|---------------------------------|------------------------------|
| `installed` | Report it as installed (`LOCAL_FAST`). | None known: High on Life (PPSA15388), which needed it to load its saves, asks only IDs 0 to 999, which the default answers. |
| `absent` | Return `SCE_PLAYGO_ERROR_BAD_CHUNK_ID`. | Sifu (PPSA03001), Demon Slayer: Kimetsu no Yaiba - The Hinokami Chronicles (PPSA03490) and Guilty Gear -Strive- (PPSA02257) use this result to end their chunk-ID search. With `installed`, PPSA03490 keeps asking about higher chunk IDs forever, so its chunk list grows until startup fails with a `Ran out of memory allocating 5565054976 bytes` error. PPSA02257 fails the same way after about 245 million `scePlayGoGetLocus` calls in 30 seconds. |
| A comma-separated list of IDs, e.g. `0,1` | Report those IDs as installed (`LOCAL_FAST`) and every other unlisted ID as absent (`SCE_PLAYGO_ERROR_BAD_CHUNK_ID`). | The Medium (PPSA03718) needs chunks 0 and 1; with `installed` it asks about every ID and UE4 runs out of memory. |

An explicit list also works when a dump has only scenario, FICM or hash-table metadata. A valid `playgo-chunk.dat` or `playgo-chunkdefs.xml` takes precedence over the list. With only `sce_sys/playgo-scenario.json` and no explicit list, IDs 0 to 999 are listed. For IDs from 1000 up, `installed` reports the chunk as installed and `absent` returns `SCE_PLAYGO_ERROR_BAD_CHUNK_ID`. An unset or empty value stops with an error for those chunks.

A list holds decimal chunk IDs from 0 to 65535 and is added to chunk 0. Other values stop with an error when used. If `playgo-chunkdefs.xml` at the root of `app0/` or `app0.zar` supplies the chunk list, the variable has no effect. A loose copy takes precedence over the archived copy. A readable `sce_sys/playgo-chunk.dat` also supplies the list. These title-specific results come from emulator runs and have not been verified against a console.

### Screenshots

On Windows, set `ANYPS5_SCREENSHOT_CLIPBOARD=1` to replace the clipboard contents with the saved PNG after each screenshot. Paste it into an application that accepts PNG clipboard images. If Windows cannot open or write to the clipboard, the saved PNG is still available on disk.

Press F12 in the app window to save the next displayed frame as a PNG at the resolution of the app's display buffer, without the window's scaling, letterbox or [performance overlay](#performance-overlay). A BT.2100 PQ display buffer is tone-mapped to SDR by default. Set `ANYPS5_SCREENSHOT_HDR=1` to save a 16-bit BT.2100 PQ PNG when a frame is shown through [HDR output](#hdr-output). An HDR-aware image viewer is needed to display the PNG in HDR. Files are named `<title ID>-<YYYYMMDD-HHMMSS>.png` and written to an `anyps5-screenshots/` directory beside the output executable, which is created when needed; set `ANYPS5_SCREENSHOTS` to use another directory. The saved path is printed to stderr. Presses while the previous screenshot is still being written are merged into one. The key is the `Screenshot` action of the [input mapping](INPUT_MAPPING.md). If a screenshot cannot be written, the app keeps presenting and prints the error to stderr. Restore the output directory, then press the screenshot key again to capture a new frame.

### Host volume and mute

F5 lowers, F6 raises and F8 mutes the host's output volume for the app window; the keys can be changed with `VolumeDown`, `VolumeUp` and `ToggleMute` in [the input mapping](INPUT_MAPPING.md). This is a control of the host, like the volume of a media player: it is not a console behaviour, the title does not see it, and its own volume settings are not changed.

The volume goes from 0 to 100 in steps of 5 and starts at 100, or at `ANYPS5_VOLUME` (a whole number from 0 to 100). The output amplitude is the square of the volume as a fraction of 100, so 50 is a quarter of the amplitude. Mute is separate from the volume: unmuting brings the volume back, and a volume key while muted unmutes. A change of gain moves over 10 ms instead of jumping. Each press prints one line on stderr with the resulting level or mute; there is no on-screen indicator.

At volume 100 and not muted the audio is passed to the host device unchanged, with no processing at all. The volume applies to what the title plays through `libSceAudioOut` and `libSceAudioOut2`, including what `libSceAudio3d` plays through them. The controller's own sound card and haptics, and the microphone, are not affected.

Set `ANYPS5_MUTE_ON_FOCUS_LOSS=1` to mute the audio while the display window has no focus and restore it when the focus returns. `0` or unset leaves the audio alone. It does not change the mute set with the key: a window you muted stays muted when it regains focus. Only focus events count, so a window minimized without losing focus stays audible, and a window that opens without focus starts muted. An invalid value of either variable, including an empty one, stops the app with an error naming it.

The keys work while the display window has focus. Not measured on a real audio device or on a console.

Set `ANYPS5_AUDIO_IN_MUTE_ON_FOCUS_LOSS=1` to return silent microphone samples to the guest while the display window has no focus. `sceAudioInGetSilentState` reports the mute meanwhile. AudioIn clears queued SDL samples when focus changes. A default port that recovered from a failed or deferred open starts a fresh capture stream after focus returns. `0` or unset leaves microphone input unchanged; an invalid value stops the app with an error naming the variable.

The mute button of a DualSense mutes the controller's microphone and turns on its orange light; a second press undoes both. While the controller of player 1 is muted, the title also gets silent microphone samples, whichever host microphone it records from, and `sceAudioInGetSilentState` reports the mute. A controller starts unmuted each time it connects. If a muted controller disconnects, the microphone stays silent until a controller connects again. The sound the title plays is not affected. An `SDLButton:misc1` line in [the input mapping](INPUT_MAPPING.md) replaces this: `SDLButton:misc1 = None` turns the mute button off.

### GPU selection

The app runs on the first Vulkan 1.1 device with graphics and compute queues and swapchain presentation, preferring a discrete GPU over an integrated one. Set `ANYPS5_GPU` to a part of a device name, compared without regard to case, to run on another device; the names are printed at start-up in the `Physical device candidate` lines. When no usable device contains the text, the start fails and the error lists the device names. Two GPUs with the same name, such as two cards of one model, are told apart with `ANYPS5_GPU_INDEX`: it takes the zero-based position of a device in the `Physical device candidate` lines, which is the `GPU<N>` number `vulkaninfo --summary` prints. With both variables set the device must match both. A value that is not a decimal number stops the start with an error.

The window presents with vertical sync (`fifo`). Set `ANYPS5_PRESENT_MODE` to `fifo_latest_ready`, `mailbox` or `immediate` to keep the app from waiting for the display: `fifo_latest_ready` and `mailbox` still show whole frames at the display's refresh and drop the ones in between, `immediate` presents at once and can tear. The start fails on any other value and when the surface does not offer the mode (`fifo_latest_ready` needs `VK_KHR_present_mode_fifo_latest_ready` or its EXT form). A Wayland compositor can stop delivering frames to a window it does not show, for example one on another workspace: on Hyprland with the NVIDIA driver a `fifo` swapchain then presents about once per second, while `fifo_latest_ready` and `immediate` keep the app at its normal rate.

Set `ANYPS5_FPS_LIMIT` to a number of frames per second, from 0.5 to 1000000 with at most three decimals (`30`, `59.94`), to present at most that many. Each flip of the window waits for its turn before it is presented and the title's flip completes then, so the title is paced as by a display of that rate; the title is not told, and its vblank events and refresh rate stay those of the output. `0`, an empty value and an unset variable mean no limit, the behaviour without the variable. Any other value stops the app at its first flip with an error that names the variable.

In every present mode, the output paces flips at 59.94 Hz by default or 119.88 Hz in the output mode of that name. When the title sets a flip rate of 1 or 2, flips wait for every second or third vblank. Set `APS5_FLIP_RATE` to `0`, `1` or `2` to force that rate instead of the title's; unset or empty leaves the title's rate. The limit can lower that rate further. A title already slower than the limit is not delayed. A stall is not made up with a burst: a frame late by under one period is made up by the next, and after a longer stall at most one frame is presented early. The wait sleeps until shortly before its deadline and spins for the rest. Window events are handled between flips, so under a low limit the window answers about once per frame. With `fifo` the display still shows a frame at each of its refreshes, so a limit that does not divide the refresh rate shows some frames for one refresh and some for two. The cap is a host choice; the console has none.

On Windows, the OpenCL, OpenGL, and Vulkan Compatibility Pack can install Mesa Dozen, which exposes D3D12 devices through Vulkan. Some D3D12 drivers can crash while the Vulkan loader enumerates adapters, even when AnyPS5 would select a native Vulkan device. If this happens and the system has another Vulkan driver, disable Dozen for the current PowerShell session before launching AnyPS5:

```powershell
$env:VK_LOADER_DRIVERS_DISABLE = '*dzn*'
.\app.exe
```

Do not disable Dozen if it is the only Vulkan driver available; the application would have no device to use. `VK_LOADER_DRIVERS_DISABLE` matches Vulkan driver manifest filenames and requires a Vulkan loader built with headers 1.3.234 or later ([loader documentation](https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderInterfaceArchitecture.md#filter-environment-variables)). Loaders up to version 1.4.365 ignore it in an elevated process, such as one started from a PowerShell opened with **Run as administrator**.

On Windows, NVIDIA driver 610.47 can crash in its shader compiler while pipelines are created: the log ends in `FATAL: unhandled exception 0xc0000005` with `nvgpucomp64.dll` in `rip`, on a driver thread. PPSA25344 on an RTX 3060 stopped this way in 3 of 3 New Game loads, also with `APS5_NO_PIPELINE_LTO=1`; with driver 617.42 the same build and scene ran for 40 minutes. Update the driver when the crash is in `nvgpucomp64.dll`.

### Host report

Set `ANYPS5_HOST_REPORT=1` to print what a bug report needs to stderr once, when the app's Vulkan device has been chosen. Attach the whole block to the issue; it replaces typing the OS, GPU and driver by hand. `0`, an empty value or no variable prints nothing, and any other value stops the start with an error that names the variable.

The report has fixed sections in a fixed order, so two runs on one machine print the same text: `[system]` (commit, OS (kernel release and machine type on Linux and macOS, version and build on Windows), CPU model, hardware threads, physical memory in MiB, and the CPU check), `[sdl]` (the SDL version linked at run time and the one built against), `[gpu]` (device name and type, PCI vendor and device ids, Vulkan version, driver name and info from `VK_KHR_driver_properties`, the driver version decoded as NVIDIA's driver, Intel's Windows driver, MoltenVK or Vulkan's version macros encode it (`unknown` without `VK_KHR_driver_properties`) and its raw value, subgroup size, the largest device-local heap, every Vulkan device found, the surface's present modes and the one `ANYPS5_PRESENT_MODE` asked for), `[vulkan]` (each extension and feature the app needs and the optional extensions it uses, marked `present` or `missing`), `[shader_cache]` (`disabled`, `absent` or `present` with its size in MiB) and `[environment]` (the `APS5_`, `ANYPS5_`, `VK_` and `SDL_` variables that are set). A fact that could not be read prints `unavailable` and is explained in an `[unavailable]` section. When a GPU is selected, a last `[memory]` section gives the largest device-local heap the CPU can map directly (about 256 MiB without Resizable BAR and the whole heap with it), the host pointer import alignment from `VK_EXT_external_memory_host` or `unsupported`, and whether `VK_EXT_map_memory_placed` allows placed maps; it comes last so that tools reading the earlier layout of format 1 stop before it and still accept the report. The `cpu_gate` line says `passed` whenever the report appears, because a host CPU that lacks a required extension stops the app before the Vulkan device is chosen (see the CPU requirement under Input and conversion); it says `unavailable` where that check does not run, such as macOS. The shader cache size counts at most 200000 files.

The report holds no user names, host names, serial numbers or MAC addresses. Any word that looks like a path (starting with `/` or `~`, containing a backslash or starting with a drive letter) prints as `<path>`, URLs print as `<url>`, MAC addresses as `<redacted>`, and the account name, host name and home directory name are replaced wherever they appear as a whole word. Check the text before posting it anyway, since the values of the variables it lists are printed as set.

When the chosen GPU lacks an extension or a feature the app requires (`VK_KHR_buffer_device_address`, `VK_KHR_shader_float_controls`, `bufferDeviceAddress`, `shaderInt64`, `shaderSignedZeroInfNanPreserveFloat32`, `vertexPipelineStoresAndAtomics`, `fragmentStoresAndAtomics`, `samplerAnisotropy`, `textureCompressionBC`, `independentBlend`, and `VK_KHR_swapchain` for a window), the start fails with one message that names the GPU, its driver and Vulkan version, lists every missing item, and points to the other Vulkan devices that `ANYPS5_GPU` can select. With `ANYPS5_HOST_REPORT=1` the report is printed first, so a failed start still has it.

### Profiles

Profiles choose settings per machine, so a configuration that suits one GPU, driver, OS or amount of memory does not have to be typed as environment variables for every run. They match on the host only, never on the game, and the repository carries no profiles. They are off unless `ANYPS5_PROFILES` names a directory; with it unset nothing below happens.

Each `.profile` file in that directory has up to three sections:

```ini
[match]
gpu_vendor = nvidia
rebar = no
cpu_threads <= 8

[strategies]
draw_inputs = in_place
handoff_spin = off

[settings]
APS5_HANDOFF_SPIN_US = 50
```

`[match]` lists the conditions under which the file applies; every condition must hold. A condition compares one capability with `=` or `!=` (a comma-separated list means any of them, case ignored) or, for numbers, with `>=`, `<=`, `>` or `<`. The capabilities are `os` (`windows`, `linux` or `macos`), `cpu_threads`, `memory_mib`, `gpu_vendor` (`nvidia`, `amd`, `intel`, `apple` or `other`), `gpu_device_id` (as `0x1e81`), `gpu_type`, `driver` (the `VK_KHR_driver_properties` driver name), `device_local_mib`, `host_visible_device_local_mib`, `rebar` (`yes` when more than 256 MiB of device-local memory can be mapped by the CPU), `host_import` and `placed_maps` (`supported` or `unsupported`); the last five come from the `[gpu]` and `[memory]` facts of the host report. `host_import` says whether the device will import guest memory: `unsupported` with `APS5_NO_HOST_IMPORT` set, and `supported` on Linux when dma-buf import is used without `VK_EXT_external_memory_host`. A capability that could not be read is `unknown` and meets no condition.

`[strategies]` picks one option per strategy group. A group is a named choice between ways of doing the same work, each option a fixed set of existing `APS5_` variables, and some options need capabilities to be correct:

| Group | Options | Variables | Needs |
|-------|---------|-----------|-------|
| `address_staging` | `in_place` | `APS5_NO_BDA_STAGING=1`, `APS5_NO_ATOMIC_STAGING=1` | `host_import = supported` |
| `draw_inputs` | `in_place`, `copied` | `APS5_DRAW_INPUTS_IN_PLACE=1`, `APS5_NO_DRAW_INPUTS_IN_PLACE=1` | `in_place`: `host_import = supported` |
| `handoff_spin` | `on`, `off` | `APS5_HANDOFF_SPIN_US=150`, `APS5_HANDOFF_SPIN_US=0` | |
| `image_slabs` | `on` | `APS5_IMAGE_SLABS=1` | `gpu_vendor != nvidia` (#22216) |
| `resident_ranges` | `off` | `APS5_NO_RESIDENT_RANGES=1` | |

Every group also has `default`, which sets nothing. An option whose needs do not hold is rejected and the group keeps the choice of the layers below. `[settings]` sets one of these variables directly, or turns on a runtime switch (the `APS5_` names listed as runtime switches in [ENVIRONMENT.md](../dev/ENVIRONMENT.md), any value turns it on); any other name, in any file of the directory whether or not it applies on this machine, stops the start with an error naming the profile and the line. Profiles do not change the process environment: the readers of these variables take the environment's value when it is set and the profile's otherwise, so the recompiler's switches and the shader disk cache key are never touched.

A file's layer follows from its `[match]`: no condition is the defaults layer, any condition the hardware layer. `ANYPS5_PROFILE_USER` names one more file, the user layer, which applies above all of them when its own `[match]` holds. For each group and each variable the highest layer wins, a direct setting beats a strategy of the same file, and files of one layer are taken in name order, the later winning. A variable set in the environment always wins, so environment variables stay the top layer. Phase A of an `APS5_AB` run is this resolved configuration: a listed runtime switch is set when the environment or a profile sets it, and the `[ab]` start line names the ones a profile set. To compare A/B runs across machines, leave `ANYPS5_PROFILES` unset; a shared `ANYPS5_PROFILE_USER` does not clear what the hardware layer sets, so with profiles on, compare the profile reports of the runs too. A group is resolved as a whole: a variable of one option, set directly or by a strategy, removes the variables of the group's other options set by lower layers, and the profile report lists each removed one as `dropped`. A variable of a group set in the environment decides the group in the same way, so profile values of its other options are dropped too; for `draw_inputs`, either of its two variables set in the environment decides it, and the copied one wins when both are set.

Profiles are resolved once, when the Vulkan device is chosen and before these variables are first read, and the result is printed to stderr as the profile report: the capabilities, each file with its layer and whether it applied (or the first condition that failed), each group's option with the file that chose it and any rejected option with its reason, and each variable with its value and where it came from. When a later Vulkan device uses another GPU, as when the window needs a GPU that can present, the profiles are resolved again for it: the start goes on when they choose the same settings, and otherwise stops with an error that names both GPUs, because values already read cannot change; set `ANYPS5_GPU` to keep one GPU. Profiles are applied after the host report is printed and after the GPU requirements are checked, so a missing requirement is reported as such and the host report is still printed. A file that cannot be read or parsed stops the start with an error that names the file and line. No profiles ship with AnyPS5.

### HDR output

HDR output is available on Windows only. Titles see it when the monitor showing the window runs in HDR mode (Settings > Display > Use HDR), the window's Vulkan surface offers an HDR10 (`VK_COLOR_SPACE_HDR10_ST2084_EXT`) swapchain in a 10-bit format, the instance has `VK_EXT_swapchain_colorspace` and the device `VK_EXT_hdr_metadata`. The monitor's luminance comes from DXGI; a monitor that reports no peak luminance is taken as 1000 nits peak and full-frame, 0 nits black. On Linux and other hosts the output is always SDR, because the surface's formats do not show whether the display is in HDR. A title's BT.2100 PQ display buffers then reach the display unchanged; without HDR output they are converted to SDR.

### Shader cache

Recompiled shaders and the Vulkan pipeline cache are kept in a `shader_cache/` directory beside the output executable, so later runs skip recompilation. Set `ANYPS5_SHADER_CACHE_DIR` to use another directory, or set `ANYPS5_NO_SHADER_CACHE` to any non-empty value other than `0` to disable both caches. Shaders are stored in a subdirectory named after the recompiler's source version; the first time a run looks up a shader it keeps the current version's subdirectory and the most recently used other one, removes the rest, and removes that other one too once it has been unused for 14 days. The pipeline cache is one `vk-pipelines-*.bin` file per GPU and driver version in the same subdirectory, so it goes with the shaders it was built from. `APS5_PIPELINE_CACHE_NO_LOAD=1` starts a run with an empty pipeline cache and leaves the file as it is; `APS5_PIPELINE_CACHE_NO_SAVE=1` loads it but never writes it. On the first start of a new subdirectory, AnyPS5 validates the newest same-named pipeline cache file in another subdirectory before passing it to the driver. Set `APS5_NO_PIPELINE_CACHE_SEED=1` to skip this step; it is also skipped when either of those switches is set. Removing other subdirectories keeps the newest file of each such name until the new subdirectory has tried it, and that file does not count toward the cap; once the new subdirectory has tried any, a kept file unchanged for 14 days is removed. The same subdirectory also keeps each shader specialized for the resources and GPU it was first used with, so a later run does not specialize it again while it records the draw or dispatch. If the running process releases a specialized module’s words, it can reload them from the cache when needed. `APS5_NO_SPECIALIZED_CACHE=1` specializes every shader again instead. The `[shader-disk-cache]` line counts these entries as `specialized modules`. `APS5_SHADER_CACHE_MAX_MB` (default 10240, 0 turns the cap off) caps the version subdirectories together, in MiB: when they exceed it, the other version is removed. The current version is never removed, so it alone can exceed the cap, and a title that compiles many shaders can add several GB within minutes. Each version's `pipelines.journal` counts toward the cap; `prebuilt/` does not. The cap is checked once, at startup. Setting `APS5_SHADER_CACHE_NO_PRUNE` to any non-empty value other than `0` keeps every version and ignores the cap. Deleting the directory is safe: it is rebuilt on the next run.

A first run can stop at one very large compute shader while the GPU driver compiles its pipeline: no new frames are shown and the driver's compiler keeps several CPU threads busy, which can last from minutes to hours for shaders of several million SPIR-V words. With `APS5_PROFILE_DRAW=1` the log names such a compile before it starts (`[dispatch] creating a pipeline for N SPIR-V words`, printed above 100000 words) and its time when it ends (`[dispatch] created a pipeline for N SPIR-V words in N ms`), with whether it was built ahead or at first use and how many functions, loops, switches, selections and calls the module has. The variants of such a pipeline for a workgroup offset or for store pages are logged the same way as `pipeline variant` lines. The title's committed memory can keep growing during the compile, so the system commit limit (see Runtime layout) needs room for it; on Windows, enlarge the page file before such a run. Later runs can reuse the driver's pipeline cache, and the pipeline journal rebuilds recorded pipelines on background threads, which can avoid the wait when they are first reached; neither guarantees the driver skips the compile, and a driver update or another GPU starts a separate cache.

### Pipeline journal

Besides the recompiled shaders, the shader cache directory holds `pipelines.journal`: every Vulkan graphics pipeline the pipeline store kept and every compute pipeline a run built, with the specialized shader modules they were built from. The next run of the title builds those pipelines on background threads while it loads, so a draw or dispatch the earlier run already made does not compile its pipeline when it is first reached. The journal belongs to the GPU and driver that wrote it, like the driver's pipeline cache file next to it: a run on another GPU or driver version starts it over, and the driver's own pipeline cache decides how fast each pipeline is rebuilt. Two runs sharing the directory take turns on `pipelines.journal.lock`; a run that cannot lock it records nothing. `APS5_NO_PIPELINE_JOURNAL=1` disables recording and replay; `APS5_PIPELINE_JOURNAL_THREADS` sets the replay threads (half the CPU threads by default; `0` records without replaying), `APS5_PIPELINE_JOURNAL_ENTRIES` how many pipelines are replayed (4096, the last recorded) and `APS5_PIPELINE_STORE_ENTRIES` how many graphics pipelines stay resident (by default the store grows from 1024 up to 4096 to hold the replay and the pipelines that keep coming back), and `APS5_PIPELINE_JOURNAL_MAX_MIB` (1024) the file size at which recording stops. Deleting the file loses nothing but the head start. With `APS5_PROFILE_DRAW=1` a `[pipeline-journal]` line reports what was loaded, replayed and recorded.

### Draw pipeline

`APS5_DRAW_PIPELINE` (off when unset; setting it to any value, including `0`, turns it on, and `=1` is the usual form) moves more of each draw off the thread that reads the title's command buffers: a second thread finishes each draw while the next one is read, the thread that records draws skips work whose inputs did not change, and checks that a draw's resources are still current are reused until the title or the GPU writes memory. It is meant with `APS5_PIPELINED_DRAWS=32 APS5_PIPELINE_DISPATCH=1`. The picture does not change; if it does, that is a bug, and a run without the switch shows whether it is the cause. `APS5_VERIFY_DRAW_PIPELINE=1` runs the full checks next to the reused ones, at a cost in speed, and prints `[epoch-proofs]` lines with how many differed (any nonzero count is a bug). With `APS5_PROFILE_DRAW=1` the draws are still handed to the second thread, and the `[draw] driver phases` line adds the handed draws' phases on that thread after `draw finisher`, with the time each waited before that thread started it (`queue wait`). To see the hand-off without the profile's cost, set `APS5_PIPELINE_STATS` (any value; `1` also turns on Vulkan pipeline statistics, which cost time): every 10 s a `[finisher]` line counts the draws handed to the second thread and those finished on the reading thread, and `[finisher-held]` lines count the draws held back by why their writes are not known.

### Texture cache budget

Image and buffer memory allocations retry after releasing unused pooled buffers and reclaimable texture cache entries. Recovery preserves storage images with pending GPU results and resources retained by recorded work. `[bufferpool]` recovery and failure lines report the requested allocation, memory released and retry count. An allocation still fails if recovery cannot free enough memory. When the `VK_EXT_memory_budget` budget of the device-local heap has no room for an image, device buffer or resident heap mirror slab, the texture caches first release reclaimable entries for the allocation and what the heap is over its budget; the allocation goes to host memory only if they release less than that and the budget read again still has no room.

Sampled textures and storage images stay in device memory in two caches that evict their least recently used entries when they grow past their budgets. The storage image budget is what the `VK_EXT_memory_budget` budget of the largest device-local heap leaves after the heap's use other than the cached storage images themselves and an eighth of the budget; it is capped at half of that budget or half of the heap's size, whichever is smaller, and never below 512 MiB. The sampled texture budget is what the reported budget leaves after the heap's use other than cached textures, a quarter of the heap's size (at least 2 GiB) and an eighth of the budget, and never below 2 GiB. As the heap's other use grows the sampled budget falls first, to that floor, then the storage budget; the storage budget also gives back what the sampled textures alive take as they grow. Each cache trims at its next insert. A storage image that does not fit, where the image the cache would evict was used in this or the previous present, first releases sampled textures that were idle for longer and that only their cache holds, least recently used first, for the bytes it is short; `APS5_NO_STORAGE_SAMPLED_RECLAIM=1` evicts the storage image instead, as before. Both budgets are read again every second; `[gpu] sampled texture cache budget` lines report them at start-up and when either moves by more than a tenth, at most every 10 s. `APS5_TEXTURE_CACHE_MIB=<n>` fixes both budgets at `n` MiB, and the lines are then not printed.

A fixed budget above the automatic one can exceed what the card holds next to the rest of the frame. Allocations then go to host memory (`[gpu] ... placed in host memory` lines), where the GPU reads them over PCIe. PPSA16064 on an RTX 4060 8 GB, whose automatic storage image budget was 1797 MiB under the earlier rule, placed 868 and 878 MiB in host memory with `APS5_TEXTURE_CACHE_MIB=3072` and walked through its first level at 4.46 and 4.83 FPS; with the variable unset it placed none and ran the same walk at 6.48 and 6.07 FPS. Leave it unset unless a measurement on the card shows otherwise.

### Storing GPU results at each flip

GPU results in storage images and render targets stay on the GPU until something reads their memory. A title that frees such an image after waiting for its GPU work and reuses the memory can have its new data overwritten when the results are stored later ([technical debt](../dev/debt/libSceAgcDriver.md)). `APS5_STORE_AT_FLIP=1` stores every pending result when a display buffer is flipped, at the cost of one write-back per pending image and frame. Any other value stops the title at its first flip.

A title's own CPU reads of that memory are not seen, so a title that waits for a GPU label and then reads the results reads stale memory. `APS5_STORE_AT_LABEL=1` stores every pending result before each label the GPU writes (`RELEASE_MEM`, `WRITE_DATA`, `DMA_DATA`), at the cost of a write-back of every pending image per label. Any other value stops the title at its first label.

### Upscaling

The window shows the title's display buffer scaled to fit with bilinear filtering. Set `ANYPS5_UPSCALE=fsr` to scale it with AMD FidelityFX Super Resolution 1.0 instead. When the fitted image is larger than the display buffer on either axis, for example a 1920x1080 display buffer in a 2560x1440 or 3840x2160 window, EASU upscales it and RCAS sharpens the result. EASU is designed for up to twice the display buffer's size on each axis: larger factors, such as a 1280x720 buffer in a 3840x2160 window, still work but look softer. When it is the same size or smaller, FSR stays off for that frame, which is presented exactly as without `ANYPS5_UPSCALE`: RCAS alone would cost frame rate there without adding detail.

`ANYPS5_FSR_SHARPNESS` sets the RCAS sharpness in stops, from `0.0` (sharpest) to `2.0` (weakest); the default is `0.2`. It has no effect without `ANYPS5_UPSCALE=fsr`. RCAS runs only on frames FSR upscales, and there it always sharpens: `2.0` is its weakest setting, not off. Its approximate reciprocal also darkens flat areas by a fixed fraction of their value: 0.17% at the default `0.2` (a flat 0.5 becomes 0.4992), 0.32% at `0.0` and 0.07% at `2.0`. That is at most one 8-bit level for SDR, and at most three 10-bit code values for HDR10.

FSR works on SDR and HDR10 output alike, on the values the display receives: sRGB-encoded for SDR, PQ code values for HDR10. Sharpening never takes them out of the signal range. While EASU runs, each presentation in flight keeps two more images, one of the display buffer's size and one of the fitted image's size, and each frame takes two full-window passes.

An empty value of either variable is the same as an unset one. The start fails on any other value of `ANYPS5_UPSCALE` than `fsr`, and on an `ANYPS5_FSR_SHARPNESS` that is not a number from 0.0 to 2.0.

### Render resolution

`APS5_RENDER_SCALE` renders the title at a fraction of its own resolution to relieve the GPU. It takes a number from `0.25` to `1` and multiplies both the width and the height: with `APS5_RENDER_SCALE=0.5` a title that renders at 3840x2160 is rendered at 1920x1080, and one that renders at 1920x1080 at 960x540. Unset or `1`, the title renders at its own resolution. Only images of at least 1280x720 are reduced, and the picture is softer, text included when the title draws it into the same image. It does not help when the CPU limits the frame rate, and it costs the CPU a little time of its own. The option is experimental: a title can stop with an error that names `APS5_RENDER_SCALE` when it draws in a way the option does not support.

### Benchmark reports

To measure how a title runs on a machine, start it with `APS5_TRACE_SUMMARY_EVERY=30 APS5_TRACE_BENCH=1`, play the scene for a few minutes and quit. Every 30 seconds the runtime rewrites `aps5-bench-<commit>-<pid>.json.gz` in `APS5_TRACE_DIR` or the working directory and appends a line to `aps5-summary.jsonl`. The file holds the time between every two presents, the commit, GPU, driver, OS, CPU name, thread count and physical memory, and, when `app0/sce_sys/param.json` is present, the title ID, name and content version. It holds no app data. Only completed intervals are saved, keeping the most recent 240; `intervals_dropped` counts older intervals removed from the file. The interval still open when the title exits is not written. The fields are described under [summaries for a long session](../dev/BUILD.md#summaries-for-a-long-session).

Read a capture with Python 3 from the source checkout:

```sh
python3 tools/benchmark_compare.py summarize captures/run.json.gz
python3 tools/benchmark_compare.py summarize captures/run.json.gz --intervals 1:2 --json
```

`--intervals START:COUNT` selects whole completed intervals by their zero-based position in the retained file: `1:2` selects positions 1 and 2. Without it, all retained intervals are included. An interval recorded during loading or shader compilation stays included unless you select a later range. The report shows the selected intervals' recorded times and global present numbers, including when earlier history was dropped. A selected range that crosses a gap is refused.

FPS uses the frame count divided by the sum of the selected intervals' elapsed times. Mean frame time and p50, p90, p99 and maximum frame time pool their recorded frame durations, which are truncated to microseconds. Those values can differ from the reciprocal of FPS. Saturated durations produce a warning and make affected raw-duration metrics unavailable.

For repeated A/B runs, write a series JSON beside the captures. List attempts in the order they ran, using `baseline` and `candidate` as the arms. Give each intended matched pair the same `pair` value. This example records A, B, B, A, then two unsuccessful attempts:

```json
{
  "format": "aps5-bench-series/1",
  "recipe": {
    "scene": "Load the same save and stand still after loading",
    "save": "Local save slot 1",
    "input": "No input during the selected intervals",
    "cache": "Warm caches"
  },
  "runs": [
    {"id": "A1", "arm": "baseline", "pair": "1", "capture": "captures/base-1.json.gz", "intervals": [1, 2]},
    {"id": "B1", "arm": "candidate", "pair": "1", "capture": "captures/change-1.json.gz", "intervals": [1, 2]},
    {"id": "B2", "arm": "candidate", "pair": "2", "capture": "captures/change-2.json.gz", "intervals": [1, 2]},
    {"id": "A2", "arm": "baseline", "pair": "2", "capture": "captures/base-2.json.gz", "intervals": [1, 2]},
    {"id": "B3", "arm": "candidate", "pair": "3", "status": "failed", "reason": "No benchmark was produced"},
    {"id": "A3", "arm": "baseline", "pair": "3", "status": "excluded", "reason": "The display slept during the run"}
  ]
}
```

Capture paths are relative to the series file. `intervals` is `[START, COUNT]` and may be omitted to include all retained intervals. An included run may supply `sha256` to require that the original capture bytes match that digest. Failed and excluded attempts require a reason and have no capture. Keep them in the series so the report shows every supplied attempt. Reusing the same capture, including a renamed or recompressed copy, is refused as duplicate evidence.

```sh
python3 tools/benchmark_compare.py compare series.json
python3 tools/benchmark_compare.py compare series.json --require-matching-context --json
```

The comparison preserves run order, reports each pair and counts complete pairs separately. Changes are candidate minus baseline; the aggregate reports the mean and range of paired percentage changes. A pair with a failed, excluded or missing arm contributes no paired change.

Recorded context differences, dirty builds and missing identity fields appear in the report. `--require-matching-context` rejects recorded context differences. The recipe records the operator's account of the scene, save, input and caches. Check that the runs reached the same scene: matching metadata and hashes do not prove independent runs or that a code change caused a speed difference. The tool reads existing files and prints Markdown, or JSON with `--json`.

### Run report

Every run of a converted app writes `anyps5-report.json` when it ends through `exit`: which app ran, which build ran it, how far it got, how many frames were presented, shader and missing-function counts. It stays on your machine; nothing is uploaded. The fields are described in [the run report](run-report.md); `docs/run-report.schema.json` is the exact format.

The report is on by default. `--aps5-report=off` on the launch command line or `APS5_REPORT=0` in the environment turns it off, and `--aps5-report=on` or `APS5_REPORT=1` turns it on for a process that is not a converted app; the flag wins over the variable. The app sees the flag in its own arguments. With the report off nothing is collected and nothing is written.

The report is written next to the app's executable. When that folder cannot be written it goes to `reports/<run id>/anyps5-report.json` in the data folder (`$XDG_DATA_HOME/AnyPS5` or `~/.local/share/AnyPS5` on Linux, `%LOCALAPPDATA%\AnyPS5` on Windows, `~/Library/Application Support/AnyPS5` on macOS). The `[run-report] wrote` line on standard error gives the full path of the file. On Windows only the guest's `exit` and `_exit` write a report; a return from the entry writes none. A run that stops on an exception nothing catches (`std::terminate`), such as a call to a function that is not implemented, writes the report with exit `abort` before the terminate handler runs, or after it when the app installed its own handler. A run that is killed or crashes writes no report.

Which milestones a run records depends on the system:

| System | `loaded`, `started` | `firstDraw`, `firstPresent` | `stage`, frames, frame rate |
|---|---|---|---|
| Linux | not recorded | recorded | recorded |
| Windows | recorded with a recent relinker and a runtime that supports the report hook | recorded | recorded |
| macOS | recorded | recorded | recorded |

A missing milestone can mean the run ended earlier or that the system or conversion lacks support for it. Linux and older Windows conversions can reach `first-draw` or `presents` with no `loaded` or `started`. Use `stage` and `framesPresented` to see how far the run was observed to get.

To share a run, attach `anyps5-report.json` to the title's discussion. The runtime filters user names, home folders, host names, addresses and account numbers out of the report and never writes save data. That is a filter, not a guarantee, so read the file before you share it.

### Tracing system library calls

Windows, Linux and macOS. An executable converted with `--trace-imports` records the calls it makes to the libraries named in `APS5_TRACE_CALLS`, a comma-separated list such as `libkernel,libSceSaveData`, or `all`. Without the variable nothing is recorded. If an import has no library label, the tracer uses the filename of the host module containing its function; select that name, such as `libSceAvPlayer.native`, rather than a guest alias. The crash and abort reports then end with the last 64 calls (on macOS, which has no crash report, only an abort prints them): sequence number, thread, library, import name as the executable imports it (a NID) and the caller's address. The last 32 of these calls made by the reporting thread follow, taken from the 65536 most recent calls, so a thread whose calls were pushed out of the last 64 by a busier one still shows them. Then come the 32 most called imports since start-up, with their number of calls.

On Linux, the ELF loader runs executable preinitializers before the entry stub installs the import tracer. The tracer starts recording from the entry stub onward.

```
last traced system library calls (APS5_TRACE_CALLS):
  #1 thread 9384 libkernel.prx k+AXqu2-eBc from 0x0000000000400006 app.exe+0x10006
last traced calls of thread 9384:
  #1 libkernel.prx k+AXqu2-eBc from 0x0000000000400006 app.exe+0x10006
most called traced imports (1 calls in total):
             1 libkernel.prx k+AXqu2-eBc
```

To list every import a title calls during a run that ends without a crash, also set `APS5_TRACE_CALLS_FILE` to a file path. Every 10 seconds the file is rewritten with one line per import called so far, most called first: the number of calls, the library and the import name. It survives a run that is killed, up to its last rewrite.

```
245557 libc.prx gQX+4GDQjpM#guest
3866 libSceAgc.prx 57labkp+rSQ
```

To see the runtime call graph, set `APS5_TRACE_CALLS_GRAPH_FILE` to a JSON path as well. Each edge identifies the consumer image and return-site offset, the imported library and name, the host image that contains the resolved function, and the number of calls observed at that site. The graph includes only traced imports that ran; it does not infer which uncalled static imports would resolve. It records at most 65,536 distinct sites, probes up to 256 table slots per event, and reports events it could not record. If either address cannot be mapped to a loaded image, that image's module and offset are `null` while its raw address remains in the file. The graph is rewritten every 10 seconds and can be summarized with `python tools/runtime_call_graph.py <graph.json>`.

```
APS5_TRACE_CALLS=all APS5_TRACE_CALLS_GRAPH_FILE=call-graph.json ./app
python tools/runtime_call_graph.py call-graph.json --provider libSceAudioOut.guest.prx
```

Use `--consumer` or `--provider` for an exact loaded module name, and `--library` for the guest import library.
`--unresolved` keeps edges where either image could not be resolved. `--limit` caps the result after filtering, with
the highest call counts first. The Markdown call count covers only the displayed edges. In `--json` output,
`total_calls` and `dropped_callsite_events` retain their capture-wide values even when `edges` is filtered or capped.

Limits are listed in the [libc](../dev/debt/libc.md) and [relinker](../dev/debt/relinker.md) technical debt.

### Performance overlay

F10 cycles a performance overlay over the presented image through three states: off, page 1 (the table below), page 2 (a detailed page, the second table), then off again. `ANYPS5_OVERLAY=1` shows page 1 from the first frame and `ANYPS5_OVERLAY=2` page 2; F10 then goes on from there. `ANYPS5_OVERLAY=0` is the same as unset. `ANYPS5_OVERLAY_POS` puts it in a corner of the window: `tl` (top left, the default), `tr`, `bl` or `br`. For either variable an empty value is the same as an unset one, and any other value stops the app at its first frame with an error that names the variable. The key can be moved with `TogglePerformanceOverlay` in the [input mapping](INPUT_MAPPING.md). The text scales with the window height, at a whole multiple of its 5x7 pixel font; on an HDR10 swapchain the overlay is drawn at 203 nits. `ANYPS5_OVERLAY_SCALE=N` (1 to 8) asks for a text scale N; the overlay still shrinks to fit the window.

| Line | Meaning |
|------|---------|
| `PROFILED` | The first line while `APS5_PROFILE_GPU=1` or `APS5_PROFILE_DRAW=1` is set. Those switches add timestamp queries to every batch and timers to every packet, so the numbers of such a run aren't comparable with an unprofiled one. |
| `FPS` | Frames presented per second, over the last second. When the last second holds fewer than two presents (below 1 fps), the rate of the last frame instead, 1000 divided by its time in ms: a frame every 2 s shows `0.50`. Every present counts, including frames a title presents cleared, for example while it loads. |
| `FRAME` | Time between the last two presented frames, in ms. |
| graph | The last 120 frame times, the newest on the right. The full height is the longest of them or twice their average, whichever is larger. |
| `MIN/AVG/MAX` | The shortest, average and longest of the 120 frame times, in ms. |
| `GPU` | GPU time per frame over the last second, or of the last frame below 1 fps, in ms: the span of each recorded batch from its first to its last command, from the timestamp queries of `APS5_PROFILE_GPU=1`. Shown only with that variable. Batches are counted when they complete, so the line trails a sudden change by up to a second, or by a frame below 1 fps. Batches that overlap on different queues each count in full, so the line can exceed `FRAME`. |
| `DRIVER` | CPU time per frame over the last second, or of the last frame below 1 fps, in ms, that the packet workers spent in dispatch and draw packets (the `dispatch` and `draw` time of the `[gpu] worker` line of `APS5_PROFILE_DRAW=1`). Shown only with that variable. Every worker's time counts in full, so with several workers busy at once the line can exceed `FRAME`. |
| `DRAWS` | Draw packets per frame over the last second, or of the last frame below 1 fps, then dispatch packets per frame (`DISPATCH`), as the packet workers execute them; packets that predication skips are not counted. Shown once the title has submitted either. |
| `SHADERS` | Pipelines created in the last second, or during the last frame below 1 fps, then since the start (`TOTAL`): a graphics pipeline for each draw state the pipeline cache had not seen and a compute pipeline for each new dispatch shader. A rise while the app stutters points at pipeline compilation. Shown once a pipeline was created. |
| `VRAM` | Usage and budget of the GPU's largest device-local memory heap from `VK_EXT_memory_budget`, read once a second. Not shown when the driver lacks the extension. |
| `CPU` | CPU package temperature in degrees Celsius, read once a second from the Linux sysfs thermal and hwmon sensors (`/sys/class`). Not shown when no sensor reports one, and not read on Windows. |
| `RAM` | The process's private memory, read once a second: `PrivateUsage` of `GetProcessMemoryInfo` on Windows, `RssAnon` plus `VmSwap` of `/proc/self/status` on Linux. The title's direct memory is shared memory on both systems and is not included. |
| `RES` | The display buffer's size, then the window's swapchain size, for example `RES: 1920X1080 / 2560X1440`. Not shown for frames without a display buffer. |

Times are shown with one decimal below 100 and as whole numbers above; anything above 9999 shows as 9999, so `FRAME` and `MIN/AVG/MAX` read 9999 for frames of 10 s or more. `FPS` has the same format, with two decimals below 1. Counts are whole numbers, in thousands (`12K`) from 10000 and in millions (`3M`) from a million. Memory is in GB of 2^30 bytes. While the overlay is hidden the presentation records nothing for it and the presented image is unchanged; while it is shown, one small render pass draws it over each presented frame. Each draw and dispatch packet and each pipeline creation is counted also while the overlay is hidden, with one increment of a counter that belongs to the packet worker or, for pipelines, a shared one; the memory and the counters are read only while the overlay is shown.

Page 2 is wider, 46 characters, and has no graph. It reads its sources once a second while it is shown, so its rates cover the last second; they appear a second after the page does. A line whose source isn't available in the run is left out, and so is a part of a line.

| Line | Meaning |
|------|---------|
| `FPS`, `FRAME` | As on page 1. |
| `BUSY %` | The share of the last second each queue's packet worker (`Q0` for queue 0, `Q1` for queue 1, and so on) spent on packets, suspends, ends of submissions, rewinds, completions and waits for the draw finisher, as `worker_busy_pct` of the trace summary counts it. From the trace totals. |
| phases | The 5 phases with the most CPU time per frame over the last second, in ms, summed over the driver's threads and named as in the trace summary's `top_phases_ms_per_frame`: a timed scope, or a scope and one of its stages. A scope's time includes the scopes and stages within it, and threads that work at once each count, so the phases can add up to more than `FRAME`. From the trace totals. |
| `Q0 WAIT MS/FRAME` | Time per frame that queue 0's packet worker waited, in ms: `MEM` in packets that wait for guest memory or for rendering to finish, `LOCK` for the GPU lock, `GPU` in the recorder's syncs and serial waits and in command batches' fence waits. A memory wait that syncs the GPU counts in `MEM` and in `GPU`. From the trace totals. |
| `RENDER PASSES/FRAME` | Render passes begun per frame; a draw that continues the open pass begins none. From the trace totals; not shown while an `APS5_TRACE_*` variable is set. |
| `PIPELINES` | `COMPILING`: shader preparations and pipeline-library prebuilds queued or running. `NEW/S`: pipelines created in the last second, as `SHADERS` on page 1. `LEFT`: `COMPILING` divided by `NEW/S`, the seconds left at the current rate; shown only while `NEW/S` is above zero. It is an estimate, and it rises when new work arrives. |
| `HIT %` | `DRAW CACHE`: the share of the draw cache's lookups in the last second that found an entry whose stages all matched. `PIPELINES`: the share of the pipeline cache's lookups that found the pipeline. Each is left out for a second without lookups. |
| `FLIPS/S`, `PRESENTS/S` | The title's flips per second against the frames presented per second. |
| `DROPPED/S`, `REPEATED/S` | Per second: flips not presented because no swapchain image was free (the `dropped` count of the `[present]` line of `APS5_PROFILE_DRAW=1`), and presents of the same display buffer as the present before. |
| `COMMIT` | The system's commit charge against its commit limit, in GB: `CommitTotal` and `CommitLimit` of `GetPerformanceInfo` on Windows, `Committed_AS` and `CommitLimit` of `/proc/meminfo` on Linux, where the limit is enforced only with `vm.overcommit_memory=2`. Then `FAULTS/S`, the process's page faults per second, soft ones included: `PageFaultCount` of `GetProcessMemoryInfo` on Windows, minor plus major faults of `getrusage` on Linux and macOS. macOS reports no commit charge, so the line shows only `FAULTS/S` there. |
| `HOST IMPORTS` | Host memory imports in use, then their size against the import budget, in GB. Not shown on a device that can't import host memory. |
| `CPU COPIES` | Guest memory copied per second by address-based resource builds, for the ranges that no host import or mirror serves, in MB of 2^20 bytes. `CAP`: the largest of those builds in the last second against the copy cap, `APS5_ADDRESS_COPY_MAX_MIB` (64 MiB unless set), past which a build stops the app. |
| `UNIMPLEMENTED` | Calls per second to functions AnyPS5 doesn't implement, then their total since the start. Such a call throws an error, so a count above 0 means the title caught it and went on. |
| `REFUSED SHADERS` | Shaders whose draws or dispatches are skipped. Shown only with `APS5_SKIP_REFUSED_DRAWS=1` or `APS5_SKIP_REFUSED_DISPATCHES=1`; without them a refused shader stops the app. |
| `TITLE`, `PRESENT` | The title ID from the title's `param.json`, and the swapchain's present mode, as `ANYPS5_PRESENT_MODE` names it. |
| `FPS LIMIT` | The value of `ANYPS5_FPS_LIMIT`, on a line of its own after `TITLE` and `PRESENT` and formatted as `FPS` is (`59.94` reads `59.9`), in thousands from 10000. Not shown without a limit. |

The busy shares, the phases, the queue 0 waits and the render passes come from the totals the trace keeps per thread. Showing page 2 turns those totals on, without the event buffers of an `APS5_TRACE_FRAMES` trace: while page 2 is shown, each timed scope on the driver's threads reads the clock twice and adds its time to its thread's totals, and each render pass begun is counted there. Leaving page 2 turns the totals off again. A run with an `APS5_TRACE_*` variable keeps its trace as configured; page 2 then shows those lines only while that trace records. While the overlay is hidden or on page 1, page 2 adds a check per render pass begun (the same check each timed scope already makes), a per-thread count of the bytes each address-based build copies, a count of unimplemented-function calls and the display buffer's address per present; its sources are read only while it is shown.

### Saving the log to a file

Set `ANYPS5_LOG_FILE=<path>` in the environment of a converted executable to keep its log in a file you can attach to a bug report. The executable still prints everything on the terminal; the file receives a copy of what it writes to standard output and standard error: the runtime's log lines, the `[tag]` messages, what the title itself prints there, and the crash and abort reports. `APS5_LOG_TIMESTAMPS` stamps the lines in the file as it does on the terminal. The relinker, the trace files of the `APS5_TRACE_*` variables and the output of programs that do not write to those two streams are not part of it.

```
ANYPS5_LOG_FILE=run.log ./app.elf
```

- The file is opened when the executable loads, and created if it does not exist. A relative path is resolved against the working directory.
- The file is appended to, never truncated, so a title that starts another converted executable keeps writing to the same file and a second run continues below the first. Each start writes one line `[log] ANYPS5_LOG_FILE: appending to this file, process <id>` to the file only. Delete the file first to begin a fresh log. There is no `{pid}` or date expansion in the path.
- Rotation is off by default. `ANYPS5_LOG_MAX_BYTES=<bytes>` sets a size limit (0 or unset: no limit; otherwise from 65536 to 1099511627776). Before a write would pass the limit, the file is renamed to `<path>.1`, older rotated files move up one number, and the file starts again; `ANYPS5_LOG_KEEP=<count>` sets how many rotated files are kept (default 3, from 0 to 100; 0 keeps none). A write is never split between two files, but a write larger than the limit goes into a new file whole. A rotated name that cannot be renamed is left in place and the current file keeps growing. An invalid value stops the executable at load with status 1 and an error that names the variable.
- An empty value is the same as an unset variable. A path that cannot be opened (a missing directory, a directory, no permission) stops the executable before it runs, with status 1 and a message that names `ANYPS5_LOG_FILE`, the path and the operating system error.
- A line produced by one `write` call is written to the file whole: a line of standard output never lands inside a line of standard error. Two threads writing lines longer than the pipe's atomic size (512 bytes on macOS, 4096 on Linux) to the same stream can still interleave, as they do on a terminal. The two streams are copied by two threads, so lines of one stream can come out a few lines before or after lines of the other that were written at nearly the same time. A last line without a newline gets one in the file when the process ends.
- A crash or abort report, and the lines written before it, are written to the file before the process ends. A process ended from outside, by `SIGKILL` or `TerminateProcess` for example, loses what it had written in the last milliseconds.
- The file has no size limit unless `ANYPS5_LOG_MAX_BYTES` is set (see above), and grows for as long as the title logs.
- If the file can no longer be written, for example because the disk is full, the executable prints one line saying so and goes on with the terminal output only.
- While the variable is set the executable runs two extra threads and holds the standard streams in two pipes. A child process the title starts keeps its output in the same pipes, so output it writes after the title exits is lost, and on Linux and macOS the `SIGPIPE` of that write ends it unless it ignores the signal. When the title replaces itself with another executable through `sceSystemServiceLoadExec`, the real streams are handed over first.
- With no console, for example a Windows executable started without one, only the file receives the log.
- On Windows the file was checked with a console, with the output redirected to a file or read through a pipe, and with no console, and the crash report path and the handover to a replacement executable are run by the tests.

### Bug report bundle

Run `python3 tools/bug_report.py --preview` to list the redacted bundle entries and their uncompressed sizes.
The preview creates no ZIP and prints no file contents.

`python3 tools/bug_report.py` gathers what a bug report needs into one zip file: the run report `anyps5-report.json`, the log, the input mapping and the settings file, with your personal details redacted. It also writes `host.txt` with the operating system, machine and Python version, and a `README.txt` that says what was redacted.

- By default it reads `./anyps5-report.json`, the log named by `ANYPS5_LOG_FILE` and the input mapping named by `ANYPS5_INPUT_CONFIG` (or `./anyps5-input.ini`), and writes `bug-report.zip`. It also includes `./anyps5-settings.ini`, the [settings file](#settings-file), when it exists. Use `--report`, `--log`, `--input-config`, `--settings-file` and `--out` to choose other files.
- The bundle includes `anyps5-settings.txt` with redacted values for `ANYPS5_*` and `APS5_*` variables set in the environment of the bundling command. Run it with the same settings used to launch the app to record those settings.
- If the report names a title, the tool looks for `anyps5-input.<TITLEID>.ini` beside the shared mapping, even if the shared file is absent. The bundle includes that title's overrides as `anyps5-input-profile.ini`.
- Redaction replaces your home directory with `~`, your user and host names with `<user>` and `<host>`, IPv4 addresses with `<ip>`, and controller serials in `ANYPS5_PAD_PLAYER_<n>_SERIAL` and in the connection log with `<serial>`. It matches whole words only, so a user name inside another word is not changed. It does not know other personal details, such as a name typed into a title, a file name that contains your name, or an IPv6 address; open the bundle and check it before you attach it.
- A missing log, input mapping or settings file is left out of the bundle. The run report must be valid JSON. An existing bundle is never overwritten: the command exits with status 1 and names the file.

### Frame watchdog

`ANYPS5_HANG_SECONDS=<seconds>` (default 0, off; from 1 to 86400) starts a watchdog thread in the executable's window. When no frame has reached the window for that many seconds, it writes one line to standard error, and so to `ANYPS5_LOG_FILE` when that is set: `no frame for <N> s; last stage: frame presented to the window; shader compilation can take seconds, so this line is a warning and not a hang report`. It writes once for each run of missing frames and again only after a new frame arrives. It never stops, pauses or kills the title. A value that is not a number of seconds in that range is reported on standard error and the watchdog stays off. The watchdog stops when the window is destroyed.

Shader compilation and loading can keep a title without frames for seconds. The line therefore means that no frame came, not that the title is stuck.

### Controller status panel

A small panel over the presented image lists the controllers of the four player slots, one line for each slot that has had a controller since the app started (with `ANYPS5_PAD_STATUS` unset or 0, since the first F9 press, because controllers are not tracked before that): `P1 DUALSENSE  WIRED`, `P2 XBOX  BATTERY MEDIUM`, `P3 DISCONNECTED`. It is never shown permanently: it disappears 4 seconds after the last thing that showed it. With no controller seen yet it reads `NO CONTROLLER`.

Press F9 (the default `ShowPadStatus` binding) to show the panel in the app window. Triggering the action again restarts the four-second timer. You can bind it to another key or a `PAD:` chord in the [input mapping](INPUT_MAPPING.md). With `ANYPS5_PAD_STATUS=1` it also appears by itself when a controller connects (including a controller already connected when the app starts), disconnects, is replaced by another one in its slot, or its battery enters a lower class (full, medium, low, empty); each new event starts the 4 seconds again. With `ANYPS5_PAD_STATUS=0` or the variable unset, the panel appears only when you trigger `ShowPadStatus`. For this variable an empty value is the same as an unset one, and any other value stops the app when video output starts, with an error that names the variable.

A line shows the controller's player number, type and power. A controller with a configured serial reconnects to its assigned player. Other controllers take the lowest free unreserved slot, which can be a different player. See [stable player assignment](INPUT_MAPPING.md#stable-player-assignment). The type is `DUALSENSE`, `DUALSHOCK 4`, `DUALSHOCK 3`, `XBOX` or `SWITCH`; for any other controller it is the name SDL reports, reduced to the characters of the overlay font and cut to 12 characters with a final dot, or `PAD` when SDL gives no name. The power is `WIRED` or one of SDL's battery classes, `BATTERY EMPTY` (up to 5%), `BATTERY LOW` (up to 20%), `BATTERY MEDIUM` (up to 70%) and `BATTERY FULL`; a controller whose driver or connection reports no level reads `BATTERY UNKNOWN`. What is reported depends on SDL, the operating system and the controller.

The panel uses the font and scale of the [performance overlay](#performance-overlay) and sits in the corner mirrored horizontally from `ANYPS5_OVERLAY_POS`, the top right by default, so it never covers that overlay. While the system on-screen keyboard is shown the panel is not drawn, and its 4 seconds keep running. Screenshots do not include it. While it is hidden, which is always so unless F9 or `ANYPS5_PAD_STATUS=1` shows it, nothing is drawn, no render pass or memory is allocated for it and the presented image is unchanged. What still runs is a lock and a clock read in each present and in each video-out loop pass, to see whether the panel is wanted. With `ANYPS5_PAD_STATUS` unset or 0 and no F9 press, no controller name is copied and no battery level is read for it; they are read on every loop pass with `ANYPS5_PAD_STATUS=1`, and while the panel is shown after F9.

### PSN-only dialogs

Some system dialogs need PlayStation Network: the profile, the friend list, the store, the invitation dialog, the Facebook link and the authorized-apps dialog. AnyPS5 does not provide PlayStation Network, so these dialogs finish at once with the same answer as a cancel, and nothing is shown. The web browser dialog is not known to need PlayStation Network, so its notice only says that the system feature is not available.

Set `ANYPS5_PSN_DIALOGS=show` to show a notice on the app's screen when one of these dialogs opens. The notice has one OK button and takes the controller until it is answered. It is not shown again within two seconds of the previous one, and it is not shown while another dialog or notice is showing. The app's result is the same either way. `silent`, an unset variable and an empty one show nothing. Any other value stops the app at its first such dialog with an error that names `ANYPS5_PSN_DIALOGS`.

### Linux crash report

On Linux x86-64, a `SIGSEGV`, `SIGBUS`, `SIGILL` or `SIGFPE` that nothing else handles prints a report to stderr, and to the log file when `ANYPS5_LOG_FILE` is set, before the process ends with that signal:

- the signal, its `si_code`, the fault address and the thread ID;
- `rip`, as an address and as the mapped file plus its offset in that file, for example `app.elf+0xc77cda` or `libkernel.prx+0xc7e30`;
- `guest abort()` for `int 0x45`, or `guest assert/break` for `int 0x41`, when the kernel's general-protection context and readable instruction bytes identify that interrupt;
- the sixteen general registers;
- the return addresses of the `rbp` frame chain, up to 32;
- up to 24 stack words within 32 KiB above `rsp` that point at executable mappings.

With `--trace-imports` and `APS5_TRACE_CALLS`, the last traced calls follow, as in the abort report. An offset in a guest module or the executable can be disassembled from the converted file at that file offset.

### Windows crash diagnostics

When a register points at readable memory that starts with at least four printable ASCII characters, either as UTF-16LE or as single bytes, the crash report prints that text after the register memory dump, as `[r13] u"..."` for UTF-16LE or `[rdi] "..."` for single bytes. The text ends at a NUL, at the first character that is not printable ASCII, a tab, a line feed or a carriage return, after 512 characters or at the end of readable memory. Tabs, line breaks, quotes and backslashes are escaped, and `...` after the closing quote means that no NUL ended the text within those limits.

Set `APS5_CRASH_INDIRECT_MEMORY=1` before launching the executable to include up to 64 bytes from each pointer found in the register memory dump. The report labels each block with its register, pointer offset and target address. Inaccessible, incomplete and executable targets are skipped. This additional dump is disabled when the variable is unset or empty.

Set `APS5_CRASH_STACK_BYTES=<n>` to print, after the stack return address candidates, the faulting thread's stack words from `rsp` for `n` bytes (at most 1048576, decimal or `0x` hexadecimal), four words per line with their offset from `rsp`. Below them the report prints eight words at every distinct stack word that points at readable, non-executable memory outside the thread's stack, labelled with the word's offset and the address it holds, up to 256 addresses. This shows the objects the caller frames kept, such as the `this` of a destructor or the buffer of a container. The dump stops at the first unreadable stack page, and nothing is printed when the variable is unset, empty or 0.

The report lists the other threads of the process, up to 128 of them (a line says how many were left out), with their `rip`, `rsp`, `rbp` and the return addresses of its `rbp` frame chain. A thread whose chain yields fewer than two frames, such as one waiting inside `ntdll.dll` or in code built without frame pointers, also gets up to 24 stack return address candidates: the words in the 32 KiB above its `rsp` that point at executable memory, read while the thread is suspended. Like the candidates of the faulting thread they are a scan, not an unwind, so stale return addresses of finished calls can appear among them.

### GPU submission rings and stall dumps

Each GPU queue keeps its last 16 command buffer submissions: when each was submitted, its serial, size and guest address, and a copy of its first 512 dwords after indirect buffers are inlined. `APS5_PM4_RING=<n>` keeps the last `n` instead, from 0 to 4096; 0 keeps none, and any other value stops the title at its first submission. `APS5_PM4_RING_WORDS=<n>` keeps the first `n` dwords of each submission instead of 512, from 1 to 65536; the two settings multiplied must not exceed 4194304 dwords, which is 16 MiB per queue. The rings are printed to stderr, one line per submission and one per decoded packet, when the Windows crash report runs: an unhandled exception, `abort()`, an invalid CRT parameter or the timed dump of `APS5_HANG_DUMP_SECS`. After its first line the dump names every submit call that has entered the driver and is not accepted yet, so it is not in a ring: its queue, its size, the stage it is in (reading its commands, waiting for flip room, held behind earlier flips, waiting for shader preparation, or waiting for the submission lock) and for how long; or it says that no submit call is waiting. A `WAIT_REG_MEM` that reports a timeout prints the same lines, which tells a label whose writer is held inside the driver from one the title has not submitted. The second line of a dump gives the time it was taken on the same clock as the submissions, and a dump of `APS5_STALL_WATCHDOG_SECS` adds how long the wait has lasted in total, because the watchdog period counts only the time without progress. Each queue that has executed a packet gets a `worker:` line with the serial and packet offset its worker is inside, or finished last.

With `APS5_STALL_WATCHDOG_SECS=<n>`, a queue that has waited `n` seconds without progress in a `WAIT_REG_MEM`, a `REWIND` or behind queue 0 prints the rings once for that wait, and the title keeps running. A `WAIT_REG_MEM` progresses while any other packet runs or completes, as for `APS5_GPU_WAIT_TIMEOUT_MS`. A wait that is four periods old while other packets keep resetting its clock prints the rings once too, with `is still waiting after` in place of `has not progressed`, so a wait hidden by a busy queue still shows. `n` is from 0 to 86400 and 0, the default, disables the watchdog; any other value stops the title at its first submission, as for `APS5_PM4_RING`. While the rings are printed for a queue held behind queue 0, new submissions and the other queues wait.

With `ANYPS5_STALL_PROMPT=1` as well, the first time a watched wait expires the host shows a message box: `Wait` keeps the title running, and `Quit` ends it with exit code 124 after the rings are printed. After `Wait`, the box comes back one period later, at most three times for the same wait; the rings are printed once per wait in any case. Only one box is open at a time, and a wait that finds it open is asked after that box is answered. If no message box can be shown, the rings are printed and the title keeps running. Unset or `0`, the default, shows no box; any other value than `0` or `1` stops the title at its first submission. Without the prompt the watchdog never ends a title: it prints the rings once for each wait and the title keeps running.

## Exit codes

`0`: conversion succeeded, or help or the version was displayed. `1`: invalid arguments, or a `--verify-patches` entry that is a mismatch. `2`: conversion failed; the error is printed to stderr. With `--autorun`, successful conversion returns the launched application's exit code.

## Import audit

[`tools/import_audit.py`](../../tools/import_audit.py) lists the system functions a converted app imports and whether the built libraries provide them, before the app is launched. It needs Python 3 and nothing else.

```sh
relinker --registry source/input.elf app.elf
python3 tools/import_audit.py app.registry.json app.libc.prx.guest.prx.registry.json --libs build/core/libs/libs --modules source/sce_module
```

`--registry` writes `app.registry.json` for the executable and one `app.<module>.registry.json` for each converted bundled module; pass all of them. When a module's registry is passed with the executable's registry, the audit takes the module's imports from that registry and omits the module file name from those records. An ELF module in `--modules` supplies its exports and needed libraries and, from its `PT_DYNAMIC` segment, its `DT_SONAME` and declared module names, and supplies its guest imports when its registry is absent. A converted Windows PE `*.guest.prx` supplies exports only. Pass its registry to include its guest imports. `--libs` is the directory the `libs` target fills ([build instructions](../dev/BUILD.md)); the exports are read from the built `.prx` files, so the result matches what the loader finds. Imports are counted once per NID and library, and every reference lands in exactly one class:

| Class | Meaning |
|-------|---------|
| `implemented` | A built library exports the NID and its function is not a throwing stub. |
| `partial` | Exported, but the function throws for inputs whose behaviour is unknown. |
| `stub` | Exported, but the whole function calls `NotImplemented_nid_no_patch`: the app loads and throws when it calls it. |
| `absent` | No built library that the loader searches exports the NID: the loader fails. |
| `module` | The import names a library that matches a title module in `--modules`, by the rules below, and that module exports the symbol or its NID. On Windows, if only the NID matches a converted PE module, the audit also reports a name mismatch. |

An import that names a library requires the literal export name. If its implementation is found only by hashing the import name, it still counts as `implemented` or `stub`, but the report lists the name mismatch, sets `symbol_mismatch` on the JSON import record and counts it in the summary, and exits with code 1. A strong import with a name mismatch is a current stop. For an import without a library, the audit tries the name and then its NID unless the registry records the exact Linux lookup.

For Linux executables, `--registry` records `linuxLookup` on unqualified imports that use a plain host symbol. This is the exact name or NID in the converted ELF. The audit checks only that spelling in the built libraries. It still counts exports from libraries outside the executable's dependency graph. JSON import records and current stops keep the original `nid` and report the emitted spelling in `linux_lookup`. Different lookups of the same name count separately. Regenerate older registries to enable this check. Imports bound to a bundled module, module registries and other platforms keep their existing behavior.

If Linux reports `undefined symbol` after the audit exits with `0`, match the symbol to `linux_lookup` and check the `DT_NEEDED` entries with `readelf -d`. For example, suppose `output.elf` needs only `host.prx` and only `a.prx` and `b.prx` export `shared`. The audit lists both candidates in `providers`. Run `readelf -d output.elf libs/host.prx`. If `host.prx` needs both libraries, their order can affect which one supplies `shared`. If it needs neither and nothing else loads them, the symbol remains undefined.

For Windows imports from the host `libSceLibcInternal.prx`, startup tries that library and the host `libc.prx` before an eligible guest libc. The optional `guestLibcFallback` registry field names that guest. When present, the audit includes it as `guest_libc_fallback` in JSON import records and corresponding stops. The audit reports `module` only if both hosts lack the name and the guest exports it exactly. The relinker omits the field for zero-return placeholders and when executables disagree about a shared module's fallback. Regenerate older registries with `--registry` and use the matching `.needed.json` files and converted modules from the same run with `--modules`.

Module registries mark ELF weak imports with `"weak": true`, allowing the audit's current-stop selection to skip them. Strong imports omit the field. Older module registries do not preserve weak bindings; regenerate them to distinguish optional imports.

ELF modules in `--modules` are audited regardless of filename: their undefined symbols are classified against the built libraries and the other modules' exports, with the module file named in the report, and the libraries they need must have a file in `--libs` or match a module in `--modules`. A module whose registry is passed with the executable's registry has its imports counted from that registry instead, and they are not marked with its file name; the libraries it needs are still read from its file. Ordinary non-module sidecars are ignored; malformed ELF, fSELF containers and non-ELF files with module extensions remain errors; the converted `*.guest.prx` PE modules of a Windows build are accepted, and any other PE file is an error. The audit reads dynamic tables from ELF section headers or, for sectionless files, from `PT_DYNAMIC` and a SysV or GNU hash table. When both views are present, their import, export and dependency inventories must agree; contradictory metadata is an error. A PS4 module has no `DT_STRTAB` or `DT_SYMTAB`: the SCE tags `0x61000035` and `0x61000039` give the offsets of its string and symbol tables in its SCE dynamic library data segment (`0x61000000`), `0x61000037` and `0x6100003b` give the string table size and the symbol entry size, and `0x6100003f` gives the symbol table size. A module that names both standard and SCE tables is an error; the `0x6100003f` that PS5 modules carry beside their standard tables does not change how they are read.

The audit matches a library that an import names, or that the executable or a module needs, to a title module in `--modules` by the first of these that applies: the module's file name (for a converted module also that name without `.guest.prx`) or its `DT_SONAME`; the file name without its `.prx`, `.sprx`, `.suprx` or `.debug_prx` suffix, when both names have one; a module name the file declares (SCE tags `0x6100000d` and `0x61000043`), equal to the library or to the library without that suffix. File names ignore case on a Windows build. When the original ELF and its single corresponding converted PE are both in the audited module folders, the PE must export the import’s requested name. A SONAME and a declared name are case-sensitive on every output, and a SONAME match precedes a file name that differs from the library only by case. The relinker applies the suffix step only to libraries the executable itself needs; the audit applies it to every library.

The SONAME and the declared names are read from the unconverted ELF modules. A converted `*.guest.prx` carries at most its own output file name as SONAME, not the original SONAME or the declared names: when `--modules` holds only converted modules, a library the relinker matched by SONAME or declared name is reported missing, and its imports are classified against the built libraries only. Pass the folders of the ELF modules the relinker read, such as `source/sce_module` in the example; `tools/audit_dump.py` does. A module file the relinker skips as a [backup copy](#where-to-put-the-files) of another file in the same `--modules` directory is matched by its file name only.

A SONAME that more than one module has or that is another module's file name, and a module name that more than one module declares, match nothing. The relinker refuses such a set of modules, so the folder holds files it did not read, and the library is matched by the file-name steps alone. So is the library of an import for which the registry records `guestLibcFallback`: the field shows that the relinker treated it as a host library.

Each registry has a companion with the same prefix and the suffix `.needed.json`, listing its host library dependencies, including declared `DT_NEEDED` entries with no imports. Dependencies supplied by converted bundled modules, including their aliases, are omitted. The executable's companion includes host dependencies of its bundled modules. The audit reads these companions automatically; keep them beside the registries. Older registries without companions still work, but cannot report dependencies that have no imports; regenerate them with `--registry` to include those dependencies.

The report also lists needed libraries that have no file in `--libs` and match no module in `--modules`, including dependencies with zero imports. These do not increase the import or reference counts. Windows can skip a missing dependency when no import needs it; Linux still needs the file. A module file read without its registry does not say which library its imports come from, so a library such a module needs counts one import when any of the module's imports is absent. The audit also lists imports exported only by a library other than the one they name; those resolve on Linux and can fail on Windows.

For a Windows import that names a host library, the startup code can fall back to `libc.prx` only if the executable lists that exact name after suffix normalization or the relinker adds it for a kernel library or `libSceLibcInternal.prx`. A host DLL's own dependency on libc does not enable this fallback. When the companions list the named host, the audit excludes an unsearched libc export and lists it in `unsearched_providers` if the import is absent.

On a Windows build with companions, an import without a library counts only what the entry stub searches: the title's modules, the libraries the companions list, the kernel family when one of them is a kernel library, and `libc.prx` when one is a kernel library or `libSceLibcInternal.prx`. An import that only other built libraries export is `absent`; its JSON import record lists them in `unsearched_providers`, and the summary and the report count them per library. The companions of all registries passed are pooled, so pass the registries of one executable and its modules together, with every folder that holds the title's converted modules in `--modules`: an import that only a title module provides counts as `absent` when that module's folder is missing. When no companion lists a library, and on a Linux build, every built library still counts.

On Windows, loading a DLL does not make its exports available to every import. If the companions identify the requested host and only unrelated Windows libraries export the symbol, the audit reports `absent` and lists those libraries in `unsearched_providers`. This fails the audit even without `--strict-providers`. A weak import does not become a current stop. The check allows libc and, for kernel imports, the other kernel libraries. It skips `libSceLibcInternal.prx` imports and the platform TLS resolver because startup can resolve them through other paths.

The audit also walks the built libraries' own host dependencies: each `.prx` under `--libs` has its PE imports (or ELF `DT_NEEDED` entries) checked for `.prx` names with no file in `--libs` or `--modules`, following present libraries transitively. Gaps fail the audit and are reported as `Importer: <root> Chain: <root> -> ... -> <missing>` lines, since the loader fails on them even when every app import resolves.

| Option | Effect |
|--------|--------|
| `--libs <dir>` | Built `.prx` directory. Required; repeat for several. |
| `--modules <dir>` | Directory of the title's own modules; repeat for several. |
| `--source <dir>` | `core/libs/prx` tree that is searched for throwing stubs. Defaults to this repository's. |
| `--strict-stubs` | Also exit with code `1` when an import has class `stub`, weak imports and the imports of `--modules` files included. `partial` imports do not count. |
| `--strict-partial` | Also exit with code `1` when an import has class `partial`. Use `--strict-stubs` too to reject both classes. |
| `--strict-providers` | Also exit with code `1` when an import that names a library is exported only by another library. `module` imports and imports that `libc.prx` exports do not count. |
| `--names <file>` | NID and name per line, as in `aerolib.csv` from [`tools/nid_names.py`](../../tools/nid_names.py); names the absent imports. Never downloaded; a name that does not hash to its NID is marked. |
| `--json <file>` | Full result, stamped with the repository's commit and whether its tree was modified. |

Registry `nid` fields may contain either encoded NIDs or ordinary ELF symbol names such as `strcmp`. Imports are matched against literal exports first, then against their computed NIDs when the literal lookup misses. Reports retain the original import name. Export availability does not establish that every platform loader supports that lookup path.

The audit exits with `0` when it passes. It exits with `1` for `absent` imports, import name mismatches, needed libraries or library host dependencies without a file, or findings rejected by `--strict-stubs`, `--strict-partial` or `--strict-providers`. It exits with `2` for invalid arguments or an input or output error.

A module registry lists `nid`, `library` and `targetOffset` for each relocation against a function that no other bundled module exports, without the `#` suffix of the executable's NIDs.

## Patching imports of native applications

`nid_patcher --exec <file> [file2 ...]` patches imports in place and preserves the application's exports. It detects PE, ELF64 and Mach-O64 from file contents. No library name is required. Build a separate executable for each target platform.

By default, imports use the library export naming rules: `_nid_no_patch` and `SDL_*` stay unchanged; `_nid_no_patch_cut` is removed without hashing; `_nid_postfix` and numeric `_nid_disambig` suffixes are removed before computing the NID. When both `foo` and `foo_nid_postfix` are imported, `foo` stays unchanged. These rules also apply to host imports unless they are explicitly preserved.

`nid_patcher --exec --only-sce <file>` restricts renaming to names starting with `sce` (case-insensitive) or ending with `_nid_postfix`. Both modes accept `--preserve-exports <unpatched-library>` or `--preserve-export-list <export-list>` for explicit exclusions. The existing `nid_patcher <library_name> <file>` mode is unchanged.

Unsupported layouts fail before the input file is written.
