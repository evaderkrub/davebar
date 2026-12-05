cmake_minimum_required(VERSION 3.24)
cmake_policy(SET CMP0091 NEW)
# Renaming the app: change the project name and APP_DISPLAY_NAME here; every
# window title, log line and staged folder follows from these two values.
project(davebar VERSION 0.1.0 LANGUAGES C CXX)
set(APP_DISPLAY_NAME "DaveBar")
# Where the source lives; the About box links to it.
set(APP_HOMEPAGE "https://github.com/evaderkrub/davebar")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static CRT: the staged folder must run on a machine with no redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "Use an out-of-source build directory (see README.md)")
endif()

include(FetchContent)
include(CTest)
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
# Pinned to exact commits (SDL 3.2.28, Dear ImGui 1.92.x docking, matching test
# engine) that are known to build together; a moving branch would let an
# upstream change break a build nobody touched.
FetchContent_Declare(SDL3 URL https://github.com/libsdl-org/SDL/archive/7f3ae3d57459e59943a4ecfefc8f6277ec6bf540.tar.gz DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  PATCH_COMMAND "${CMAKE_COMMAND}" "-DSDL_SOURCE=<SOURCE_DIR>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/patch_sdl_clipboard.cmake")
FetchContent_Declare(imgui URL https://github.com/ocornut/imgui/archive/9acdfbf46810c0c74ab281ce04122c4149ae8bd1.tar.gz DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(SDL3 imgui)

# One generated header carries the names to C++ and the resource compiler alike.
configure_file(src/app_info.h.in "${CMAKE_BINARY_DIR}/generated/app_info.h" @ONLY)

function(app_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  target_include_directories(${target} PRIVATE "${CMAKE_BINARY_DIR}/generated")
endfunction()

if(NOT WIN32)
  message(FATAL_ERROR "DaveBar docks to the Windows desktop; only the Windows host is implemented (src/platform/*_windows.cpp, gpu_d3d11.cpp).")
endif()

# Application state has no window or ImGui dependency, so console tests link it alone.
add_library(app_core STATIC src/app/state.cpp)
target_include_directories(app_core PUBLIC src)
app_warnings(app_core)

# Icons, launching and the installed-app list: Windows shell only, no SDL and
# no ImGui, so it too has a console test of its own.
add_library(app_shell STATIC src/platform/shell_windows.cpp)
target_include_directories(app_shell PUBLIC src)
target_link_libraries(app_shell PUBLIC shell32 ole32 uuid user32 gdi32 advapi32 dwmapi propsys)
app_warnings(app_shell)

# The Direct3D 11 renderer backend rather than SDL's 2D renderer: menus,
# tooltips and the settings window must open outside the bar's own thin
# window, and Dear ImGui's multi-viewport support needs a backend that can
# create a swap chain per window.
set(IMGUI_SOURCES ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
  ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp)
# Built twice: once plain for the app, once with the test-engine hooks for the
# UI test binary, so the shipped executable carries no test code.
function(make_imgui target)
  add_library(${target} STATIC ${IMGUI_SOURCES})
  target_include_directories(${target} PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
  target_link_libraries(${target} PUBLIC SDL3::SDL3-static d3d11 d3dcompiler dxgi)
endfunction()
make_imgui(app_imgui)

set(DESKTOP_SOURCES src/main.cpp
  src/platform/desktop.cpp src/platform/host_windows.cpp src/platform/gpu_d3d11.cpp
  src/ui/workspace.cpp src/ui/bar.cpp src/ui/settings.cpp src/ui/dialogs.cpp
  src/ui/widgets.cpp src/ui/icons.cpp src/ui/theme.cpp)
set(HOST_LIBRARIES app_shell dwmapi comctl32)

set(STAGE_DIR "${CMAKE_BINARY_DIR}/portable/${PROJECT_NAME}")
add_executable(${PROJECT_NAME} WIN32 ${DESKTOP_SOURCES} src/platform/app.rc)
target_link_libraries(${PROJECT_NAME} PRIVATE app_core app_imgui ${HOST_LIBRARIES})
target_include_directories(${PROJECT_NAME} PRIVATE assets/icons)
app_warnings(${PROJECT_NAME})
# Everything the app needs at runtime is staged into this one folder.
set_target_properties(${PROJECT_NAME} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${STAGE_DIR}")
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets/fonts" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets/fonts"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets/licenses" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets/licenses"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/README.md" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/README.md")

if(BUILD_TESTING)
  add_executable(model_tests tests/model_tests.cpp)
  target_link_libraries(model_tests PRIVATE app_core)
  app_warnings(model_tests)
  add_test(NAME model COMMAND model_tests)

  # The shell layer against the real Windows shell: icons come back as
  # pixels, a shortcut resolves, the installed-app list is not empty.
  add_executable(shell_tests tests/shell_tests.cpp)
  target_link_libraries(shell_tests PRIVATE app_shell)
  app_warnings(shell_tests)
  add_test(NAME shell COMMAND shell_tests)
  set_tests_properties(shell PROPERTIES TIMEOUT 60)

  # The staged app must start and render from its own folder.
  add_test(NAME smoke COMMAND ${PROJECT_NAME} --smoke)
  set_tests_properties(smoke PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")

  FetchContent_Declare(imgui_test_engine URL https://github.com/ocornut/imgui_test_engine/archive/fdc1cb0930fa9bc2bef1d884bf2c10b570d29170.tar.gz DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(imgui_test_engine)
  make_imgui(app_imgui_testing)
  target_compile_definitions(app_imgui_testing PUBLIC IMGUI_ENABLE_TEST_ENGINE IMGUI_TEST_ENGINE_ENABLE_COROUTINE_STDTHREAD_IMPL=1 IMGUI_TEST_ENGINE_ENABLE_CAPTURE=0)
  file(GLOB ENGINE_SOURCES CONFIGURE_DEPENDS "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/*.cpp")
  add_library(app_test_engine STATIC ${ENGINE_SOURCES})
  target_include_directories(app_test_engine PUBLIC ${imgui_test_engine_SOURCE_DIR})
  target_link_libraries(app_test_engine PUBLIC app_imgui_testing)
  target_compile_definitions(app_test_engine PRIVATE _CRT_SECURE_NO_WARNINGS)

  # The end-to-end binary is the real application with the test engine linked in.
  add_executable(ui_tests ${DESKTOP_SOURCES} tests/ui_tests.cpp)
  target_compile_definitions(ui_tests PRIVATE APP_TESTING SDL_MAIN_HANDLED)
  target_include_directories(ui_tests PRIVATE assets/icons)
  target_link_libraries(ui_tests PRIVATE app_core app_test_engine ${HOST_LIBRARIES})
  app_warnings(ui_tests)
  set_target_properties(ui_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
  add_custom_command(TARGET ui_tests POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets/fonts" "$<TARGET_FILE_DIR:ui_tests>/assets/fonts")
  add_test(NAME ui_end_to_end COMMAND ui_tests)
  # Run from a directory other than the executable's so asset lookup is
  # proven independent of the working directory.
  set_tests_properties(ui_end_to_end PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
