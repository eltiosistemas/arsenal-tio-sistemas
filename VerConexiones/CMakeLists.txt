cmake_minimum_required(VERSION 3.15)
project(VerConexiones CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(VerConexiones WIN32 main.cpp app.rc)
target_compile_definitions(VerConexiones PRIVATE UNICODE _UNICODE)
target_link_libraries(VerConexiones PRIVATE iphlpapi ws2_32 comctl32 comdlg32 shell32 uxtheme gdi32 user32 advapi32)

if(MSVC)
  target_compile_options(VerConexiones PRIVATE /utf-8 /W3)
  target_link_options(VerConexiones PRIVATE /MANIFEST:NO)
  set_property(TARGET VerConexiones PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
else()
  target_link_options(VerConexiones PRIVATE -municode -static -s)
endif()
