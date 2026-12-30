#!/bin/bash
set -e
NM=/home/user/nmwork/NativeMetal
AIR=$NM/cpp/air-to-nir
MSRC=/home/user/nmwork/mesa-src
MBLD=/home/user/nmwork/mesa-build
OUT=/home/user/nmwork/a640_probe/build
CXX=${CXX:-g++}
FLAGS=(-std=c++20 -O2 -g -DNM_AIR_HAS_MESA=1 -DNDEBUG
  -DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0
  -DHAVE_PTHREAD=1 -DHAVE_TIMESPEC_GET=1 -DHAVE_STRUCT_TIMESPEC=1
  -I "$AIR/include" -I "$AIR/src" -I "$AIR/tests"
  -isystem "$MSRC/include" -isystem "$MSRC/src" -isystem "$MSRC/src/compiler"
  -isystem "$MSRC/src/compiler/nir" -isystem "$MSRC/src/freedreno"
  -isystem "$MSRC/src/freedreno/common" -isystem "$MSRC/src/freedreno/ir3"
  -isystem "$MBLD/src" -isystem "$MBLD/src/compiler" -isystem "$MBLD/src/compiler/nir"
  -isystem "$MBLD/src/freedreno/ir3" -isystem "$MBLD/src/freedreno/isa")
"$CXX" "${FLAGS[@]}" -c /home/user/nmwork/a640_tri/nm_ib_e7a_gen.cpp -o /home/user/nmwork/a640_tri/nm_ib_e7a_gen.o
"$CXX" "$OUT/mtlb_parser.cpp.o" "$OUT/bitcode_reader.cpp.o" "$OUT/air_metadata.cpp.o" "$OUT/air_to_nir.cpp.o" "$OUT/ir3_pipeline.cpp.o" "$OUT/air_to_nir_cabi.cpp.o" "$OUT/air_cache.cpp.o" /home/user/nmwork/a640_tri/nm_ib_e7a_gen.o \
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
  -o /home/user/nmwork/a640_tri/nm_ib_e7a_gen
echo built
