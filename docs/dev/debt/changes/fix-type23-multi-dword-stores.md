# shader

## change [Buffer descriptor type]

- [Buffer descriptor type](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) - a V# TYPE (word 3 bits 30-31) other than 0 throws `buffer descriptor uses an unsupported type`, except TYPE 2 loads and the TYPE 3 indexed buffers handled elsewhere. PS5 (12.20): TYPE 2/3 stores wrote nothing without faulting; loads and GLC atomics left the destination VGPR; TYPE 1 faulted. TYPE 0 with FORMAT 0 returned 0 for loads and wrote nothing. Multi-dword/components through TYPE 2 behave like single-dword stores (PC RDNA2 only). A TYPE 2 vector load selects the previous destination; D16 preserves its halves. Unmeasured: `tbuffer_*`, scalar loads, FORMAT above 77, GCN shaders and run-time V#s; they still throw. Closes when measured on a PS5.
