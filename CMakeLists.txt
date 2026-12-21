cmake_minimum_required(VERSION 3.21)

# pdftk, the PDF Toolkit -- QPDF port (command-line only)
#
# Configure with the vcpkg toolchain so QPDF and its dependencies are found:
#   cmake --preset vs2026-x64
#   cmake --build --preset release

project(pdftk VERSION 2.10 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Link the C runtime statically so pdftk.exe is a single, self-contained file
# (matches the x64-windows-static vcpkg triplet).
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

find_package(qpdf CONFIG REQUIRED)

add_executable(pdftk
  src/pdftk.cc
  src/session.cc
  src/output.cc
  src/report.cc
  src/attachments.cc
  src/forms.cc
  src/util.cc
  src/pdftk.h
  src/report.h
  src/forms.h
  src/util.h
  src/help.inc
  src/pdftk.rc
)

target_compile_definitions(pdftk PRIVATE
  PDFTK_VER="${PROJECT_VERSION}"
  ASK_ABOUT_WARNINGS=false
  UNICODE _UNICODE
  _CRT_SECURE_NO_WARNINGS
  NOMINMAX
  WIN32_LEAN_AND_MEAN
)

if(MSVC)
  target_compile_options(pdftk PRIVATE /W4 /utf-8 /permissive- /EHsc)
  # wsetargv.obj expands wildcards (pdftk *.pdf cat output all.pdf),
  # as the original MinGW build of pdftk did.
  target_link_options(pdftk PRIVATE wsetargv.obj)
endif()

target_link_libraries(pdftk PRIVATE qpdf::libqpdf)

# qpdf's static package names its zlib/jpeg dependencies without a path
# (libzs, jpeg), so point the linker at vcpkg's library folder
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
  target_link_directories(pdftk PRIVATE
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}$<$<CONFIG:Debug>:/debug>/lib")
endif()

install(TARGETS pdftk RUNTIME DESTINATION bin)
