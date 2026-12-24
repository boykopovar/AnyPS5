# libkernel

## change [Clock id 20]

- [Clock id 20](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) runs at the host monotonic rate in 1/32768 s steps truncated to microseconds, as a payload process on a PS5 (firmware 13.60) read it over 3 runs of 65 s. One on firmware 13.590.001 read 1/64 of that rate over 60 s ([#15725](https://github.com/boykopovar/AnyPS5/issues/15725)), and the difference is unexplained. The console's origin is not the host monotonic one used here (firmware 11.60 read 79,200 s below uptime, [#16437](https://github.com/boykopovar/AnyPS5/pull/16437)). A firmware 12.00 raw syscall probe got `EINVAL` for id 20. A title process and the retail export are unmeasured.
