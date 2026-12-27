#!/usr/bin/env bash
set -euo pipefail
jauc="$(realpath "$1")"
jauas="$(realpath "$2")"
root="$(realpath "$3")"
ndk="$(realpath "$4")"
readelf="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
"$jauc" ir2 "$root/tests/jir2_dynamic.jau" -o app.jir2
"$jauc" ir2 "$root/tests/jir2_library.jau" --library -o library.jir2
for abi in armv7 arm64 x86 x86_64; do
  target="android-$abi"
  case "$abi" in
    armv7) machine='ARM$'; bits=32;;
    arm64) machine='AArch64'; bits=64;;
    x86) machine='Intel 80386'; bits=32;;
    x86_64) machine='Advanced Micro Devices X86-64'; bits=64;;
  esac
  args=(--target "$target" --ndk "$ndk" --api 21 -O1)
  "$jauas" app.jir2 --exe "${args[@]}" -o "$abi-app"
  "$jauas" library.jir2 --shared "${args[@]}" -o "$abi.so"
  "$jauas" library.jir2 --static "${args[@]}" -o "$abi.a"
  "$jauas" library.jir2 --object "${args[@]}" -o "$abi.o"
  for f in "$abi-app" "$abi.so" "$abi.o" "$abi.a"; do
    "$readelf" -h "$f" | grep -E "Machine:.*$machine"
    "$readelf" -h "$f" | grep -E "Class:.*ELF$bits"
  done
  "$readelf" --dyn-syms "$abi.so" | grep 'jau_fn_answer'
done
