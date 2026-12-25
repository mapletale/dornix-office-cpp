# The libraries come from vcpkg (vcpkg.json) or from the system (pkg-config).
find_package(Threads REQUIRED)

function(dnx_find target package imported module)
  find_package(${package} CONFIG QUIET)
  add_library(${target} INTERFACE IMPORTED GLOBAL)
  if(TARGET ${imported})
    target_link_libraries(${target} INTERFACE ${imported})
    message(STATUS "${module}: ${${package}_DIR}")
  else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(${module} REQUIRED IMPORTED_TARGET ${module})
    target_link_libraries(${target} INTERFACE PkgConfig::${module})
  endif()
endfunction()

dnx_find(dnx::sodium unofficial-sodium unofficial-sodium::sodium libsodium)
dnx_find(dnx::utf8proc utf8proc utf8proc::utf8proc libutf8proc)
dnx_find(dnx::pcre2 pcre2 PCRE2::32BIT libpcre2-32)

# Hunspell has no package for CMake, and pkg-config is rare on Windows.
find_package(ZLIB REQUIRED)
find_path(HUNSPELL_INCLUDE_DIR hunspell/hunspell.hxx REQUIRED)
find_library(HUNSPELL_LIBRARY NAMES hunspell-1.7 libhunspell-1.7 hunspell libhunspell REQUIRED)
add_library(dnx::hunspell INTERFACE IMPORTED GLOBAL)
target_include_directories(dnx::hunspell INTERFACE "${HUNSPELL_INCLUDE_DIR}")
target_link_libraries(dnx::hunspell INTERFACE "${HUNSPELL_LIBRARY}")
