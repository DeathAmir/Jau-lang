# JIR2 portable AOT (experimental)
JIR1 remains supported for the existing freestanding x86 backend. JIR2 is
versioned, target-independent stack assembly: a constant pool, global slots,
foreign declarations, function frames, numeric labels, explicit loads, stores,
ALU operations and branches. The assembler validates operands, call arity,
control flow and stack heights before native code generation. It emits C++17
with ahead-of-time functions and direct branches, then invokes a target compiler.
The generated program includes runtime helpers, not the Jau parser, bytecode
VM or a JBC payload. JIR2 is not a CPU ISA, encryption or obfuscation format.

## Build
```sh
jauc ir2 tests/jir2_dynamic.jau -o app.jir2
jauas app.jir2 --exe --target linux-x86_64 -O2 -o app
jauc native tests/jir2_dynamic.jau --backend portable --aot-only -O1 -o app
jauc native tests/jir2_dynamic.jau --target android-arm64 --ndk /path/to/ndk --api 21 -O2 -o app
jauc shared tests/jir2_library.jau --target android-arm64 --ndk /path/to/ndk -o libjau.so
jauc header tests/jir2_library.jau --backend portable -o jau.h
```

Android targets: android-armv7 (armeabi-v7a), android-arm64 (arm64-v8a),
android-x86, android-x86_64. Uses NDK clang/LLVM and Android libc, not Linux
glibc. API 21 minimum; NDK must be installed. ELF PIE, shared library,
relocatable object and archive outputs are supported; no APK, JNI glue,
manifest or permissions are generated. Device execution is distinct from
cross-linking. OS sandbox and permissions always apply.

Desktop portable builds require C++17 tooling, including 32-bit libraries for
32-bit targets. Set JAU_PORTABLE_CXX to a compatible compiler if needed.
The original native backend remains available and VM fallback now requires
explicit --vm-fallback; --backend portable selects JIR2 directly.

O0/O1/O2/O3 are actual target compiler optimization levels. JIR2 IR creation
does not execute user computations. A module above 20,000 instructions is
limited to O1 when O2/O3 is requested; the driver reports the effective level.
This is a work-size heuristic, not a hard compilation-time limit. Runtime
performance depends on workload; dynamic values can be slower than typed C++.

The source directive `use "relative.jau"` is equivalent to import; it resolves
source through the existing import and package resolver and compiles included
functions into the same native module. Native object/package dependencies need
target-compatible linkage; portable native package auto-link metadata and APK
packaging are not yet implemented.

C ABI: generated library symbols are `jau_fn_NAME` with intptr_t arguments
and result. Strings passed to foreign functions have call-scoped lifetimes;
arrays and managed strings are not a stable foreign ABI. Use a generated
header in C/C++ or `extern "C"` with isize in Rust. Native errors at exported
word ABI boundaries terminate the process, rather than unwind across C.
Foreign code is not memory-safe; ordinary Jau arrays and managed values are
checked, with bounded recursion. This is not a proof of memory safety.

The current JauPM and source-module pipeline is a bootstrap milestone. The
existing stage-1 bootstrap supports only a limited subset, not a complete
self-hosted compiler. JIR2 uses the existing C++ front end, so full self-hosting
is still future work.
