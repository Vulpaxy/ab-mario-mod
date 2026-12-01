#!/bin/sh
# Build thirdparty/luac_ab.exe: Lua 5.1.5 luac matching Angry Birds PC bytecode
# (little endian, 4-byte int/size_t/Instruction, 4-byte float lua_Number).
set -e
cd "$(dirname "$0")/.."
# machine-specific paths (GAME, CC, CXX) can live in tools/local.env (not committed)
[ -f tools/local.env ] && . tools/local.env
SRC=thirdparty/src/lua-5.1.5/src
OUT=thirdparty/luac_build
CC="${CC:-i686-w64-mingw32-clang}"     # any 32-bit MinGW C compiler
rm -rf "$OUT" && mkdir -p "$OUT" && cp "$SRC"/*.c "$SRC"/*.h "$OUT"/
# float numbers instead of double
sed -i \
  -e 's/^#define LUA_NUMBER_DOUBLE$//' \
  -e 's/^#define LUA_NUMBER\tdouble$/#define LUA_NUMBER\tfloat/' \
  -e 's/^#define LUA_NUMBER_SCAN\t\t"%lf"$/#define LUA_NUMBER_SCAN\t\t"%f"/' \
  -e 's/^#define LUA_NUMBER_FMT\t\t"%.14g"$/#define LUA_NUMBER_FMT\t\t"%.7g"/' \
  "$OUT/luaconf.h"
grep -q '^#define LUA_NUMBER	float$' "$OUT/luaconf.h" || { echo "luaconf.h patch failed"; exit 1; }
rm "$OUT/lua.c"
"$CC" -O2 -static -o thirdparty/luac_ab.exe "$OUT"/*.c -lm
echo built thirdparty/luac_ab.exe
