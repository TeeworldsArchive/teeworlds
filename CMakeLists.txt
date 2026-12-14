cmake_minimum_required(VERSION 3.21)

file(STRINGS src/game/version.h VERSION_LINE
  LIMIT_COUNT 1
  REGEX GAME_RELEASE_VERSION
)

if(VERSION_LINE MATCHES "\"([0-9]+)\\.([0-9]+)\\.([0-9]+|[0-9]+\\.[0-9]+)\"")
  set(VERSION_MAJOR ${CMAKE_MATCH_1})
  set(VERSION_MINOR ${CMAKE_MATCH_2})
  set(VERSION_PATCH ${CMAKE_MATCH_3})
elseif(VERSION_LINE MATCHES "\"([0-9]+)\\.([0-9]+)\"")
  set(VERSION_MAJOR ${CMAKE_MATCH_1})
  set(VERSION_MINOR ${CMAKE_MATCH_2})
  set(VERSION_PATCH "0")
else()
  message(FATAL_ERROR "Couldn't parse version from src/game/version.h")
endif()

# Must be set before project() so CMake applies it to every compile and link.
if((CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" OR CMAKE_SYSTEM_NAME STREQUAL "Darwin") AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "26.0" CACHE STRING "Minimum macOS version")
endif()

project(teeworlds-archive LANGUAGES C CXX VERSION ${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_PATCH})

# CMake 4.5 diagnoses non-target directives (include_directories, add_link_options,
# ...) as author warnings. They are used deliberately here and in the GTest
# sources we embed, and the CI promotes author warnings to errors with
# -Werror=dev, so keep them from failing the configure step.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.5)
  cmake_diagnostic(SET CMD_NON_TARGET_DIRECTIVE IGNORE)
endif()

set(ORIGINAL_CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH})
set(ORIGINAL_CMAKE_REQUIRED_INCLUDES ${CMAKE_REQUIRED_INCLUDES})
set(ORIGINAL_CMAKE_REQUIRED_LIBRARIES ${CMAKE_REQUIRED_LIBRARIES})
set(OWN_CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${PROJECT_SOURCE_DIR}/cmake)
set(CMAKE_MODULE_PATH ${OWN_CMAKE_MODULE_PATH})

if(CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(TARGET_BITS "32")
else()
  set(TARGET_BITS "64")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(TARGET_OS "windows")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(TARGET_OS "linux")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(TARGET_OS "mac")
endif()

include(CheckCXXCompilerFlag)
include(CheckSymbolExists)

check_symbol_exists(__i386 "" TARGET_ARCH_X86_i386)
if(TARGET_ARCH_X86_i386)
  set(TARGET_ARCH x86)
else()
  set(TARGET_ARCH)
endif()

set(AUTO_DEPENDENCIES_DEFAULT OFF)
if(TARGET_OS STREQUAL "windows")
  set(AUTO_DEPENDENCIES_DEFAULT ON)
endif()

# The bundled third-party sources under src/engine/external are still plain C,
# so the C language stays enabled; the project's own code is C++17 only.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED TRUE)

option(CLIENT "Compile client" ON)
option(HEADLESS_CLIENT "Build the client without graphics" OFF)
option(DOWNLOAD_DEPENDENCIES "Download dependencies (only available on Windows)" ${AUTO_DEPENDENCIES_DEFAULT})
option(DOWNLOAD_GTEST "Download and compile GTest if not found" ${AUTO_DEPENDENCIES_DEFAULT})
option(PREFER_BUNDLED_LIBS "Prefer bundled libraries over system libraries" ${AUTO_DEPENDENCIES_DEFAULT})
option(DEV "Don't generate stuff necessary for packaging" OFF)
option(MACOS_DO_INSTALL "MacOS option" OFF)
option(BUNDLE_RUNTIME_DEPS "Copy the required runtime libraries into the package (recommended for Steam)" ON)
option(RUNTIME_DEPS_STRICT "Fail the install when a required runtime library cannot be resolved" OFF)
set(RUNTIME_DEPS_EXTRA_DIRS "" CACHE STRING
  "Extra directories searched when bundling runtime libraries (BUNDLE_RUNTIME_DEPS)")
option(STEAM "Enable Steam rich presence (requires -DSTEAM_SDK_PATH=<steamworks sdk>)" OFF)

set(OpenGL_GL_PREFERENCE GLVND)

# Make the installed package self-contained. The game is meant to run inside the
# Steam Linux Runtime, which does not necessarily provide (recent enough versions
# of) SDL3, libspng, zlib-ng, opus, ... . The install step copies those libraries
# into <prefix>/lib (see cmake/InstallRuntimeDeps.cmake.in); the executables look
# them up relative to themselves so the package stays relocatable.
if(TARGET_OS STREQUAL "linux")
  set(CMAKE_INSTALL_RPATH "$ORIGIN/lib")
  set(CMAKE_INSTALL_RPATH_USE_LINK_PATH FALSE)
  # Prefer the legacy DT_RPATH tag over DT_RUNPATH: DT_RPATH is inherited by the
  # whole dependency tree, so the bundled libraries can find each other inside
  # <executable dir>/lib.
  add_link_options(-Wl,--disable-new-dtags)
endif()

# Set the default build type to Release
if(NOT(CMAKE_BUILD_TYPE))
  if(NOT(DEV))
    set(CMAKE_FIND_PACKAGE_RESOLVE_SYMLINKS TRUE)
    set(CMAKE_BUILD_TYPE Release)
  else()
    set(CMAKE_FIND_PACKAGE_RESOLVE_SYMLINKS FALSE)
    set(CMAKE_BUILD_TYPE Debug)
  endif()
endif()

set(DBG $<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  src/game/version.h
)

set(SERVER_EXECUTABLE ArchiveServer CACHE STRING "Name of the built server executable")
set(CLIENT_EXECUTABLE ArchiveClient CACHE STRING "Name of the build client executable")

########################################################################
# Compiler flags
########################################################################

function(add_cxx_compiler_flag_if_supported VARIABLE FLAG)
  if(ARGC GREATER 2)
    set(CHECKED_FLAG "${ARGV2}")
  else()
    set(CHECKED_FLAG "${FLAG}")
  endif()
  string(REGEX REPLACE "[^A-Za-z0-9]" "_" CONFIG_VARIABLE "FLAG_SUPPORTED${CHECKED_FLAG}")
  check_cxx_compiler_flag("${CHECKED_FLAG}" ${CONFIG_VARIABLE})
  if(${CONFIG_VARIABLE})
    if(${VARIABLE})
      set("${VARIABLE}" "${${VARIABLE}};${FLAG}" PARENT_SCOPE)
    else()
      set("${VARIABLE}" "${FLAG}" PARENT_SCOPE)
    endif()
  endif()
endfunction()

if(NOT MSVC)
  # Protect the stack pointer.
  add_cxx_compiler_flag_if_supported(OUR_FLAGS -fstack-protector-all)

  # Control-flow protection. Should protect against ROP.
  add_cxx_compiler_flag_if_supported(OUR_FLAGS -fcf-protection)

  # Inaccurate floating point numbers cause problems on mingw-w64-gcc when
  # compiling for x86, might cause problems elsewhere. So don't store floats
  # in registers but keep them at higher accuracy.
  if(TARGET_ARCH STREQUAL "x86")
    add_cxx_compiler_flag_if_supported(OUR_FLAGS -ffloat-store)
  endif()

  # gcc < 4.10 chokes on _mm_pause on x86 without SSE support.
  if(TARGET_ARCH STREQUAL "x86")
    check_cxx_source_compiles("#include <immintrin.h>\nint main() { _mm_pause(); return 0; }" MM_PAUSE_WORKS_WITHOUT_MSSE2)
    if(NOT MM_PAUSE_WORKS_WITHOUT_MSSE2)
      add_cxx_compiler_flag_if_supported(OUR_FLAGS -msse2)
    endif()
  endif()

  if(TARGET_OS STREQUAL "mac")
    # C++-only: passing it to the C compiler is an unused-argument error under -Werror.
    add_cxx_compiler_flag_if_supported(OUR_FLAGS_CXX -stdlib=libc++)
  endif()

  add_cxx_compiler_flag_if_supported(OUR_FLAGS_OWN -Wall)
  add_cxx_compiler_flag_if_supported(OUR_FLAGS_OWN -Wextra)
  add_cxx_compiler_flag_if_supported(OUR_FLAGS_OWN -Wformat=2) # Warn about format strings.
  add_cxx_compiler_flag_if_supported(OUR_FLAGS_OWN -fno-exceptions)
endif()

if(NOT MSVC)
  check_cxx_compiler_flag("-O2;-Wp,-Werror;-D_FORTIFY_SOURCE=2" DEFINE_FORTIFY_SOURCE) # Some distributions define _FORTIFY_SOURCE by themselves.
endif()

########################################################################
# COMMON FUNCTIONS
########################################################################

function(set_glob VAR GLOBBING EXTS DIRECTORY) # ...
  set(GLOBS)
  foreach(ext ${EXTS})
    list(APPEND GLOBS "${DIRECTORY}/*.${ext}")
  endforeach()
  file(${GLOBBING} GLOB_RESULT ${GLOBS})
  list(SORT GLOB_RESULT)
  set(FILES)
  foreach(file ${ARGN})
    list(APPEND FILES "${PROJECT_SOURCE_DIR}/${DIRECTORY}/${file}")
  endforeach()

  if(NOT FILES STREQUAL GLOB_RESULT)
    message(AUTHOR_WARNING "${VAR} does not contain every file from directory ${DIRECTORY}")
    set(LIST_BUT_NOT_GLOB)
    if(POLICY CMP0057)
      cmake_policy(SET CMP0057 NEW)
      foreach(file ${FILES})
        if(NOT file IN_LIST GLOB_RESULT)
          list(APPEND LIST_BUT_NOT_GLOB ${file})
        endif()
      endforeach()
      if(LIST_BUT_NOT_GLOB)
        message(AUTHOR_WARNING "Entries only present in ${VAR}: ${LIST_BUT_NOT_GLOB}")
      endif()
      set(GLOB_BUT_NOT_LIST)
      foreach(file ${GLOB_RESULT})
        if(NOT file IN_LIST FILES)
          list(APPEND GLOB_BUT_NOT_LIST ${file})
        endif()
      endforeach()
      if(GLOB_BUT_NOT_LIST)
        message(AUTHOR_WARNING "Entries only present in ${DIRECTORY}: ${GLOB_BUT_NOT_LIST}")
      endif()
      if(NOT LIST_BUT_NOT_GLOB AND NOT GLOB_BUT_NOT_LIST)
        message(AUTHOR_WARNING "${VAR} is not alphabetically sorted")
      endif()
    endif()
  endif()

  set(${VAR} ${FILES} PARENT_SCOPE)
endfunction()

function(set_src VAR GLOBBING DIRECTORY) # ...
  set_glob(${VAR} ${GLOBBING} "c;cpp;h" ${DIRECTORY} ${ARGN})
  set(${VAR} ${${VAR}} PARENT_SCOPE)
endfunction()

########################################################################
# INITIALIZE TARGET LISTS
########################################################################

set(TARGETS_OWN)
set(TARGETS_DEP)

set(TARGETS_LINK) # Targets with a linking stage.

########################################################################
# DEPENDENCIES
########################################################################

if(CMAKE_CROSSCOMPILING)
  set(CROSSCOMPILING_NO_CMAKE_SYSTEM_PATH NO_CMAKE_SYSTEM_PATH)
else()
  set(CROSSCOMPILING_NO_CMAKE_SYSTEM_PATH)
endif()

find_package(Python3)

if(NOT CMAKE_CROSSCOMPILING)
  # Check for PkgConfig once so all the other `find_package` calls can do it
  # quietly.
  find_package(PkgConfig)
endif()
find_package(zlib-ng)

find_package(OpenSSL)
find_package(CURL)
find_package(Freetype)
# HarfBuzz (text shaping): prefer the CMake package, fall back to pkg-config.
find_package(harfbuzz QUIET)
if(harfbuzz_FOUND)
  set(HARFBUZZ_TARGET harfbuzz::harfbuzz)
else()
  if(NOT PkgConfig_FOUND)
    find_package(PkgConfig QUIET)
  endif()
  if(PkgConfig_FOUND)
    pkg_check_modules(HARFBUZZ QUIET IMPORTED_TARGET harfbuzz)
  endif()
  if(HARFBUZZ_FOUND)
    set(HARFBUZZ_TARGET PkgConfig::HARFBUZZ)
  endif()
endif()
find_package(GIF)
find_package(Git)
find_package(GTest)
find_package(SPNG)
find_package(SDL3)
find_package(Threads)
find_package(Opus)
find_package(Opusfile)

# Required: the packet compression that is negotiated during the connection
# handshake uses zstd with an embedded dictionary.
find_package(zstd)

# The Steamworks SDK cannot be redistributed with the source tree, so the path
# has to be passed in explicitly. Only the client uses it (rich presence).
if(STEAM)
  set(STEAM_SDK_PATH "" CACHE PATH "Root of the Steamworks SDK (contains public/ and redistributable_bin/)")
  if(NOT STEAM_SDK_PATH)
    message(FATAL_ERROR "STEAM=ON requires -DSTEAM_SDK_PATH=<path to the Steamworks SDK>")
  endif()
  if(NOT EXISTS "${STEAM_SDK_PATH}/public/steam/steam_api.h")
    message(FATAL_ERROR "'${STEAM_SDK_PATH}' does not look like a Steamworks SDK: public/steam/steam_api.h is missing")
  endif()

  set(STEAM_INCLUDE_DIR "${STEAM_SDK_PATH}/public")

  if(TARGET_OS STREQUAL "windows")
    if(TARGET_BITS STREQUAL "64")
      set(STEAM_RUNTIME_DIR "${STEAM_SDK_PATH}/redistributable_bin/win64")
      set(STEAM_IMPORT_LIBRARY "${STEAM_RUNTIME_DIR}/steam_api64.lib")
    else()
      set(STEAM_RUNTIME_DIR "${STEAM_SDK_PATH}/redistributable_bin")
      set(STEAM_IMPORT_LIBRARY "${STEAM_RUNTIME_DIR}/steam_api.lib")
    endif()
    # MinGW cannot always consume the MSVC import library. When one was
    # generated next to it (gendef + dlltool) it is preferred.
    if(MINGW AND EXISTS "${STEAM_RUNTIME_DIR}/libsteam_api.a")
      set(STEAM_LIBRARY "${STEAM_RUNTIME_DIR}/libsteam_api.a")
    else()
      set(STEAM_LIBRARY "${STEAM_IMPORT_LIBRARY}")
    endif()
    if(NOT EXISTS "${STEAM_LIBRARY}" AND EXISTS "${STEAM_RUNTIME_DIR}/libsteam_api.a")
      set(STEAM_LIBRARY "${STEAM_RUNTIME_DIR}/libsteam_api.a")
    endif()
  elseif(TARGET_OS STREQUAL "mac")
    set(STEAM_RUNTIME_DIR "${STEAM_SDK_PATH}/redistributable_bin/osx")
    set(STEAM_LIBRARY "${STEAM_RUNTIME_DIR}/libsteam_api.dylib")
  else()
    if(TARGET_BITS STREQUAL "64")
      set(STEAM_RUNTIME_DIR "${STEAM_SDK_PATH}/redistributable_bin/linux64")
    else()
      set(STEAM_RUNTIME_DIR "${STEAM_SDK_PATH}/redistributable_bin/linux32")
    endif()
    set(STEAM_LIBRARY "${STEAM_RUNTIME_DIR}/libsteam_api.so")
  endif()

  if(NOT EXISTS "${STEAM_LIBRARY}")
    message(FATAL_ERROR "Steamworks library not found at '${STEAM_LIBRARY}', is STEAM_SDK_PATH complete?")
  endif()

  message(STATUS "Steamworks SDK: ${STEAM_SDK_PATH}")
  message(STATUS "Steamworks library: ${STEAM_LIBRARY}")
endif()


if(TARGET_OS AND TARGET_OS STREQUAL "mac")
  find_program(CMAKE_OTOOL otool)
  find_program(DMG dmg)
  find_program(HFSPLUS hfsplus)
  find_program(NEWFS_HFS newfs_hfs)
  if(DMG AND HFSPLUS AND NEWFS_HFS)
    set(DMGTOOLS_FOUND ON)
  else()
    set(DMGTOOLS_FOUND OFF)
  endif()

  find_program(HDIUTIL hdiutil)
  if(HDIUTIL)
    set(HDIUTIL_FOUND ON)
  else()
    set(HDIUTIL_FOUND OFF)
  endif()
endif()

message(STATUS "******** Teeworlds ********")
message(STATUS "Target OS: ${TARGET_OS} ${TARGET_BITS}bit")
message(STATUS "Compiler: ${CMAKE_CXX_COMPILER}")
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")

message(STATUS "Dependencies:")
function(show_dependency_status OUTPUT_NAME NAME)
  if(${NAME}_FOUND)
    if(${NAME}_BUNDLED)
      message(STATUS " * ${OUTPUT_NAME} not found (using bundled version)")
    else()
      message(STATUS " * ${OUTPUT_NAME} found")
    endif()
  else()
    message(STATUS " * ${OUTPUT_NAME} not found")
  endif()
endfunction()

if(TARGET_OS AND TARGET_OS STREQUAL "mac")
  show_dependency_status("Dmg tools" DMGTOOLS)
endif()
show_dependency_status("Freetype" FREETYPE)
if(HARFBUZZ_TARGET)
  message(STATUS " * HarfBuzz found")
else()
  message(STATUS " * HarfBuzz not found")
endif()
if(TARGET_OS AND TARGET_OS STREQUAL "mac")
  show_dependency_status("Hdiutil" HDIUTIL)
endif()
show_dependency_status("OpenSSL Crypto" OPENSSL)
show_dependency_status("Curl" CURL)
show_dependency_status("GIF" GIF)
show_dependency_status("spng" spng)
show_dependency_status("Python3" Python3)
show_dependency_status("SDL3" SDL3)
show_dependency_status("Opus" OPUS)
show_dependency_status("Opusfile" OPUSFILE)
show_dependency_status("zlib-ng" zlib-ng)
show_dependency_status("zstd" zstd)

if(NOT(zlib-ng_FOUND))
  message(SEND_ERROR "You must install zlib-ng to compile Teeworlds")
endif()

if(NOT(zstd_FOUND))
  message(SEND_ERROR "You must install libzstd to compile Teeworlds")
endif()

if(NOT(Python3_FOUND))
  message(SEND_ERROR "You must install Python to compile Teeworlds")
endif()

if(NOT(CURL_FOUND))
  message(SEND_ERROR "You must install libcurl to compile Teeworlds")
endif()

if(CLIENT AND NOT(spng_FOUND))
  message(SEND_ERROR "You must install libspng to compile Teeworlds client")
endif()

if(CLIENT AND NOT(FREETYPE_FOUND))
  message(SEND_ERROR "You must install Freetype to compile the Teeworlds client")
endif()
if(CLIENT AND NOT(HARFBUZZ_TARGET))
  message(SEND_ERROR "You must install HarfBuzz to compile the Teeworlds client")
endif()
if(CLIENT AND NOT(SDL3_FOUND))
  message(SEND_ERROR "You must install SDL3 to compile the Teeworlds client")
endif()
if(NOT(GTEST_FOUND))
  if(DOWNLOAD_GTEST)
    if(GIT_FOUND)
      message(STATUS "Automatically downloading GTest to be able to run tests")
    else()
      set(DOWNLOAD_GTEST OFF)
      message(WARNING "To automatically download GTest, you have to install Git")
    endif()
  else()
    message(STATUS "To run the tests, you have to install GTest")
  endif()
endif()

if(TARGET_OS STREQUAL "windows")
  set(PLATFORM_CLIENT)
  set(PLATFORM_CLIENT_LIBS opengl32 winmm imm32)
  set(PLATFORM_LIBS ws2_32) # Windows sockets
elseif(TARGET_OS STREQUAL "mac")
  find_library(CARBON Carbon)
  find_library(COCOA Cocoa)
  find_library(OPENGL OpenGL)
  set(PLATFORM_CLIENT
    src/macoslaunch/client.mm
  )
  set(PLATFORM_CLIENT_LIBS ${COCOA} ${OPENGL})
  set(PLATFORM_LIBS ${CARBON})
else()
  set(PLATFORM_CLIENT)
  find_package(OpenGL)
  if(CMAKE_VERSION VERSION_LESS 3.10)
    set(PLATFORM_CLIENT_LIBS ${OPENGL_gl_LIBRARY})
  else()
    set(PLATFORM_CLIENT_LIBS ${OPENGL_opengl_LIBRARY})
  endif()
  set(PLATFORM_CLIENT_INCLUDE_DIRS ${OPENGL_INCLUDE_DIR})
  if(TARGET_OS STREQUAL "linux")
    set(PLATFORM_LIBS rt) # clock_gettime for glibc < 2.17
  else()
    set(PLATFORM_LIBS)
  endif()
endif()

########################################################################
# DOWNLOAD GTEST
########################################################################

if(NOT(GTEST_FOUND) AND DOWNLOAD_GTEST)
  set(TEEWORLDS_GTEST_VERSION v1.17.0)
  configure_file(cmake/Download_GTest_CMakeLists.txt.in googletest-download/CMakeLists.txt)
  execute_process(COMMAND ${CMAKE_COMMAND} -G "${CMAKE_GENERATOR}" .
    RESULT_VARIABLE result
    WORKING_DIRECTORY ${PROJECT_BINARY_DIR}/googletest-download
  )
  if(result)
    message(WARNING "CMake step for googletest failed: ${result}")
    set(DOWNLOAD_GTEST OFF)
  else()
    execute_process(COMMAND ${CMAKE_COMMAND} --build .
      RESULT_VARIABLE result
      WORKING_DIRECTORY ${PROJECT_BINARY_DIR}/googletest-download
    )
    if(result)
      message(WARNING "Build step for googletest failed: ${result}")
      set(DOWNLOAD_GTEST OFF)
    else()
      # Prevent overriding the parent project's compiler/linker settings on Windows
      set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

      # Add googletest directly to our build. This defines the gtest target.
      add_subdirectory(
        ${PROJECT_BINARY_DIR}/googletest-src
        ${PROJECT_BINARY_DIR}/googletest-build
        EXCLUDE_FROM_ALL
      )

      if(MSVC)
        foreach(target gtest)
          # `/w` disables all warnings. This is needed because `gtest` enables
          # `/WX` (equivalent of `-Werror`) for some reason, breaking builds
          # when MSVS adds new warnings.
          target_compile_options(${target} PRIVATE /w)
          if(POLICY CMP0091)
            set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded$<${DBG}:Debug>)
          else()
            target_compile_options(${target} PRIVATE $<$<NOT:${DBG}>:/MT> $<${DBG}:/MTd>)
          endif()
        endforeach()
      endif()

      set(GTEST_LIBRARIES gtest)
      set(GTEST_INCLUDE_DIRS)
      if(CMAKE_VERSION VERSION_LESS 2.8.11)
        set(GTEST_INCLUDE_DIRS "${gtest_SOURCE_DIR}/include")
      endif()
    endif()
  endif()
endif()

########################################################################
# DEPENDENCY COMPILATION
########################################################################

set_src(DEP_JSON_SRC GLOB src/engine/external/json-parser json.c json.h)
add_library(json EXCLUDE_FROM_ALL OBJECT ${DEP_JSON_SRC})

set_src(DEP_MD5_SRC GLOB src/engine/external/md5 md5.c md5.h)
add_library(md5 EXCLUDE_FROM_ALL OBJECT ${DEP_MD5_SRC})

set_src(DEP_GLAD_SRC GLOB src/engine/external/glad/ gl.c gl.h khrplatform.h)
add_library(glad EXCLUDE_FROM_ALL OBJECT ${DEP_GLAD_SRC})

list(APPEND TARGETS_DEP json md5 glad)
set(DEP_JSON $<TARGET_OBJECTS:json>)
set(DEP_MD5)
set(DEP_GLAD)
if(NOT OPENSSL_FOUND)
  set(DEP_MD5 $<TARGET_OBJECTS:md5>)
endif()
if(CLIENT)
  set(DEP_GLAD $<TARGET_OBJECTS:glad>)
endif()

########################################################################
# DATA
########################################################################

set(EXPECTED_DATA
  audio/foley_body_impact-01.opus
  audio/foley_body_impact-02.opus
  audio/foley_body_impact-03.opus
  audio/foley_body_splat-01.opus
  audio/foley_body_splat-02.opus
  audio/foley_body_splat-03.opus
  audio/foley_body_splat-04.opus
  audio/foley_dbljump-01.opus
  audio/foley_dbljump-02.opus
  audio/foley_dbljump-03.opus
  audio/foley_foot_left-01.opus
  audio/foley_foot_left-02.opus
  audio/foley_foot_left-03.opus
  audio/foley_foot_left-04.opus
  audio/foley_foot_right-01.opus
  audio/foley_foot_right-02.opus
  audio/foley_foot_right-03.opus
  audio/foley_foot_right-04.opus
  audio/foley_land-01.opus
  audio/foley_land-02.opus
  audio/foley_land-03.opus
  audio/foley_land-04.opus
  audio/hook_attach-01.opus
  audio/hook_attach-02.opus
  audio/hook_attach-03.opus
  audio/hook_loop-01.opus
  audio/hook_loop-02.opus
  audio/hook_noattach-01.opus
  audio/hook_noattach-02.opus
  audio/hook_noattach-03.opus
  audio/music_menu.opus
  audio/sfx_ctf_cap_pl.opus
  audio/sfx_ctf_drop.opus
  audio/sfx_ctf_grab_en.opus
  audio/sfx_ctf_grab_pl.opus
  audio/sfx_ctf_rtn.opus
  audio/sfx_hit_strong-01.opus
  audio/sfx_hit_strong-02.opus
  audio/sfx_hit_weak-01.opus
  audio/sfx_hit_weak-02.opus
  audio/sfx_hit_weak-03.opus
  audio/sfx_msg-client.opus
  audio/sfx_msg-highlight.opus
  audio/sfx_msg-server.opus
  audio/sfx_pickup_arm-01.opus
  audio/sfx_pickup_arm-02.opus
  audio/sfx_pickup_arm-03.opus
  audio/sfx_pickup_arm-04.opus
  audio/sfx_pickup_gun.opus
  audio/sfx_pickup_hrt-01.opus
  audio/sfx_pickup_hrt-02.opus
  audio/sfx_pickup_launcher.opus
  audio/sfx_pickup_ninja.opus
  audio/sfx_pickup_sg.opus
  audio/sfx_skid-01.opus
  audio/sfx_skid-02.opus
  audio/sfx_skid-03.opus
  audio/sfx_skid-04.opus
  audio/sfx_spawn_wpn-01.opus
  audio/sfx_spawn_wpn-02.opus
  audio/sfx_spawn_wpn-03.opus
  audio/vo_teefault_cry-01.opus
  audio/vo_teefault_cry-02.opus
  audio/vo_teefault_ninja-01.opus
  audio/vo_teefault_ninja-02.opus
  audio/vo_teefault_ninja-03.opus
  audio/vo_teefault_ninja-04.opus
  audio/vo_teefault_pain_long-01.opus
  audio/vo_teefault_pain_long-02.opus
  audio/vo_teefault_pain_short-01.opus
  audio/vo_teefault_pain_short-02.opus
  audio/vo_teefault_pain_short-03.opus
  audio/vo_teefault_pain_short-04.opus
  audio/vo_teefault_pain_short-05.opus
  audio/vo_teefault_pain_short-06.opus
  audio/vo_teefault_pain_short-07.opus
  audio/vo_teefault_pain_short-08.opus
  audio/vo_teefault_pain_short-09.opus
  audio/vo_teefault_pain_short-10.opus
  audio/vo_teefault_pain_short-11.opus
  audio/vo_teefault_pain_short-12.opus
  audio/vo_teefault_sledge-01.opus
  audio/vo_teefault_sledge-02.opus
  audio/vo_teefault_sledge-03.opus
  audio/vo_teefault_spawn-01.opus
  audio/vo_teefault_spawn-02.opus
  audio/vo_teefault_spawn-03.opus
  audio/vo_teefault_spawn-04.opus
  audio/vo_teefault_spawn-05.opus
  audio/vo_teefault_spawn-06.opus
  audio/vo_teefault_spawn-07.opus
  audio/wp_flump_explo-01.opus
  audio/wp_flump_explo-02.opus
  audio/wp_flump_explo-03.opus
  audio/wp_flump_launch-01.opus
  audio/wp_flump_launch-02.opus
  audio/wp_flump_launch-03.opus
  audio/wp_gun_fire-01.opus
  audio/wp_gun_fire-02.opus
  audio/wp_gun_fire-03.opus
  audio/wp_hammer_hit-01.opus
  audio/wp_hammer_hit-02.opus
  audio/wp_hammer_hit-03.opus
  audio/wp_hammer_swing-01.opus
  audio/wp_hammer_swing-02.opus
  audio/wp_hammer_swing-03.opus
  audio/wp_laser_bnce-01.opus
  audio/wp_laser_bnce-02.opus
  audio/wp_laser_bnce-03.opus
  audio/wp_laser_fire-01.opus
  audio/wp_laser_fire-02.opus
  audio/wp_laser_fire-03.opus
  audio/wp_ninja_attack-01.opus
  audio/wp_ninja_attack-02.opus
  audio/wp_ninja_attack-03.opus
  audio/wp_ninja_attack-04.opus
  audio/wp_ninja_hit-01.opus
  audio/wp_ninja_hit-02.opus
  audio/wp_ninja_hit-03.opus
  audio/wp_ninja_hit-04.opus
  audio/wp_noammo-01.opus
  audio/wp_noammo-02.opus
  audio/wp_noammo-03.opus
  audio/wp_noammo-04.opus
  audio/wp_noammo-05.opus
  audio/wp_shotty_fire-01.opus
  audio/wp_shotty_fire-02.opus
  audio/wp_shotty_fire-03.opus
  audio/wp_switch-01.opus
  audio/wp_switch-02.opus
  audio/wp_switch-03.opus
  countryflags/AD.png
  countryflags/AE.png
  countryflags/AF.png
  countryflags/AG.png
  countryflags/AI.png
  countryflags/AL.png
  countryflags/AM.png
  countryflags/AO.png
  countryflags/AR.png
  countryflags/AS.png
  countryflags/AT.png
  countryflags/AU.png
  countryflags/AW.png
  countryflags/AX.png
  countryflags/AZ.png
  countryflags/BA.png
  countryflags/BB.png
  countryflags/BD.png
  countryflags/BE.png
  countryflags/BF.png
  countryflags/BG.png
  countryflags/BH.png
  countryflags/BI.png
  countryflags/BJ.png
  countryflags/BL.png
  countryflags/BM.png
  countryflags/BN.png
  countryflags/BO.png
  countryflags/BR.png
  countryflags/BS.png
  countryflags/BT.png
  countryflags/BW.png
  countryflags/BY.png
  countryflags/BZ.png
  countryflags/CA.png
  countryflags/CC.png
  countryflags/CD.png
  countryflags/CF.png
  countryflags/CG.png
  countryflags/CH.png
  countryflags/CI.png
  countryflags/CK.png
  countryflags/CL.png
  countryflags/CM.png
  countryflags/CN.png
  countryflags/CO.png
  countryflags/CR.png
  countryflags/CU.png
  countryflags/CV.png
  countryflags/CW.png
  countryflags/CX.png
  countryflags/CY.png
  countryflags/CZ.png
  countryflags/DE.png
  countryflags/DJ.png
  countryflags/DK.png
  countryflags/DM.png
  countryflags/DO.png
  countryflags/DZ.png
  countryflags/EC.png
  countryflags/EE.png
  countryflags/EG.png
  countryflags/EH.png
  countryflags/ER.png
  countryflags/ES.png
  countryflags/ET.png
  countryflags/FI.png
  countryflags/FJ.png
  countryflags/FK.png
  countryflags/FM.png
  countryflags/FO.png
  countryflags/FR.png
  countryflags/GA.png
  countryflags/GB.png
  countryflags/GD.png
  countryflags/GE.png
  countryflags/GF.png
  countryflags/GG.png
  countryflags/GH.png
  countryflags/GI.png
  countryflags/GL.png
  countryflags/GM.png
  countryflags/GN.png
  countryflags/GP.png
  countryflags/GQ.png
  countryflags/GR.png
  countryflags/GS.png
  countryflags/GT.png
  countryflags/GU.png
  countryflags/GW.png
  countryflags/GY.png
  countryflags/HK.png
  countryflags/HN.png
  countryflags/HR.png
  countryflags/HT.png
  countryflags/HU.png
  countryflags/ID.png
  countryflags/IE.png
  countryflags/IL.png
  countryflags/IM.png
  countryflags/IN.png
  countryflags/IO.png
  countryflags/IQ.png
  countryflags/IR.png
  countryflags/IS.png
  countryflags/IT.png
  countryflags/JE.png
  countryflags/JM.png
  countryflags/JO.png
  countryflags/JP.png
  countryflags/KE.png
  countryflags/KG.png
  countryflags/KH.png
  countryflags/KI.png
  countryflags/KM.png
  countryflags/KN.png
  countryflags/KP.png
  countryflags/KR.png
  countryflags/KW.png
  countryflags/KY.png
  countryflags/KZ.png
  countryflags/LA.png
  countryflags/LB.png
  countryflags/LC.png
  countryflags/LI.png
  countryflags/LK.png
  countryflags/LR.png
  countryflags/LS.png
  countryflags/LT.png
  countryflags/LU.png
  countryflags/LV.png
  countryflags/LY.png
  countryflags/MA.png
  countryflags/MC.png
  countryflags/MD.png
  countryflags/ME.png
  countryflags/MF.png
  countryflags/MG.png
  countryflags/MH.png
  countryflags/MK.png
  countryflags/ML.png
  countryflags/MM.png
  countryflags/MN.png
  countryflags/MO.png
  countryflags/MP.png
  countryflags/MQ.png
  countryflags/MR.png
  countryflags/MS.png
  countryflags/MT.png
  countryflags/MU.png
  countryflags/MV.png
  countryflags/MW.png
  countryflags/MX.png
  countryflags/MY.png
  countryflags/MZ.png
  countryflags/NA.png
  countryflags/NC.png
  countryflags/NE.png
  countryflags/NF.png
  countryflags/NG.png
  countryflags/NI.png
  countryflags/NL.png
  countryflags/NO.png
  countryflags/NP.png
  countryflags/NR.png
  countryflags/NU.png
  countryflags/NZ.png
  countryflags/OM.png
  countryflags/PA.png
  countryflags/PE.png
  countryflags/PF.png
  countryflags/PG.png
  countryflags/PH.png
  countryflags/PK.png
  countryflags/PL.png
  countryflags/PM.png
  countryflags/PN.png
  countryflags/PR.png
  countryflags/PS.png
  countryflags/PT.png
  countryflags/PW.png
  countryflags/PY.png
  countryflags/QA.png
  countryflags/RE.png
  countryflags/RO.png
  countryflags/RS.png
  countryflags/RU.png
  countryflags/RW.png
  countryflags/SA.png
  countryflags/SB.png
  countryflags/SC.png
  countryflags/SD.png
  countryflags/SE.png
  countryflags/SG.png
  countryflags/SH.png
  countryflags/SI.png
  countryflags/SK.png
  countryflags/SL.png
  countryflags/SM.png
  countryflags/SN.png
  countryflags/SO.png
  countryflags/SR.png
  countryflags/SS.png
  countryflags/ST.png
  countryflags/SU.png
  countryflags/SV.png
  countryflags/SX.png
  countryflags/SY.png
  countryflags/SZ.png
  countryflags/TC.png
  countryflags/TD.png
  countryflags/TF.png
  countryflags/TG.png
  countryflags/TH.png
  countryflags/TJ.png
  countryflags/TK.png
  countryflags/TL.png
  countryflags/TM.png
  countryflags/TN.png
  countryflags/TO.png
  countryflags/TR.png
  countryflags/TT.png
  countryflags/TV.png
  countryflags/TZ.png
  countryflags/UA.png
  countryflags/UG.png
  countryflags/US.png
  countryflags/UY.png
  countryflags/UZ.png
  countryflags/VA.png
  countryflags/VC.png
  countryflags/VE.png
  countryflags/VG.png
  countryflags/VI.png
  countryflags/VN.png
  countryflags/VU.png
  countryflags/WF.png
  countryflags/WS.png
  countryflags/XBZ.png
  countryflags/XCA.png
  countryflags/XEN.png
  countryflags/XES.png
  countryflags/XGA.png
  countryflags/XNI.png
  countryflags/XSC.png
  countryflags/XWA.png
  countryflags/YE.png
  countryflags/ZA.png
  countryflags/ZM.png
  countryflags/ZW.png
  countryflags/default.png
  countryflags/index.json
  deadtee.png
  emoticons.png
  fonts/DejaVuSans.ttf
  fonts/NotoEmoji-Bold.ttf
  fonts/index.json
  fonts/license.txt
  fonts/remixicon.ttf
  game.png
  languages/belarusian.json
  languages/bosnian.json
  languages/brazilian_portuguese.json
  languages/breton.json
  languages/bulgarian.json
  languages/catalan.json
  languages/chuvash.json
  languages/czech.json
  languages/danish.json
  languages/dutch.json
  languages/esperanto.json
  languages/estonian.json
  languages/finnish.json
  languages/french.json
  languages/gaelic_scottish.json
  languages/galician.json
  languages/german.json
  languages/greek.json
  languages/hungarian.json
  languages/index.json
  languages/irish.json
  languages/italian.json
  languages/japanese.json
  languages/korean.json
  languages/kyrgyz.json
  languages/license.txt
  languages/lithuanian.json
  languages/norwegian.json
  languages/polish.json
  languages/portuguese.json
  languages/readme.txt
  languages/romanian.json
  languages/russian.json
  languages/serbian.json
  languages/simplified_chinese.json
  languages/slovak.json
  languages/slovenian.json
  languages/spanish.json
  languages/swedish.json
  languages/traditional_chinese.json
  languages/turkish.json
  languages/ukrainian.json
  mapres/bg_cloud1.png
  mapres/bg_cloud2.png
  mapres/bg_cloud3.png
  mapres/desert_doodads.png
  mapres/desert_main.png
  mapres/desert_mountains.png
  mapres/desert_mountains2.png
  mapres/desert_sun.png
  mapres/easter.png
  mapres/generic_deathtiles.png
  mapres/generic_lamps.png
  mapres/generic_shadows.png
  mapres/generic_unhookable.png
  mapres/grass_doodads.png
  mapres/grass_main.png
  mapres/jungle_background.png
  mapres/jungle_deathtiles.png
  mapres/jungle_doodads.png
  mapres/jungle_main.png
  mapres/jungle_midground.png
  mapres/jungle_unhookables.png
  mapres/light.png
  mapres/moon.png
  mapres/mountains.png
  mapres/snow.png
  mapres/stars.png
  mapres/sun.png
  mapres/winter_doodads.png
  mapres/winter_main.png
  mapres/winter_mountains.png
  mapres/winter_mountains2.png
  mapres/winter_mountains3.png
  maps/ctf1.map
  maps/ctf2.map
  maps/ctf3.map
  maps/ctf4.map
  maps/ctf5.map
  maps/ctf6.map
  maps/ctf7.map
  maps/ctf8.map
  maps/dm1.map
  maps/dm2.map
  maps/dm3.map
  maps/dm6.map
  maps/dm7.map
  maps/dm8.map
  maps/dm9.map
  maps/license.txt
  maps/lms1.map
  maps/readme.txt
  maps/tutorial.map
  particles.png
  race_flag.png
  skins/beaver.json
  skins/bluekitty.json
  skins/bluestripe.json
  skins/body/bat.png
  skins/body/bear.png
  skins/body/beaver.png
  skins/body/dog.png
  skins/body/force.png
  skins/body/fox.png
  skins/body/hippo.png
  skins/body/kitty.png
  skins/body/koala.png
  skins/body/monkey.png
  skins/body/mouse.png
  skins/body/piglet.png
  skins/body/raccoon.png
  skins/body/spiky.png
  skins/body/standard.png
  skins/body/x_ninja.png
  skins/bot.png
  skins/brownbear.json
  skins/bumbler.json
  skins/cammo.json
  skins/cammostripes.json
  skins/cavebat.json
  skins/decoration/hair.png
  skins/decoration/twinbopp.png
  skins/decoration/twinmello.png
  skins/decoration/twinpen.png
  skins/decoration/unibop.png
  skins/decoration/unimelo.png
  skins/decoration/unipento.png
  skins/default.json
  skins/eyes/colorable.png
  skins/eyes/negative.png
  skins/eyes/standard.png
  skins/eyes/standardreal.png
  skins/eyes/x_ninja.png
  skins/feet/standard.png
  skins/force.json
  skins/fox.json
  skins/greycoon.json
  skins/greyfox.json
  skins/hands/standard.png
  skins/hippo.json
  skins/koala.json
  skins/limedog.json
  skins/limekitty.json
  skins/marking/bear.png
  skins/marking/belly1.png
  skins/marking/belly2.png
  skins/marking/blush.png
  skins/marking/bug.png
  skins/marking/cammo1.png
  skins/marking/cammo2.png
  skins/marking/cammostripes.png
  skins/marking/coonfluff.png
  skins/marking/donny.png
  skins/marking/downdony.png
  skins/marking/duodonny.png
  skins/marking/fox.png
  skins/marking/hipbel.png
  skins/marking/lowcross.png
  skins/marking/lowpaint.png
  skins/marking/marksman.png
  skins/marking/mice.png
  skins/marking/mixture1.png
  skins/marking/mixture2.png
  skins/marking/monkey.png
  skins/marking/panda1.png
  skins/marking/panda2.png
  skins/marking/purelove.png
  skins/marking/saddo.png
  skins/marking/setisu.png
  skins/marking/sidemarks.png
  skins/marking/singu.png
  skins/marking/stripe.png
  skins/marking/striped.png
  skins/marking/stripes.png
  skins/marking/stripes2.png
  skins/marking/thunder.png
  skins/marking/tiger1.png
  skins/marking/tiger2.png
  skins/marking/toptri.png
  skins/marking/triangular.png
  skins/marking/tricircular.png
  skins/marking/tripledon.png
  skins/marking/tritri.png
  skins/marking/twinbelly.png
  skins/marking/twincross.png
  skins/marking/twintri.png
  skins/marking/uppy.png
  skins/marking/warpaint.png
  skins/marking/warstripes.png
  skins/marking/whisker.png
  skins/marking/wildpaint.png
  skins/marking/wildpatch.png
  skins/marking/yinyang.png
  skins/monkey.json
  skins/paintgre.json
  skins/pandabear.json
  skins/panther.json
  skins/pento.json
  skins/piggy.json
  skins/pinky.json
  skins/raccoon.json
  skins/redbopp.json
  skins/redstripe.json
  skins/saddo.json
  skins/setisu.json
  skins/snowti.json
  skins/spiky.json
  skins/swardy.json
  skins/tiger.json
  skins/tooxy.json
  skins/toptri.json
  skins/twinbop.json
  skins/twintri.json
  skins/warmouse.json
  skins/warpaint.json
  skins/x_ninja.json
  skins/xmas_hat.png
  ui/blob.png
  ui/console.png
  ui/console_bar.png
  ui/debug_font.png
  ui/demo_buttons.png
  ui/file_icons.png
  ui/gametypes/alias.json
  ui/gametypes/block.png
  ui/gametypes/ctf.png
  ui/gametypes/ddracenetwork.png
  ui/gametypes/dm.png
  ui/gametypes/fng.png
  ui/gametypes/infection.png
  ui/gametypes/lms.png
  ui/gametypes/lts.png
  ui/gametypes/mod.png
  ui/gametypes/race.png
  ui/gametypes/tdm.png
  ui/gui_buttons.png
  ui/gui_cursor.png
  ui/gui_icons.png
  ui/gui_logo.png
  ui/icons/arrows.png
  ui/icons/chat_whisper.png
  ui/icons/friend.png
  ui/icons/level.png
  ui/icons/network.png
  ui/icons/timer_clock.png
  ui/icons/tools.png
  ui/menuimages/demos.png
  ui/menuimages/local_server.png
  ui/menuimages/play_game.png
  ui/menuimages/settings.png
  ui/no_skinpart.png
  ui/sound_icons.png
  ui/themes/auto.png
  ui/themes/autumn.png
  ui/themes/autumn_day.map
  ui/themes/autumn_night.map
  ui/themes/heavens.png
  ui/themes/heavens_day.map
  ui/themes/heavens_night.map
  ui/themes/jungle.png
  ui/themes/jungle_day.map
  ui/themes/jungle_night.map
  ui/themes/none.png
  ui/themes/winter.png
  ui/themes/winter_day.map
  ui/themes/winter_night.map
)

if(NOT EXISTS ${PROJECT_SOURCE_DIR}/datasrc/languages/index.json)
  message(WARNING "Missing datasrc/languages submodule. Please download a source release or update your git submodules with `git submodule update --init`")
  foreach(item ${EXPECTED_DATA})
    if(item MATCHES "^languages/")
      list(REMOVE_ITEM EXPECTED_DATA ${item})
    endif()
  endforeach()
endif()

if(NOT EXISTS ${PROJECT_SOURCE_DIR}/datasrc/maps/dm1.map)
  message(WARNING "Missing datasrc/maps submodule. Please download a source release or update your git submodules with `git submodule update --init`")
  foreach(item ${EXPECTED_DATA})
    if(item MATCHES "^maps/")
      list(REMOVE_ITEM EXPECTED_DATA ${item})
    endif()
  endforeach()
endif()

set_glob(DATA GLOB_RECURSE "json;map;png;rules;ttc;ttf;txt;opus" datasrc ${EXPECTED_DATA})

# file(COPY) below runs at configure time only; make datasrc changes trigger a
# reconfigure so data/ is not served stale.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${DATA})

########################################################################
# COPY DATA AND DLLS
########################################################################

foreach(datafile ${DATA})
  file(RELATIVE_PATH OUT ${PROJECT_SOURCE_DIR}/datasrc ${datafile})
  get_filename_component(DESTINATION data/${OUT} PATH)
  file(MAKE_DIRECTORY ${DESTINATION})
  file(COPY ${datafile} DESTINATION ${DESTINATION})
endforeach()

########################################################################
# SHADERS
########################################################################

# Shader sources live in datasrc/shaders. OpenGL ES ships GLSL ES as-is and
# compiles it at runtime, SDL_GPU needs SPIR-V generated at build time.

set(SHADER_SRC_DIR ${PROJECT_SOURCE_DIR}/datasrc/shaders)
set(SHADER_OUT_DIR ${PROJECT_BINARY_DIR}/data/shaders)

if(CLIENT)
  # Every shader output is produced by a build-time custom command so that
  # editing a shader source is always picked up by an incremental build. (The
  # GLES and Metal sources used to be copied with file(COPY), which only runs
  # when CMake configures, so stale shaders survived normal rebuilds.)
  set(SHADER_OUTPUTS)

  # OpenGL ES shaders are shipped as source and compiled by the driver.
  file(GLOB GLES_SHADERS ${SHADER_SRC_DIR}/gles/*.vert ${SHADER_SRC_DIR}/gles/*.frag)
  foreach(shader ${GLES_SHADERS})
    file(RELATIVE_PATH OUT ${SHADER_SRC_DIR} ${shader})
    set(OUTPUT ${SHADER_OUT_DIR}/${OUT})
    add_custom_command(OUTPUT ${OUTPUT}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUT_DIR}/gles
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${shader} ${OUTPUT}
      DEPENDS ${shader}
      COMMENT "Copying shader ${OUT}"
      VERBATIM)
    list(APPEND SHADER_OUTPUTS ${OUTPUT})
  endforeach()

  # Metal shaders are shipped as MSL source and compiled by the driver.
  file(GLOB METAL_SHADERS ${SHADER_SRC_DIR}/metal/*.msl)
  foreach(shader ${METAL_SHADERS})
    file(RELATIVE_PATH OUT ${SHADER_SRC_DIR} ${shader})
    set(OUTPUT ${SHADER_OUT_DIR}/${OUT})
    add_custom_command(OUTPUT ${OUTPUT}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUT_DIR}/metal
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${shader} ${OUTPUT}
      DEPENDS ${shader}
      COMMENT "Copying shader ${OUT}"
      VERBATIM)
    list(APPEND SHADER_OUTPUTS ${OUTPUT})
  endforeach()

  # SDL_GPU shaders are compiled to SPIR-V; the sources themselves are not copied.
  find_program(GLSLC glslc)
  find_program(GLSLANG_VALIDATOR glslangValidator)
  if(GLSLC OR GLSLANG_VALIDATOR)
    file(GLOB VULKAN_SHADERS ${SHADER_SRC_DIR}/vulkan/*.vert ${SHADER_SRC_DIR}/vulkan/*.frag)
    foreach(shader ${VULKAN_SHADERS})
      get_filename_component(NAME ${shader} NAME)
      set(OUTPUT ${SHADER_OUT_DIR}/vulkan/${NAME}.spv)
      if(GLSLC)
        add_custom_command(OUTPUT ${OUTPUT}
          COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUT_DIR}/vulkan
          COMMAND ${GLSLC} --target-env=vulkan1.0 ${shader} -o ${OUTPUT}
          DEPENDS ${shader}
          COMMENT "Compiling shader ${NAME} to SPIR-V"
          VERBATIM)
      else()
        add_custom_command(OUTPUT ${OUTPUT}
          COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUT_DIR}/vulkan
          COMMAND ${GLSLANG_VALIDATOR} -V ${shader} -o ${OUTPUT}
          DEPENDS ${shader}
          COMMENT "Compiling shader ${NAME} to SPIR-V"
          VERBATIM)
      endif()
      list(APPEND SHADER_OUTPUTS ${OUTPUT})
    endforeach()
  else()
    message(WARNING "Neither glslc nor glslangValidator was found; SDL_GPU shaders will not be built")
  endif()

  if(SHADER_OUTPUTS)
    add_custom_target(shaders ALL DEPENDS ${SHADER_OUTPUTS})
  endif()
endif()

########################################################################
# CODE GENERATION
########################################################################

function(chash output_file)
  add_custom_command(OUTPUT ${output_file}
    COMMAND ${Python3_EXECUTABLE} scripts/cmd5.py ${ARGN}
      > "${PROJECT_BINARY_DIR}/${output_file}"
    DEPENDS scripts/cmd5.py ${ARGN}
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
  )
endfunction()

function(generate_source output_file script_parameter)
  add_custom_command(OUTPUT ${output_file}
    COMMAND ${Python3_EXECUTABLE} datasrc/compile.py ${script_parameter}
      > "${PROJECT_BINARY_DIR}/${output_file}"
    DEPENDS
      datasrc/compile.py
      datasrc/content.py
      datasrc/datatypes.py
      datasrc/network.py
      datasrc/network7.py
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
  )
endfunction()

file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/src/generated/")
if(GIT_FOUND)
  execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --git-dir
    ERROR_QUIET
    OUTPUT_VARIABLE PROJECT_GIT_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE PROJECT_GIT_DIR_ERROR
  )
  if(NOT PROJECT_GIT_DIR_ERROR)
    set(GIT_REVISION_EXTRA_DEPS
      ${PROJECT_GIT_DIR}/index
      ${PROJECT_GIT_DIR}/logs/HEAD
    )
  endif()
endif()
add_custom_command(OUTPUT ${PROJECT_BINARY_DIR}/src/generated/git_revision.cpp
  COMMAND ${Python3_EXECUTABLE}
    scripts/git_revision.py
    > ${PROJECT_BINARY_DIR}/src/generated/git_revision.cpp
  WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
  DEPENDS
    ${GIT_REVISION_EXTRA_DEPS}
    scripts/git_revision.py
)
chash("src/generated/nethash.cpp"
  "src/engine/shared/protocol.h"
  "src/game/tuning.h"
  "src/game/gamecore.cpp"
  "${PROJECT_BINARY_DIR}/src/generated/protocol.h"
)
generate_source("src/generated/client_data.cpp" "client_content_source")
generate_source("src/generated/client_data.h" "client_content_header")
generate_source("src/generated/protocol.cpp" "network_source")
generate_source("src/generated/protocol.h" "network_header")
generate_source("src/generated/protocol7.cpp" "network7_source")
generate_source("src/generated/protocol7.h" "network7_header")
generate_source("src/generated/server_data.cpp" "server_content_source")
generate_source("src/generated/server_data.h" "server_content_header")


########################################################################
# SHARED
########################################################################

# Sources
set_src(BASE GLOB_RECURSE src/base
  color.h
  detect.h
  hash.cpp
  hash.h
  hash_bundled.cpp
  hash_ctxt.h
  hash_libtomcrypt.cpp
  hash_openssl.cpp
  math.h
  system/aio.cpp
  system/aio.h
  system/base.h
  system/debug.cpp
  system/debug.h
  system/fs.cpp
  system/fs.h
  system/io.cpp
  system/io.h
  system/lock.cpp
  system/lock.h
  system/mem.cpp
  system/mem.h
  system/misc.cpp
  system/misc.h
  system/net.cpp
  system/net.h
  system/net_internal.h
  system/semaphore.cpp
  system/semaphore.h
  system/string.cpp
  system/string.h
  system/thread.cpp
  system/thread.h
  system/time.cpp
  system/time.h
  tl/algorithm.h
  tl/allocator.h
  tl/array.h
  tl/hashtable.h
  tl/inplace_array.h
  tl/partial_array.h
  tl/range.h
  tl/sorted_array.h
  tl/stream.h
  tl/string.h
  tl/threading.h
  uuid.cpp
  uuid.h
  vmath.h
)
set_src(ENGINE_INTERFACE GLOB src/engine
  client.h
  config.h
  console.h
  contacts.h
  demo.h
  engine.h
  graphics.h
  http.h
  input.h
  kernel.h
  keys.h
  map.h
  masterserver.h
  message.h
  server.h
  serverbrowser.h
  sound.h
  steamfriends.h
  storage.h
  textrender.h
  uuid.h
)
set_src(ENGINE_SHARED GLOB_RECURSE src/engine/shared
  compression.cpp
  compression.h
  config.cpp
  config.h
  config_variables.h
  console.cpp
  console.h
  datafile.cpp
  datafile.h
  demo.cpp
  demo.h
  econ.cpp
  econ.h
  engine.cpp
  filecollection.cpp
  filecollection.h
  http.cpp
  http_request.cpp
  http_request.h
  huffman.cpp
  huffman.h
  jobs.cpp
  jobs.h
  jsonparser.cpp
  jsonparser.h
  jsonwriter.cpp
  jsonwriter.h
  kernel.cpp
  legacy/network7.cpp
  legacy/network7.h
  legacy/network_translator.cpp
  legacy/network_translator.h
  linereader.cpp
  linereader.h
  map.cpp
  masterserver.cpp
  memheap.cpp
  memheap.h
  net_queue.h
  netban.cpp
  netban.h
  network.cpp
  network.h
  network_client.cpp
  network_conn.cpp
  network_console.cpp
  network_console_conn.cpp
  network_server.cpp
  network_token.cpp
  packer.cpp
  packer.h
  protocol.h
  protocol_ex.cpp
  protocol_ex.h
  protocol_ex_msgs.h
  ringbuffer.cpp
  ringbuffer.h
  snapshot.cpp
  snapshot.h
  storage.cpp
  uuid_manager.cpp
  uuid_manager.h
  zstd_dict.cpp
  zstd_dict.h
)
set(ENGINE_GENERATED_SHARED src/generated/nethash.cpp src/generated/protocol.cpp src/generated/protocol.h src/generated/protocol7.cpp src/generated/protocol7.h)
set_src(GAME_SHARED GLOB src/game
  collision.cpp
  collision.h
  commands.h
  config_variables.h
  gamecore.cpp
  gamecore.h
  layers.cpp
  layers.h
  localization.cpp
  localization.h
  mapitems.h
  tuning.h
  variables.h
  version.h
  voting.h
)
set(GAME_GENERATED_SHARED
  src/generated/git_revision.cpp
  src/generated/nethash.cpp
  src/generated/protocol.h
)

set(DEPS ${DEP_JSON} ${DEP_MD5})

# Libraries
set(LIBS ${CMAKE_THREAD_LIBS_INIT} OpenSSL::Crypto CURL::libcurl zlib-ng::zlib zstd::libzstd ${PLATFORM_LIBS})

# Targets
add_library(engine-shared EXCLUDE_FROM_ALL OBJECT ${ENGINE_INTERFACE} ${ENGINE_SHARED} ${ENGINE_GENERATED_SHARED} ${BASE})
add_library(game-shared EXCLUDE_FROM_ALL OBJECT ${GAME_SHARED} ${GAME_GENERATED_SHARED})
list(APPEND TARGETS_OWN engine-shared game-shared)


########################################################################
# CLIENT
########################################################################

if(CLIENT)
  # Sources
  set_src(ENGINE_CLIENT GLOB src/engine/client
    backend_sdl.cpp
    backend_sdl.h
    backend_sdlgpu.cpp
    backend_sdlgpu.h
    client.cpp
    client.h
    contacts.cpp
    contacts.h
    font_download.cpp
    font_download.h
    graphics_threaded.cpp
    graphics_threaded.h
    graphics_threaded_null.h
    input.cpp
    input.h
    keynames.h
    serverbrowser.cpp
    serverbrowser.h
    serverbrowser_entry.h
    serverbrowser_fav.cpp
    serverbrowser_fav.h
    serverbrowser_filter.cpp
    serverbrowser_filter.h
    sound.cpp
    sound.h
    steam.cpp
    steam.h
    textrender.cpp
    textrender.h
  )
  set_src(GAME_CLIENT GLOB_RECURSE src/game/client
    animstate.cpp
    animstate.h
    component.h
    components/binds.cpp
    components/binds.h
    components/broadcast.cpp
    components/broadcast.h
    components/camera.cpp
    components/camera.h
    components/chat.cpp
    components/chat.h
    components/console.cpp
    components/console.h
    components/controls.cpp
    components/controls.h
    components/countryflags.cpp
    components/countryflags.h
    components/damageind.cpp
    components/damageind.h
    components/debughud.cpp
    components/debughud.h
    components/effects.cpp
    components/effects.h
    components/emoticon.cpp
    components/emoticon.h
    components/flow.cpp
    components/flow.h
    components/hud.cpp
    components/hud.h
    components/infomessages.cpp
    components/infomessages.h
    components/items.cpp
    components/items.h
    components/map.cpp
    components/map.h
    components/mapimages.cpp
    components/mapimages.h
    components/maplayers.cpp
    components/maplayers.h
    components/mapsounds.cpp
    components/mapsounds.h
    components/menus.cpp
    components/menus.h
    components/menus_browser.cpp
    components/menus_callback.cpp
    components/menus_demo.cpp
    components/menus_ingame.cpp
    components/menus_settings.cpp
    components/menus_start.cpp
    components/menus_steam.cpp
    components/motd.cpp
    components/motd.h
    components/nameplates.cpp
    components/nameplates.h
    components/notifications.cpp
    components/notifications.h
    components/particles.cpp
    components/particles.h
    components/scoreboard.cpp
    components/scoreboard.h
    components/skins.cpp
    components/skins.h
    components/sounds.cpp
    components/sounds.h
    components/spectator.cpp
    components/spectator.h
    components/stats.cpp
    components/stats.h
    components/steamfriends.cpp
    components/steamfriends.h
    components/tees.cpp
    components/tees.h
    components/voting.cpp
    components/voting.h
    gameclient.cpp
    gameclient.h
    gif_animation.cpp
    gif_animation.h
    lineinput.cpp
    lineinput.h
    render.cpp
    render.h
    render_map.cpp
    texture_array.cpp
    texture_array.h
    ui.cpp
    ui.h
    ui_listbox.cpp
    ui_listbox.h
    ui_rect.cpp
    ui_rect.h
    ui_scrollregion.cpp
    ui_scrollregion.h
  )
  set(GAME_GENERATED_CLIENT
    src/generated/client_data.cpp
    src/generated/client_data.h
  )
  set(CLIENT_SRC ${PLATFORM_CLIENT} ${ENGINE_CLIENT} ${GAME_CLIENT} ${GAME_GENERATED_CLIENT})

  set(DEPS_CLIENT ${DEPS} ${DEP_GLAD})

  # Libraries
  set(LIBS_CLIENT
    ${LIBS}
    Freetype::Freetype
    ${HARFBUZZ_TARGET}
    spng::spng
    SDL3::SDL3
    Opus::opus
    Opusfile::opusfile
    ${PLATFORM_CLIENT_LIBS}
  )

  if(TARGET_OS STREQUAL "windows")
    set(CLIENT_ICON "other/icons/teeworlds.rc")
    if(NOT MINGW)
      set(CLIENT_MANIFEST "other/manifest/teeworlds.manifest")
    else()
      set(CLIENT_MANIFEST "other/manifest/teeworlds.rc")
    endif()
  else()
    set(CLIENT_ICON)
  endif()

  # Target
  set(TARGET_CLIENT ${CLIENT_EXECUTABLE})
  add_executable(${TARGET_CLIENT}
    ${CLIENT_SRC}
    ${CLIENT_ICON}
    ${CLIENT_MANIFEST}
    ${DEPS_CLIENT}
    $<TARGET_OBJECTS:engine-shared>
    $<TARGET_OBJECTS:game-shared>
  )
  target_link_libraries(${TARGET_CLIENT} ${LIBS_CLIENT})

  # giflib decodes the animated avatars of the Steam friends list. It is
  # optional: without it avatars fall back to the still Steam ones.
  if(GIF_FOUND)
    target_compile_definitions(${TARGET_CLIENT} PRIVATE CONF_GIFLIB)
    target_link_libraries(${TARGET_CLIENT} GIF::GIF)
  else()
    message(STATUS "giflib not found: animated Steam avatars are disabled")
  endif()

  if(STEAM)
    target_compile_definitions(${TARGET_CLIENT} PRIVATE CONF_STEAM)
    target_include_directories(${TARGET_CLIENT} PRIVATE "${STEAM_INCLUDE_DIR}")
    target_link_libraries(${TARGET_CLIENT} "${STEAM_LIBRARY}")
  endif()

  list(APPEND TARGETS_OWN ${TARGET_CLIENT})
  list(APPEND TARGETS_LINK ${TARGET_CLIENT})
endif()


########################################################################
# SERVER
########################################################################

# Sources
set_src(ENGINE_SERVER GLOB src/engine/server
  register.cpp
  register.h
  server.cpp
  server.h
)
set_src(GAME_SERVER GLOB_RECURSE src/game/server
  alloc.h
  clientmask.h
  entities/character.cpp
  entities/character.h
  entities/flag.cpp
  entities/flag.h
  entities/laser.cpp
  entities/laser.h
  entities/pickup.cpp
  entities/pickup.h
  entities/projectile.cpp
  entities/projectile.h
  entity.cpp
  entity.h
  eventhandler.cpp
  eventhandler.h
  gamecontext.cpp
  gamecontext.h
  gamecontroller.cpp
  gamecontroller.h
  gamemodes/infection/reinfected.cpp
  gamemodes/infection/reinfected.h
  gamemodes/infection/riwall.cpp
  gamemodes/infection/riwall.h
  gamemodes/instagib/core.cpp
  gamemodes/instagib/core.h
  gamemodes/instagib/instagib.cpp
  gamemodes/mod.cpp
  gamemodes/mod.h
  gamemodes/tutorial.cpp
  gamemodes/tutorial.h
  gamemodes/vanilla/ctf.cpp
  gamemodes/vanilla/ctf.h
  gamemodes/vanilla/dm.cpp
  gamemodes/vanilla/dm.h
  gamemodes/vanilla/lms.cpp
  gamemodes/vanilla/lms.h
  gamemodes/vanilla/lts.cpp
  gamemodes/vanilla/lts.h
  gamemodes/vanilla/tdm.cpp
  gamemodes/vanilla/tdm.h
  gameworld.cpp
  gameworld.h
  player.cpp
  player.h
)
set(GAME_GENERATED_SERVER
  src/generated/server_data.cpp
  src/generated/server_data.h
)
set(SERVER_SRC ${ENGINE_SERVER} ${GAME_SERVER} ${GAME_GENERATED_SERVER})
if(TARGET_OS STREQUAL "windows")
  set(SERVER_ICON "other/icons/teeworlds_srv.rc")
else()
  set(SERVER_ICON)
endif()

# Libraries
set(LIBS_SERVER ${LIBS})

# Target
set(TARGET_SERVER ${SERVER_EXECUTABLE})
add_executable(${TARGET_SERVER}
  ${DEPS}
  ${SERVER_SRC}
  ${SERVER_ICON}
  $<TARGET_OBJECTS:engine-shared>
  $<TARGET_OBJECTS:game-shared>
)
target_link_libraries(${TARGET_SERVER} ${LIBS_SERVER})
list(APPEND TARGETS_OWN ${TARGET_SERVER})
list(APPEND TARGETS_LINK ${TARGET_SERVER})

if(TARGET_OS AND TARGET_OS STREQUAL "mac")
  set(SERVER_LAUNCHER_SRC src/macoslaunch/server.mm)
  set(TARGET_SERVER_LAUNCHER ${TARGET_SERVER}-Launcher)
  add_executable(${TARGET_SERVER_LAUNCHER} ${SERVER_LAUNCHER_SRC})
  target_link_libraries(${TARGET_SERVER_LAUNCHER} ${COCOA})
  list(APPEND TARGETS_OWN ${TARGET_SERVER_LAUNCHER})
  list(APPEND TARGETS_LINK ${TARGET_SERVER_LAUNCHER})
endif()

########################################################################
# VARIOUS TARGETS
########################################################################

set_src(MASTERSRV_SRC GLOB src/mastersrv mastersrv.cpp mastersrv.h)

set(TARGET_MASTERSRV mastersrv)

add_executable(${TARGET_MASTERSRV} EXCLUDE_FROM_ALL ${MASTERSRV_SRC} $<TARGET_OBJECTS:engine-shared> ${DEPS})

target_link_libraries(${TARGET_MASTERSRV} ${LIBS})

list(APPEND TARGETS_OWN ${TARGET_MASTERSRV})
list(APPEND TARGETS_LINK ${TARGET_MASTERSRV})

set(TARGETS_TOOLS)
set_src(TOOLS GLOB src/tools
  crapnet.cpp
  fake_server.cpp
  map_resave.cpp
  map_version.cpp
  map_version_legacy.cpp
  packetgen.cpp
)
foreach(ABS_T ${TOOLS})
  file(RELATIVE_PATH T "${PROJECT_SOURCE_DIR}/src/tools/" ${ABS_T})
  if(T MATCHES "\\.cpp$")
    string(REGEX REPLACE "\\.cpp$" "" TOOL "${T}")
    add_executable(${TOOL} EXCLUDE_FROM_ALL
      ${DEPS}
      src/tools/${TOOL}.cpp
      ${EXTRA_TOOL_SRC}
      $<TARGET_OBJECTS:engine-shared>
    )
    target_link_libraries(${TOOL} ${LIBS})
    list(APPEND TARGETS_TOOLS ${TOOL})
  endif()
endforeach()

list(APPEND TARGETS_OWN ${TARGETS_TOOLS})
list(APPEND TARGETS_LINK ${TARGETS_TOOLS})

add_custom_target(tools DEPENDS ${TARGETS_TOOLS})
add_custom_target(everything DEPENDS ${TARGETS_OWN})

# The SPIR-V shaders are generated by a custom command, so make them a
# dependency of the client and of everything: building "everything" alone does
# not build the ALL target, which would leave the packaged data without them.
if(TARGET shaders)
  if(CLIENT)
    add_dependencies(${TARGET_CLIENT} shaders)
  endif()
  add_dependencies(everything shaders)
endif()

########################################################################
# TESTS
########################################################################

if(GTEST_FOUND OR DOWNLOAD_GTEST)
  set_src(TESTS GLOB src/test
    aio.cpp
    bytes_be.cpp
    compression.cpp
    config.cpp
    datafile.cpp
    fs.cpp
    git_revision.cpp
    hash.cpp
    io.cpp
    jsonparser.cpp
    jsonwriter.cpp
    packer.cpp
    snapshot.cpp
    sorted_array.cpp
    storage.cpp
    str.cpp
    test.cpp
    test.h
    thread.cpp
  )
  set(TARGET_TESTRUNNER testrunner)
  add_executable(${TARGET_TESTRUNNER} EXCLUDE_FROM_ALL
    ${TESTS}
    $<TARGET_OBJECTS:engine-shared>
    $<TARGET_OBJECTS:game-shared>
    ${DEPS}
  )
  target_link_libraries(${TARGET_TESTRUNNER} ${LIBS} ${GTEST_LIBRARIES})
  target_include_directories(${TARGET_TESTRUNNER} PRIVATE ${GTEST_INCLUDE_DIRS})

  list(APPEND TARGETS_OWN ${TARGET_TESTRUNNER})
  list(APPEND TARGETS_LINK ${TARGET_TESTRUNNER})

  add_custom_target(run_tests
    COMMAND $<TARGET_FILE:${TARGET_TESTRUNNER}> ${TESTRUNNER_ARGS}
    COMMENT Running tests
    DEPENDS ${TARGET_TESTRUNNER}
    USES_TERMINAL
  )
endif()

########################################################################
# INSTALLATION
########################################################################

function(escape_regex VAR STRING)
  string(REGEX REPLACE "([][^$.+*?|()\\\\])" "\\\\\\1" ESCAPED "${STRING}")
  set(${VAR} ${ESCAPED} PARENT_SCOPE)
endfunction()

function(escape_backslashes VAR STRING)
  string(REGEX REPLACE "\\\\" "\\\\\\\\" ESCAPED "${STRING}")
  set(${VAR} ${ESCAPED} PARENT_SCOPE)
endfunction()

function(max_length VAR)
  set(MAX_LENGTH 0)
  foreach(str ${ARGN})
    string(LENGTH ${str} LENGTH)
    if(LENGTH GREATER MAX_LENGTH)
      set(MAX_LENGTH ${LENGTH})
    endif()
  endforeach()
  set(${VAR} ${MAX_LENGTH} PARENT_SCOPE)
endfunction()

# Tries to generate a list of regex that matches everything except the given
# parameters.
function(regex_inverted VAR)
  max_length(MAX_LENGTH ${ARGN})
  math(EXPR UPPER_BOUND "${MAX_LENGTH}-1")

  set(REMAINING ${ARGN})
  set(RESULT)

  foreach(i RANGE ${UPPER_BOUND})
    set(TEMP ${REMAINING})
    set(REMAINING)
    foreach(str ${TEMP})
      string(LENGTH ${str} LENGTH)
      if(i LESS LENGTH)
        list(APPEND REMAINING ${str})
      endif()
    endforeach()

    set(ADDITIONAL)
    foreach(outer ${REMAINING})
      string(SUBSTRING ${outer} 0 ${i} OUTER_PREFIX)
      set(CHARS "")
      foreach(inner ${REMAINING})
        string(SUBSTRING ${inner} 0 ${i} INNER_PREFIX)
        if(OUTER_PREFIX STREQUAL INNER_PREFIX)
          string(SUBSTRING ${inner} ${i} 1 INNER_NEXT)
          set(CHARS "${CHARS}${INNER_NEXT}")
        endif()
      endforeach()
      escape_regex(OUTER_PREFIX_ESCAPED "${OUTER_PREFIX}")

      list(APPEND ADDITIONAL "${OUTER_PREFIX_ESCAPED}([^${CHARS}]|$)")
    endforeach()
    list(REMOVE_DUPLICATES ADDITIONAL)
    list(APPEND RESULT ${ADDITIONAL})
  endforeach()
  set(${VAR} ${RESULT} PARENT_SCOPE)
endfunction()

set(CPACK_PACKAGE_NAME ${PROJECT_NAME})
set(CPACK_GENERATOR TGZ TXZ)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_STRIP_FILES TRUE)
set(CPACK_COMPONENTS_ALL portable)
set(CPACK_SOURCE_GENERATOR 7Z TGZ TBZ2 TXZ)
set(CPACK_PACKAGE_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set(CPACK_PACKAGE_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set(CPACK_PACKAGE_VERSION_PATCH ${PROJECT_VERSION_PATCH})
set(CPACK_PACKAGE_VERSION ${CPACK_PACKAGE_VERSION_MAJOR}.${CPACK_PACKAGE_VERSION_MINOR}.${CPACK_PACKAGE_VERSION_PATCH})
set(CPACK_SYSTEM_NAME ${CMAKE_SYSTEM_NAME})

if(TARGET_OS AND TARGET_BITS)
  if(TARGET_OS STREQUAL "windows")
    set(CPACK_SYSTEM_NAME "win${TARGET_BITS}")
    set(CPACK_GENERATOR 7Z)
  elseif(TARGET_OS STREQUAL "linux")
    # Assuming Intel here.
    if(TARGET_BITS EQUAL 32)
      set(CPACK_SYSTEM_NAME "linux_x86")
    elseif(TARGET_BITS EQUAL 64)
      set(CPACK_SYSTEM_NAME "linux_x86_64")
    endif()
  elseif(TARGET_OS STREQUAL "mac")
    set(CPACK_SYSTEM_NAME "macos")
    set(CPACK_GENERATOR DragNDrop)
  endif()
endif()

set(CPACK_PACKAGE_FILE_NAME ${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-${CPACK_SYSTEM_NAME})
set(CPACK_ARCHIVE_PORTABLE_FILE_NAME ${CPACK_PACKAGE_FILE_NAME})
set(CPACK_SOURCE_PACKAGE_FILE_NAME ${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-src)
set(CPACK_SOURCE_FILES
  CMakeLists.txt
  bam.lua
  cmake/
  configure.lua
  datasrc/
  license.txt
  other/
  readme.md
  scripts/
  src/
  storage.cfg
)
set(CPACK_SOURCE_IGNORE_FILES
  "\\\\.o$"
  "\\\\.pyc$"
  "/\\\\.git"
  "/__pycache__/"
)

regex_inverted(CPACK_SOURCE_FILES_INVERTED ${CPACK_SOURCE_FILES})
escape_regex(PROJECT_SOURCE_DIR_ESCAPED ${PROJECT_SOURCE_DIR})

foreach(str ${CPACK_SOURCE_FILES_INVERTED})
  escape_backslashes(STR_ESCAPED "${PROJECT_SOURCE_DIR_ESCAPED}/${str}")
  list(APPEND CPACK_SOURCE_IGNORE_FILES "${STR_ESCAPED}")
endforeach()

set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME ${PROJECT_NAME})

set(CPACK_TARGETS
  ${TARGET_CLIENT}
  ${TARGET_SERVER}
)
set(CPACK_DIRS ${PROJECT_BINARY_DIR}/data)
set(CPACK_FILES
  license.txt
  storage.cfg
)
if(TARGET_OS STREQUAL "windows")
  list(APPEND CPACK_FILES other/config_directory.bat)
endif()

if(NOT DEV)
  install(DIRECTORY ${CPACK_DIRS} DESTINATION share/${PROJECT_NAME} COMPONENT data)
  install(FILES ${CPACK_FILES} DESTINATION share/${PROJECT_NAME} COMPONENT data)

  set(EXTRA_ARGS DESTINATION . COMPONENT portable EXCLUDE_FROM_ALL)
  install(TARGETS ${CPACK_TARGETS} ${EXTRA_ARGS})
  install(DIRECTORY ${CPACK_DIRS} ${EXTRA_ARGS})
  install(FILES ${CPACK_FILES} ${EXTRA_ARGS})
  if((DMGTOOLS_FOUND OR HDIUTIL) AND MACOS_DO_INSTALL)
    configure_file(other/bundle/client/Info.plist.in ${PROJECT_BINARY_DIR}/bundle/client/Info.plist)
    configure_file(other/bundle/server/Info.plist.in ${PROJECT_BINARY_DIR}/bundle/server/Info.plist)
    set_target_properties(${TARGET_CLIENT} PROPERTIES
      MACOSX_BUNDLE TRUE
      MACOSX_BUNDLE_INFO_PLIST "${PROJECT_BINARY_DIR}/bundle/client/Info.plist"
      MACOSX_BUNDLE_ICON_FILE "${PROJECT_SOURCE_DIR}/other/icons/${TARGET_CLIENT}.icns"
    )
    set_target_properties(${TARGET_SERVER} PROPERTIES
      MACOSX_BUNDLE TRUE
      MACOSX_BUNDLE_INFO_PLIST "${PROJECT_BINARY_DIR}/bundle/server/Info.plist"
      MACOSX_BUNDLE_ICON_FILE "${PROJECT_SOURCE_DIR}/other/icons/${TARGET_SERVER}.icns"
    )
  else()
    install(TARGETS ${CPACK_TARGETS} DESTINATION bin COMPONENT Runtime)
  endif()

  if(APPLE)
    # macOS: BundleUtilities copies and rewrites the dylibs inside the .app.
    set(FIXUP_BUNDLE_SCRIPT "${CMAKE_BINARY_DIR}/.install_deps.cmake")
    configure_file(
      "${PROJECT_SOURCE_DIR}/cmake/FixupBundleHelper.cmake.in"
      "${FIXUP_BUNDLE_SCRIPT}"
      @ONLY
    )
    install(SCRIPT "${FIXUP_BUNDLE_SCRIPT}" COMPONENT portable)
  endif()

  if(BUNDLE_RUNTIME_DEPS AND NOT APPLE)
    # Linux/Windows: copy the non-system shared libraries into the package so it
    # does not depend on what the Steam Linux Runtime happens to provide.
    # RuntimeDepsExcludes.cmake is included verbatim by the install script (it
    # must not go through configure_file, which would break the regex escaping).
    set(RUNTIME_DEPS_EXCLUDES_FILE "${PROJECT_SOURCE_DIR}/cmake/RuntimeDepsExcludes.cmake")
    # The install step resolves the dependencies *after* CMake has rewritten the
    # RPATH, so libraries that only exist in a custom prefix have to be found via
    # an explicit search path. Paths are normalized to forward slashes because the
    # list is substituted into the install script through configure_file().
    # Earlier entries win, so the prefixes the build was configured against come
    # first.
    set(RUNTIME_DEPS_SEARCH_DIRS "")
    foreach(_dep_prefix IN LISTS CMAKE_PREFIX_PATH)
      file(TO_CMAKE_PATH "${_dep_prefix}" _dep_prefix)
      list(APPEND RUNTIME_DEPS_SEARCH_DIRS "${_dep_prefix}")
      if(TARGET_OS STREQUAL "windows")
        list(APPEND RUNTIME_DEPS_SEARCH_DIRS "${_dep_prefix}/bin")
      else()
        list(APPEND RUNTIME_DEPS_SEARCH_DIRS "${_dep_prefix}/lib")
      endif()
    endforeach()
    if(TARGET_OS STREQUAL "windows")
      # file(GET_RUNTIME_DEPENDENCIES) does *not* search PATH on Windows: it only
      # looks next to the depending file, in System32/the Windows directory and in
      # the DIRECTORIES below. MSYS2/MinGW keeps the DLLs of every third-party
      # package (zlib-ng, libspng, freetype, opus, openssl, curl, ...) in the same
      # directory as the compiler, so derive that directory from the compiler
      # itself. Without this the packaged Windows build silently misses all of
      # them and only runs on machines that happen to have MSYS2 installed.
      set(_runtime_deps_compiler "${CMAKE_C_COMPILER}")
      if(NOT IS_ABSOLUTE "${_runtime_deps_compiler}")
        find_program(_runtime_deps_compiler NAMES "${CMAKE_C_COMPILER}")
      endif()
      if(_runtime_deps_compiler)
        get_filename_component(_runtime_deps_compiler_dir "${_runtime_deps_compiler}" DIRECTORY)
        file(TO_CMAKE_PATH "${_runtime_deps_compiler_dir}" _runtime_deps_compiler_dir)
        list(APPEND RUNTIME_DEPS_SEARCH_DIRS "${_runtime_deps_compiler_dir}")
      endif()
    endif()
    # Explicit escape hatch, e.g. -DRUNTIME_DEPS_EXTRA_DIRS=C:/msys64/ucrt64/bin.
    foreach(_extra_dir IN LISTS RUNTIME_DEPS_EXTRA_DIRS)
      file(TO_CMAKE_PATH "${_extra_dir}" _extra_dir)
      list(APPEND RUNTIME_DEPS_SEARCH_DIRS "${_extra_dir}")
    endforeach()
    if(RUNTIME_DEPS_SEARCH_DIRS)
      list(REMOVE_DUPLICATES RUNTIME_DEPS_SEARCH_DIRS)
    endif()
    if(STEAM)
      # libsteam_api lives in the SDK, which is not part of CMAKE_PREFIX_PATH.
      file(TO_CMAKE_PATH "${STEAM_RUNTIME_DIR}" _steam_runtime_dir)
      list(APPEND RUNTIME_DEPS_SEARCH_DIRS "${_steam_runtime_dir}")
    endif()
    set(RUNTIME_DEPS_INSTALL_SCRIPT "${CMAKE_BINARY_DIR}/InstallRuntimeDeps.cmake")
    configure_file(
      "${PROJECT_SOURCE_DIR}/cmake/InstallRuntimeDeps.cmake.in"
      "${RUNTIME_DEPS_INSTALL_SCRIPT}"
      @ONLY
    )
    install(SCRIPT "${RUNTIME_DEPS_INSTALL_SCRIPT}" COMPONENT portable)
    # Also bundle for the plain `bin/` layout produced by a bare
    # `cmake --install` (the Runtime component is never part of a CPack package).
    install(SCRIPT "${RUNTIME_DEPS_INSTALL_SCRIPT}" COMPONENT Runtime)
  endif()
endif()

# Unset these variables, they might do something in the future of CPack.
unset(CPACK_SOURCE_FILES)
unset(CPACK_SOURCE_FILES_INVERTED)
unset(CPACK_TARGETS)
unset(CPACK_DIRS)
unset(CPACK_FILES)

include(CPack)

########################################################################
# COMPILER-SPECIFICS
########################################################################

# In the future (CMake 3.8.0+), use source_group(TREE ...)
macro(source_group_tree dir)
  file(GLOB ents RELATIVE ${PROJECT_SOURCE_DIR}/${dir} ${PROJECT_SOURCE_DIR}/${dir}/*)
  foreach(ent ${ents})
    if(IS_DIRECTORY ${PROJECT_SOURCE_DIR}/${dir}/${ent})
      source_group_tree(${dir}/${ent})
    else()
      string(REPLACE "/" "\\" group ${dir})
      source_group(${group} FILES ${PROJECT_SOURCE_DIR}/${dir}/${ent})
    endif()
  endforeach()
endmacro()
source_group_tree(src)

set(TARGETS ${TARGETS_OWN} ${TARGETS_DEP})

foreach(target ${TARGETS})
  if(MSVC)
    if(POLICY CMP0091)
      set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<${DBG}:Debug>")
    else()
      target_compile_options(${target} PRIVATE $<$<NOT:${DBG}>:/MT> $<${DBG}:/MTd>)
    endif()
    target_compile_options(${target} PRIVATE /MP) # Use multiple cores
    target_compile_options(${target} PRIVATE /EHsc) # Only catch C++ exceptions with catch.
    target_compile_options(${target} PRIVATE /GS) # Protect the stack pointer.
    target_compile_options(${target} PRIVATE /wd4996) # Use of non-_s functions.
    target_compile_options(${target} PRIVATE /utf-8) # Use UTF-8 for source files.
  endif()
  if(OUR_FLAGS)
    target_compile_options(${target} PRIVATE ${OUR_FLAGS})
  endif()
  if(OUR_FLAGS_CXX)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${OUR_FLAGS_CXX}>)
  endif()
  if(DEFINE_FORTIFY_SOURCE)
    target_compile_definitions(${target} PRIVATE $<$<NOT:$<CONFIG:Debug>>:_FORTIFY_SOURCE=2>) # Detect some buffer overflows.
  endif()
  target_compile_definitions(${target} PRIVATE _GLIBCXX_ASSERTIONS) # Enable run-time bounds-checking for the STL
endforeach()

foreach(target ${TARGETS_LINK})
  if(MSVC)
    set_property(TARGET ${target} APPEND PROPERTY LINK_FLAGS /SAFESEH:NO) # Disable SafeSEH because the shipped libraries don't support it (would cause error LNK2026 otherwise).
  endif()
  if(TARGET_OS STREQUAL "mac")
    target_link_libraries(${target} -stdlib=libc++)
  endif()
  if((MINGW OR TARGET_OS STREQUAL "linux") AND PREFER_BUNDLED_LIBS)
    # Statically link the standard libraries with on MinGW/Linux so we don't
    # have to ship them as DLLs.
    target_link_libraries(${target} -static-libgcc)
    target_link_libraries(${target} -static-libstdc++)
    if(MINGW)
      # Link pthread library statically instead of dynamically.
      # Solution from https://stackoverflow.com/a/28001261.
      target_link_libraries(${target} -Wl,-Bstatic -lstdc++ -lpthread -Wl,-Bdynamic)
    endif()
  endif()
endforeach()

foreach(target ${TARGETS_OWN})
  if(MSVC)
    target_compile_options(${target} PRIVATE /W3)
    target_compile_options(${target} PRIVATE /wd4244) # Possible loss of data (float -> int, int -> float, etc.).
    target_compile_options(${target} PRIVATE /wd4267) # Possible loss of data (size_t - int on win64).
    target_compile_options(${target} PRIVATE /wd4800) # Implicit conversion of int to bool.
  endif()
  if(TARGET_OS STREQUAL "windows")
    target_compile_definitions(${target} PRIVATE _WIN32_WINNT=0x0A00)
    target_compile_definitions(${target} PRIVATE WINVER=0x0A00)
    target_compile_definitions(${target} PRIVATE UNICODE) # Windows headers
    target_compile_definitions(${target} PRIVATE _UNICODE) # C-runtime
  endif()
  if(OUR_FLAGS_OWN)
    target_compile_options(${target} PRIVATE ${OUR_FLAGS_OWN})
  endif()
  target_include_directories(${target} PRIVATE ${PROJECT_BINARY_DIR}/src)
  target_include_directories(${target} PRIVATE src)
  target_compile_definitions(${target} PRIVATE $<$<CONFIG:Debug>:CONF_DEBUG>)
  target_include_directories(${target} PRIVATE ${CURL_INCLUDE_DIRS})
  target_include_directories(${target} PRIVATE ${zlib-ng_INCLUDE_DIR})
  if(OPENSSL_FOUND)
    target_compile_definitions(${target} PRIVATE CONF_OPENSSL)
    target_include_directories(${target} PRIVATE ${OPENSSL_INCLUDE_DIR})
  endif()
  if(HEADLESS_CLIENT)
    target_compile_definitions(${target} PRIVATE CONF_HEADLESS_CLIENT)
  endif()
endforeach()

foreach(target ${TARGETS_DEP})
  if(MSVC)
    target_compile_options(${target} PRIVATE /W0)
  endif()
  if(OUR_FLAGS_DEP)
    target_compile_options(${target} PRIVATE ${OUR_FLAGS_DEP})
  endif()
endforeach()
