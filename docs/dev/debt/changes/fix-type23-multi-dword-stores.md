# shader

## change [Buffer descriptor type]

- [Buffer descriptor type](../../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) - a V# TYPE (word 3 bits 30-31) other than 0 throws `buffer descriptor uses an unsupported type`, except TYPE 2 read-only non-atomic loads and TYPE 3 indexed buffers. PS5 (12.20): TYPE 2/3 stores wrote nothing without faulting; loads and GLC atomics left the destination VGPR; TYPE 1 faulted. TYPE 0 with FORMAT 0 returned 0 for loads and wrote nothing. Multi-dword/components through TYPE 2 behave like single-dword stores (PC RDNA2 only). TYPE 2 loads select the previous destination (runtime V#s too); D16 preserves its halves. Scalar loads in buffers with vector, formatted, written or atomic accesses still depend on the type check; a buffer only scalar loads read materializes as TYPE 0. Unmeasured: `tbuffer_*`, those scalar cases, FORMAT above 77, GCN and non-indexed run-time TYPE 3 V#s; they still throw. Closes when measured on PS5.
