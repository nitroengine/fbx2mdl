# fbx2mdl - build with Visual Studio or any C compiler:
#   cmake -S . -B build  &&  cmake --build build --config Release
cmake_minimum_required(VERSION 3.10)
project(fbx2mdl C)
add_executable(fbx2mdl fbx2mdl.c third_party/ufbx/ufbx.c)
target_include_directories(fbx2mdl PRIVATE third_party/ufbx third_party/stb)
if (MSVC)
  target_compile_definitions(fbx2mdl PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_property(TARGET fbx2mdl PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
else()
  target_link_libraries(fbx2mdl m)
endif()
