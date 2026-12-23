# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.25)
project(LumenGlass VERSION 0.1.4 LANGUAGES CXX RC ASM_MASM)

if(NOT WIN32 OR NOT MSVC)
  message(FATAL_ERROR "Lumen Glass builds on Windows with MSVC (Visual Studio or its Build Tools).")
endif()

option(LUMEN_BUILD_TESTS "Build the unit tests and the soak test" ON)
option(LUMEN_ASAN "Build with AddressSanitizer" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static C runtime: lumen-glass.exe needs no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Shared compiler settings for every target in this project.
add_library(lumen_build_options INTERFACE)
target_compile_definitions(lumen_build_options INTERFACE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_compile_options(lumen_build_options INTERFACE
  $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX /permissive- /utf-8 /Zc:__cplusplus /Zc:inline /Gy /Gw>)

# Settings for code that runs inside explorer.exe: never sanitized, because
# Explorer is not built with AddressSanitizer and cannot load its runtime.
add_library(lumen_plain_options INTERFACE)
target_link_libraries(lumen_plain_options INTERFACE lumen_build_options)
target_compile_options(lumen_plain_options INTERFACE $<$<COMPILE_LANGUAGE:CXX>:/guard:cf>)
target_link_options(lumen_plain_options INTERFACE /guard:cf /CETCOMPAT)

# Settings for everything else: sanitized in the AddressSanitizer build.
add_library(lumen_options INTERFACE)
if(LUMEN_ASAN)
  # AddressSanitizer cannot be combined with run-time checks or incremental linking.
  foreach(flags CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELWITHDEBINFO)
    string(REPLACE "/RTC1" "" ${flags} "${${flags}}")
  endforeach()
  target_link_libraries(lumen_options INTERFACE lumen_build_options)
  target_compile_options(lumen_options INTERFACE $<$<COMPILE_LANGUAGE:CXX>:/fsanitize=address /Zi>)
  target_link_options(lumen_options INTERFACE /INCREMENTAL:NO /DEBUG)
else()
  target_link_libraries(lumen_options INTERFACE lumen_plain_options)
endif()

configure_file(src/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.h @ONLY)

# Pure code with no Windows calls: unit tested.
set(lumen_core_sources
  src/core/crash_guard.cpp
  src/core/geometry.cpp
  src/core/glass_look.cpp
  src/core/host_task.cpp
  src/core/lens_plan.cpp
  src/core/options.cpp
  src/core/pe_identity.cpp
  src/core/refraction.cpp
  src/core/settings.cpp
  src/core/startup.cpp
  src/core/surface_targets.cpp
  src/core/text.cpp)
add_library(lumen_core STATIC ${lumen_core_sources})
target_include_directories(lumen_core PUBLIC src)
target_link_libraries(lumen_core PUBLIC lumen_options)
# The same code for the Explorer module, unsanitized in every build.
if(LUMEN_ASAN)
  add_library(lumen_core_plain STATIC ${lumen_core_sources})
  target_include_directories(lumen_core_plain PUBLIC src)
  target_link_libraries(lumen_core_plain PUBLIC lumen_plain_options)
else()
  add_library(lumen_core_plain ALIAS lumen_core)
endif()

# The controller: tray icon and settings.
add_executable(lumen-glass WIN32
  src/controller/main.cpp
  src/controller/explorer_link.cpp
  src/controller/file_explorer_glass.cpp
  src/controller/settings_store.cpp
  src/controller/settings_window.cpp
  src/controller/startup_entry.cpp
  src/controller/tray_icon.cpp
  src/controller/unload.cpp
  src/controller/dwm_host_link.cpp
  src/win/scheduled_task.cpp
  res/lumen-glass.rc
  res/lumen-glass.manifest)
target_include_directories(lumen-glass PRIVATE res ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(lumen-glass PRIVATE lumen_core comctl32 dwmapi ole32 oleaut32 shell32 taskschd uxtheme)

# The Explorer module, loaded into explorer.exe to make the taskbar see-through.
# It uses C++/WinRT, which ships with the Windows SDK.
add_library(lumen-explorer SHARED
  src/explorer/module.cpp
  src/explorer/lumen-explorer.def)
target_compile_options(lumen-explorer PRIVATE /bigobj)
target_link_libraries(lumen-explorer PRIVATE lumen_core_plain windowsapp dxguid)
# The controller loads it from its own folder.
add_dependencies(lumen-glass lumen-explorer)

# The DWM renderer (docs/DWM.md): a module loaded into dwm.exe, and the
# elevated host that loads it. Not part of the app or its package yet.
# The lens kernel is HLSL, compiled by the Windows SDK's fxc into a header the
# module carries.
cmake_host_system_information(RESULT lumen_kits_root QUERY WINDOWS_REGISTRY
  "HKLM/SOFTWARE/Microsoft/Windows Kits/Installed Roots" VALUE KitsRoot10)
find_program(LUMEN_FXC fxc REQUIRED HINTS
  "${lumen_kits_root}bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
  "$ENV{WindowsSdkVerBinPath}/x64")
set(lumen_lens_header ${CMAKE_CURRENT_BINARY_DIR}/generated/lens_kernel.h)
add_custom_command(
  OUTPUT ${lumen_lens_header}
  COMMAND ${LUMEN_FXC} /nologo /T lib_4_0 /Vn kLensLibrary /Fh ${lumen_lens_header}
          ${CMAKE_CURRENT_SOURCE_DIR}/src/dwm/shaders/lens_kernel.hlsl
  DEPENDS src/dwm/shaders/lens_kernel.hlsl
  COMMENT "Compiling the lens kernel"
  VERBATIM)
add_library(lumen-dwm SHARED
  src/dwm/module.cpp
  src/dwm/probe_stubs.asm
  src/dwm/lumen-dwm.def
  ${lumen_lens_header})
target_include_directories(lumen-dwm PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(lumen-dwm PRIVATE lumen_core_plain)
add_executable(lumen-dwm-host WIN32
  src/controller/settings_store.cpp
  src/dwm/host.cpp
  src/dwm/injector.cpp
  src/dwm/lens_setup.cpp
  src/dwm/symbols.cpp
  src/win/scheduled_task.cpp)
target_include_directories(lumen-dwm-host PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(lumen-dwm-host PRIVATE lumen_core shell32 ole32 oleaut32 shcore dbghelp winhttp taskschd)
add_dependencies(lumen-dwm-host lumen-dwm)

set(lumen_executables lumen-glass lumen-dwm-host)

if(LUMEN_BUILD_TESTS)
  enable_testing()

  add_executable(lumen_unit_tests
    tests/unit/test_main.cpp
    tests/unit/crash_guard_tests.cpp
    tests/unit/geometry_tests.cpp
    tests/unit/glass_look_tests.cpp
    tests/unit/host_task_tests.cpp
    tests/unit/kernel_sigma_tests.cpp
    tests/unit/lens_plan_tests.cpp
    tests/unit/options_tests.cpp
    tests/unit/pe_identity_tests.cpp
    tests/unit/refraction_tests.cpp
    tests/unit/settings_tests.cpp
    tests/unit/startup_tests.cpp
    tests/unit/surface_targets_tests.cpp
    tests/unit/text_tests.cpp)
  target_link_libraries(lumen_unit_tests PRIVATE lumen_core shell32)
  add_test(NAME unit COMMAND lumen_unit_tests)
  set_tests_properties(unit PROPERTIES LABELS unit TIMEOUT 120)

  add_executable(lumen_soak tests/soak/soak_main.cpp)
  target_link_libraries(lumen_soak PRIVATE lumen_core)
  # The 25 MB ceiling is the project's target. AddressSanitizer reserves far
  # more memory for itself, so that build only checks for growth.
  if(LUMEN_ASAN)
    set(soak_limits --max-private-mb 2048 --max-growth-kb 2048)
  else()
    set(soak_limits --max-private-mb 25 --max-growth-kb 64)
  endif()
  add_test(NAME soak COMMAND lumen_soak $<TARGET_FILE:lumen-glass> ${soak_limits})
  set_tests_properties(soak PROPERTIES LABELS soak TIMEOUT 600)
  if(LUMEN_ASAN)
    # The sanitizer keeps freed memory in a quarantine (256 MB by default) to
    # catch use-after-free, which looks like growth. A small quarantine still
    # catches recent misuse and lets memory level off. Leak checks proper run
    # in the Release and Debug builds. The controller has no console, so its
    # reports go to files: build/asan-logs/asan.<pid>. The path is relative to
    # the build folder (where ctest runs tests) because ':' separates options.
    file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/asan-logs)
    set_tests_properties(unit soak PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR} ENVIRONMENT
      "ASAN_OPTIONS=quarantine_size_mb=4:log_path=asan-logs/asan")
  endif()

  # Live test of the Explorer module. It changes the real taskbar, so it is not
  # part of ctest or CI: run it by hand (see docs/TESTING.md).
  add_executable(lumen_explorer_live tests/live/explorer_live.cpp src/controller/explorer_link.cpp)
  target_link_libraries(lumen_explorer_live PRIVATE lumen_core wtsapi32)
  add_dependencies(lumen_explorer_live lumen-explorer)

  # Live test of the DWM host and module. It restarts DWM: run it by hand,
  # elevated (see docs/TESTING.md).
  add_executable(lumen_dwm_live tests/live/dwm_live.cpp src/dwm/injector.cpp)
  target_link_libraries(lumen_dwm_live PRIVATE lumen_core shell32 ole32)
  add_dependencies(lumen_dwm_live lumen-dwm-host)

  # The probe: a development tool that counts calls inside DWM (docs/DWM.md).
  add_executable(lumen_dwm_probe tests/live/dwm_probe.cpp src/dwm/injector.cpp src/dwm/lens_setup.cpp src/dwm/symbols.cpp)
  target_link_libraries(lumen_dwm_probe PRIVATE lumen_core shell32 ole32 dbghelp winhttp)
  add_dependencies(lumen_dwm_probe lumen-dwm)

  # The lens trial: turns the lens on in DWM and takes screenshots (docs/DWM.md).
  add_executable(lumen_dwm_lens tests/live/dwm_lens.cpp src/dwm/injector.cpp src/dwm/lens_setup.cpp src/dwm/symbols.cpp)
  target_link_libraries(lumen_dwm_lens PRIVATE lumen_core shell32 ole32 dbghelp winhttp pdh)
  add_dependencies(lumen_dwm_lens lumen-dwm)

  # Opens the shell's surfaces one by one and records their windows and blur
  # kernels (see docs/SURFACES.md). A development tool, not shipped.
  add_executable(lumen_dwm_survey tests/live/dwm_survey.cpp src/dwm/injector.cpp src/dwm/lens_setup.cpp src/dwm/symbols.cpp)
  target_link_libraries(lumen_dwm_survey PRIVATE lumen_core shell32 ole32 dbghelp winhttp psapi)
  add_dependencies(lumen_dwm_survey lumen-dwm)

  # Draws the refraction recipe over a picture, to judge and tune the lens
  # (see docs/DWM.md). A development tool, not shipped.
  add_executable(lumen_refraction_preview tools/refraction_preview.cpp)
  target_link_libraries(lumen_refraction_preview PRIVATE lumen_core windowscodecs ole32)

  list(APPEND lumen_executables lumen_unit_tests lumen_soak lumen_explorer_live lumen_dwm_live lumen_dwm_probe lumen_dwm_lens lumen_dwm_survey lumen_refraction_preview)
endif()

if(LUMEN_ASAN)
  # The sanitizer runtime DLL sits next to cl.exe; copy it beside the programs.
  get_filename_component(compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  set(asan_dll "${compiler_dir}/clang_rt.asan_dynamic-x86_64.dll")
  if(NOT EXISTS "${asan_dll}")
    message(FATAL_ERROR "AddressSanitizer runtime not found at ${asan_dll}")
  endif()
  foreach(target IN LISTS lumen_executables)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${asan_dll}" "$<TARGET_FILE_DIR:${target}>")
  endforeach()
endif()
