#!/usr/bin/env bash
set -euo pipefail
jauc="$(realpath "$1")"
jauas="$(realpath "$2")"
root="$(realpath "$3")"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
"$jauc" run "$root/tests/jir2_dynamic.jau" >expected
"$jauc" ir2 "$root/tests/jir2_dynamic.jau" -o main.jir2
"$jauas" main.jir2 --exe --target linux-x86_64 -O1 -o main
./main >actual
diff -u expected actual
printf 'Jau-JIR2-AOT-native\n285\n3.5\n9\n' >known
diff -u known actual
"$jauc" native "$root/tests/jir2_dynamic.jau" --backend portable --aot-only -O2 -o direct
./direct >actual
diff -u known actual
"$jauc" header "$root/tests/jir2_library.jau" --backend portable -o jau.h
"$jauc" shared "$root/tests/jir2_library.jau" --backend portable -O1 -o libjau.so
printf '#include "jau.h"\nint main(void){return jau_fn_answer(10)!=286;}\n' >consumer.c
cc consumer.c -L. -ljau -Wl,-rpath,'$ORIGIN' -o consumer
./consumer
"$jauc" ir2 "$root/tests/jir2_library.jau" --library -o library.jir2
"$jauas" library.jir2 --emit-cpp -o inspect.cpp
! grep -q 'case Op::\|JBC1\|class VM' inspect.cpp
sed 's/0 ld.const /0 drop /' main.jir2 >invalid.jir2
if "$jauas" invalid.jir2 --emit-cpp -o bad.cpp; then echo 'invalid stack accepted' >&2; exit 1; fi
"$jauc" native "$root/tools/jaupm.jau" --backend portable --aot-only -I "$root/stdlib" -O0 -o jaupm
test "$(./jaupm version)" = 'JauPM 0.7'
