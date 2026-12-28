#!/bin/bash
set -e
NM=/home/user/nmwork/NativeMetal
AIR=$NM/cpp/air-to-nir
MSRC=/home/user/nmwork/mesa-src
MBLD=/home/user/nmwork/mesa-build
OUT=/home/user/nmwork/a640_tri
CXX=${CXX:-g++}
FLAGS=(-std=c++20 -fpermissive -O2 -g -DNDEBUG
  -DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0
  -DHAVE_PTHREAD=1 -DHAVE_TIMESPEC_GET=1 -DHAVE_STRUCT_TIMESPEC=1
  -I "$AIR/include" -I "$AIR/src"
  -isystem "$MSRC/include" -isystem "$MSRC/src" -isystem "$MSRC/src/compiler"
  -isystem "$MSRC/src/compiler/nir" -isystem "$MSRC/src/freedreno"
  -isystem "$MSRC/src/freedreno/common" -isystem "$MSRC/src/freedreno/ir3"
  -isystem "$MBLD/src" -isystem "$MBLD/src/compiler" -isystem "$MBLD/src/compiler/nir"
  -isystem "$MBLD/src/freedreno/ir3" -isystem "$MBLD/src/freedreno/isa")
gcc -std=gnu11 -O2 -g -DNDEBUG \
  -DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0 -DHAVE_PTHREAD=1 -DHAVE_TIMESPEC_GET=1 -DHAVE_STRUCT_TIMESPEC=1 \
  -DHAVE_FUNC_ATTRIBUTE_PACKED -DHAVE_FUNC_ATTRIBUTE_PURE -DHAVE_FUNC_ATTRIBUTE_CONST \
  -isystem "$MSRC/include" -isystem "$MSRC/src" -isystem "$MSRC/src/compiler" \
  -isystem "$MSRC/src/compiler/nir" -isystem "$MSRC/src/freedreno" \
  -isystem "$MSRC/src/freedreno/common" -isystem "$MSRC/src/freedreno/ir3" \
  -isystem "$MBLD/src" -isystem "$MBLD/src/compiler" -isystem "$MBLD/src/compiler/nir" \
  -isystem "$MBLD/src/freedreno/common" -isystem "$MBLD/src/freedreno/ir3" -isystem "$MBLD/src/freedreno/isa" \
  -c "$OUT/gen_a640_tri.c" -o "$OUT/gen_a640_tri.o"
"$CXX" "$OUT/gen_a640_tri.o" \
  -Wl,--start-group \
  "$MBLD/src/freedreno/ir3/libfreedreno_ir3.a" \
  "$MBLD/src/freedreno/isa/libir3encode.a" \
  "$MBLD/src/freedreno/isa/libir3decode.a" \
  "$MBLD/src/freedreno/common/libfreedreno_common.a" \
  "$MBLD/src/compiler/nir/libnir.a" \
  "$MBLD/src/compiler/isaspec/libisaspec.a" \
  "$MBLD/src/compiler/libcompiler.a" \
  "$MBLD/src/util/libmesa_util.a" \
  "$MBLD/src/c11/impl/libmesa_util_c11.a" \
  "$MBLD/src/util/libmesa_util_simd.a" \
  "$MBLD/src/util/blake3/libblake3.a" \
  -Wl,--end-group -lpthread -lm -ldl -lz \
  -o "$OUT/gen_a640_tri"
echo built
