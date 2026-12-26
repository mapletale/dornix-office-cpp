cmake_minimum_required(VERSION 3.25)
project(dornix VERSION 0.4.0 LANGUAGES C CXX)

option(DNX_BUILD_TESTS "Build the tests" ON)
option(DNX_WERROR "Treat warnings as errors" OFF)
option(DNX_STANDALONE "Do not need the C++ library of the compiler where the program runs" OFF)
set(DNX_SANITIZE "" CACHE STRING "Sanitizers for GCC and Clang, for example address,undefined")
set(DNX_VERSION "${PROJECT_VERSION}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(Dependencies)

# Flags for our own code only
add_library(dnx_options INTERFACE)
if(MSVC)
  target_compile_options(dnx_options INTERFACE /W4 /utf-8 /permissive- /bigobj $<$<BOOL:${DNX_WERROR}>:/WX>)
  target_compile_definitions(dnx_options INTERFACE UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(dnx_options INTERFACE -Wall -Wextra -Wpedantic -Wnon-virtual-dtor
                                               -fstack-protector-strong $<$<BOOL:${DNX_WERROR}>:-Werror>
                                               $<$<CXX_COMPILER_ID:GNU>:-Wshadow=local>
                                               # GCC is mistaken about std::optional and std::variant
                                               $<$<CXX_COMPILER_ID:GNU>:-Wno-maybe-uninitialized>
                                               # and about containers of the standard library
                                               $<$<CXX_COMPILER_ID:GNU>:-Wno-free-nonheap-object>
                                               $<$<CXX_COMPILER_ID:GNU>:-Wno-array-bounds>
                                               $<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overflow>
                                               $<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overread>
                                               $<$<CXX_COMPILER_ID:GNU>:-Wno-restrict>)
endif()
if(DNX_SANITIZE)
  target_compile_options(dnx_options INTERFACE -fsanitize=${DNX_SANITIZE} -fno-omit-frame-pointer
                                               -fno-sanitize-recover=all)
  target_compile_definitions(dnx_options INTERFACE _GLIBCXX_ASSERTIONS)  # wrong indexes stop the program
  target_link_options(dnx_options INTERFACE -fsanitize=${DNX_SANITIZE})
elseif(NOT MSVC)
  target_compile_definitions(dnx_options INTERFACE $<$<NOT:$<CONFIG:Debug>>:_FORTIFY_SOURCE=2>)
endif()

# The dictionaries, the tables of code pages and the fonts for PDF are a part of the program.
file(GLOB dictionaries CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/dictionaries/*.gz"
                                     "${CMAKE_CURRENT_SOURCE_DIR}/data/*.gz"
                                     "${CMAKE_CURRENT_SOURCE_DIR}/fonts/*.gz")
list(JOIN dictionaries "," dictionary_list)
set(embedded "${CMAKE_CURRENT_BINARY_DIR}/embedded.cpp")
add_custom_command(
  OUTPUT "${embedded}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${embedded}" "-DFILES=${dictionary_list}" -P
          "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFiles.cmake"
  DEPENDS ${dictionaries} cmake/EmbedFiles.cmake
  VERBATIM)

# core: windows, menus, terminal, files, text. The programs of the office stand on it side by side:
# editor (DED), sheets, base, slides, planner (calendar and contacts). formats: files of other programs.
# pdf: writing PDF. office: the home screen and starting the programs.
file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*/*.cpp")
if(WIN32)
  list(FILTER sources EXCLUDE REGEX "_posix\\.cpp$")
else()
  list(FILTER sources EXCLUDE REGEX "_windows\\.cpp$")
endif()
list(FILTER sources EXCLUDE REGEX "office/main\\.cpp$")
add_library(dnx_core STATIC ${sources} "${embedded}")
target_include_directories(dnx_core PUBLIC src src/core src/editor src/office src/sheets src/formats src/base
                                           src/slides src/planner src/pdf)
target_compile_definitions(dnx_core PUBLIC DNX_VERSION="${DNX_VERSION}")
target_link_libraries(dnx_core PUBLIC dnx_options PRIVATE dnx::sodium dnx::utf8proc dnx::pcre2 dnx::hunspell
                                                          ZLIB::ZLIB Threads::Threads)
if(WIN32)
  target_link_libraries(dnx_core PRIVATE advapi32 user32)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/office/main.cpp")
  add_executable(dornix src/office/main.cpp)
  target_link_libraries(dornix PRIVATE dnx_core)
  if(WIN32)
    configure_file(src/office/dornix.rc.in dornix.rc @ONLY)
    target_sources(dornix PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/dornix.rc" src/office/dornix.manifest)
  endif()
  if(MSVC)  # long chains of formulas
    target_link_options(dornix PRIVATE /STACK:16777216)
  endif()
  if(DNX_STANDALONE AND NOT WIN32 AND NOT APPLE)
    target_link_options(dornix PRIVATE -static-libstdc++ -static-libgcc)
  endif()
  include(cmake/Package.cmake)
endif()

if(DNX_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
