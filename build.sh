#!/bin/bash
# Builds site/noods.{js,wasm}. Needs the Emscripten SDK on PATH.
set -e
cd "$(dirname "$0")"
mkdir -p build
FLAGS="-Ofast -flto -std=c++17 -include cstdlib -include cmath -include algorithm -fwasm-exceptions -msimd128 -DLOG_LEVEL=0 -Wno-unused-value"
SRCS=$(ls core/src/core/*.cpp core/src/core/*/*.cpp core/src/ui/web/main.cpp)
printf '%s\n' $SRCS | xargs -P "$(nproc)" -I{} sh -c \
  'o=build/$(echo {} | tr / _).o; if [ ! -e $o ] || [ -n "$(find core/src -newer $o \( -name "*.h" -o -path {} \) -print -quit)" ]; then em++ '"$FLAGS"' -c {} -o $o || exit 255; fi'
em++ $FLAGS build/*.o -o site/noods.js \
  -sMODULARIZE -sEXPORT_NAME=NooDS -sENVIRONMENT=worker,node -sINITIAL_MEMORY=128MB -sALLOW_MEMORY_GROWTH \
  -sSTACK_SIZE=1MB -sFORCE_FILESYSTEM -lworkerfs.js -lnodefs.js \
  -sEXPORTED_RUNTIME_METHODS=FS,ccall,WORKERFS,NODEFS,HEAP16,HEAPU8,HEAPU32
ls -la site/noods.*
