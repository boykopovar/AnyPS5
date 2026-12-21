# libc

## change [acosf]

- [acosf](../../../core/libs/prx/libc/src/Math.cpp) (libc) - unmasked exceptions, other SDK builds' subnormal flags and FMA-contracted copies are unmeasured; the PPSA10122 module compared in #23411 raises `FE_INEXACT` on subnormal inputs without the denormal-operand flag, as here. For |x| > 1, the infinities and NaN, quiet NaN included, it stores `EDOM` and raises `FE_INVALID` and returns the same NaNs as titles' `libc.prx` (PPSA07923, PPSA13934). For |x| <= 1 it follows the `acosf` of the `libc.prx` bundled with PPSA28319 (disassembly): msun's [`e_acosf.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/e_acosf.c), with the same constants, `pio2_lo` read at run time and the `0xfffff000` mask on `sqrtf(z)`. PPSA13934's FMA-contracted build differs by 1 ulp on 129,170 inputs (#9668), so no single port matches every title's last bit.
