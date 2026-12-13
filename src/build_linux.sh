#!/bin/sh
# builds ./fbx2mdl for Linux (needs gcc)
cd "$(dirname "$0")"
gcc -O2 -std=c99 -Ithird_party/ufbx -Ithird_party/stb -o fbx2mdl fbx2mdl.c third_party/ufbx/ufbx.c -lm
