# relinker

## add Functional

- An executable's `R_X86_64_DTPMOD64` or `R_X86_64_DTPOFF64` against an imported `STT_TLS` symbol still fails the conversion in Windows output when the symbol is weak, when DTPMOD64 has a nonzero addend (FreeBSD 11.4 rtld ignores it), or unless exactly one guest module among the declared providers exports the name as `STT_TLS` ([guest module builder](../../../core/relinker/relinker/src/guest/GuestModuleBuilder.cpp)); a host library cannot provide it. `R_X86_64_TPOFF64` against an import and the macOS output still reject it. The accepted pair ([relocation builder](../../../core/relinker/elfpatcher/src/windows/WindowsRelocationBuilder.cpp)) overwrites the slot, where rtld adds to its contents. Until Dawn (CUSA02636), whose eboot imports `JHvEnCQLPQI` from its bundled libc.prx this way ([#3093](https://github.com/boykopovar/AnyPS5/issues/3093)), was not retested. Closes when: CUSA02636 is converted and run past this import.
