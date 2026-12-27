# Native pipeline: JIR1, AOT and C ABI

JIR1 is a structured, versioned target-neutral intermediate representation for
the native integer/bool and literal-string subset. It contains operation
records (e.g. `proc`, `local`, `invoke`, `bin`, `branch`), not embedded
Jau source or target instruction text. It uses the same native lowering
engine as direct source builds; JauAS reads and validates the serialized IR
before its existing x86 machine-code encoder produces ELF/COFF. The format is
intentionally inspectable and is not an encryption or obfuscation layer.

## Compile once, target later

```sh
jauc ir math.jau --library -o math.jir
jauas math.jir --target linux-x86_64 -O3 -o math.o
jauas math.jir --target linux-x86 -O3 -o math32.o
jauas math.jir --target windows-x86_64 -O3 -o math.obj
jauas math.jir --target windows-x86 -O3 -o math32.obj
```

Omit `--library` when you need the native program entry point. The output
from JauAS is a real relocatable object, not an executable; link it with
JauLD on Windows or the system linker on Linux. For instance:

```sh
jauc ir app.jau -o app.jir
jauas app.jir --target linux-x86_64 -O3 -o app.o
cc -no-pie app.o -o app
jauas app.jir --target windows-x86_64 -O3 -o app.obj
jauld app.obj --target windows-x86_64 --entry main -o app.exe
```

Choose the target and optimization level in JauAS, not `jauc ir`.
The IR does not contain target-specific package link inputs or imports; pass
native objects/libraries explicitly at link time. Use explicit foreign
function declarations. Dynamic strings, arrays and indexed access are outside JIR1; use the [JIR2 portable backend](JIR2.md) for native builds of these features. Original `jauc asm` and plain x86 assembly input to JauAS remain
supported.

## Native optimization levels

- O0: reference native code generation.
- O1: remove adjacent push/pop pairs, turn cross-register pairs into moves,
  and avoid accumulating discarded expression results.
- O2: use direct register operands, immediate adds/subtracts and direct
  conditional branches without materializing a boolean.
- O3: fold bounded pure integer expression trees (never discard an
  effectful call), and reduce multiplication by powers of two to shifts, encode immediate bitwise/shift operations, and allocate a bounded register bank for leaf loops.
  All lower-level optimizations remain enabled.

These stages apply to PE32, PE32+, ELF32 and ELF64. Native defaults to O0 for
compatibility; request the level explicitly. Use `--aot-only` for direct
`native` builds when a VM fallback is unacceptable. VM/JBC optimization stays
disabled. The release PE provenance section contains only the compiler and
version label. This does not conceal native machine code or its platform.

Run the equivalent-kernel benchmark on Linux x86-64:

```sh
python3 tools/benchmark_aot.py --jauc ./build/jauc --iterations 20000000 --samples 7
```

The benchmark measures the timed computation (not process startup), checks
every checksum and reports medians for all Jau levels and C++ O3. Performance
depends on the program, CPU and compiler; it is not guaranteed to beat C++ or
Rust. The regression test also verifies that object sizes shrink for its
selected input and all levels produce the same output.

## Calling Jau from native languages

```jau
func add(a,b) { return a+b; }
```

```sh
jauc obj math.jau --target linux-x86_64 -O3 -o math.o
jauc header math.jau --target linux-x86_64 -o math.h
```

The generated header declares `intptr_t jau_fn_add(intptr_t,intptr_t)`
and includes an extern "C" guard for C++. Compile/link with `cc` or `c++`
and the object. Rust example (Linux x64):

```rust
extern "C" {
    fn jau_fn_add(a: isize, b: isize) -> isize;
}
fn main() {
    // SAFETY: word-sized integer values match the C ABI.
    assert_eq!(unsafe { jau_fn_add(19,23) },42);
}
```

```sh
rustc --edition 2021 main.rs -C link-arg=math.o -o main
```

For Windows, generate a matching COFF object and link it with a matching
MSVC/MinGW or Rust target (the existing DLL export mode is also supported).
The interface uses the platform calling convention and signed machine-word
values, 64-bit on x86-64 and 32-bit on x86. Calling foreign code and passing
addresses remains unsafe: this is not a Rust-style borrow checker, and the
header does not encode ownership, pointer lifetimes, or rich types.

## Safety and compatibility

Native frames reserve space for actual local slots instead of a fixed buffer;
unknown variables and known-call arity errors fail compilation, conditionally
initialized slots start at zero, and stack alignment is preserved at nested
calls. Functions are limited to 256 machine-word slots to avoid large Windows
stack frames without stack-probing support. Existing x64 register-argument
limits remain (four on Windows, six on Linux). The JIR reader bounds file
size, nesting and instruction counts; the VM bytecode loader rejects malformed
headers, operands and counts and the VM checks operand-stack and call-frame
boundaries. It also checks native-word conversion and shift ranges. These
are specific hardening improvements, not a guarantee of complete memory
safety. Native recursion, platform unwind support, FFI pointers, and VM
resource exhaustion still require additional engineering.
