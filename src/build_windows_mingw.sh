#!/bin/sh
# builds ../bin/fbx2mdl.exe for Windows from Linux (needs the mingw-w64 cross compiler: i686-w64-mingw32-gcc)
cd "$(dirname "$0")"
i686-w64-mingw32-gcc -O2 -std=c99 -Ithird_party/ufbx -Ithird_party/stb -static -o ../bin/fbx2mdl.exe fbx2mdl.c third_party/ufbx/ufbx.c -lm
