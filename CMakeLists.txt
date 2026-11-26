cmake_minimum_required(VERSION 3.25)
project(Notepad4Sidebar VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
  message(FATAL_ERROR "Use the Visual Studio 2022 x64 preset.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN WINVER=0x0A00 _WIN32_WINNT=0x0A00)
add_compile_options(/W4 /permissive- /utf-8 /EHsc)

add_executable(Notepad4Sidebar WIN32 src/sidebar.cpp src/group.cpp src/settings.cpp
               src/win32_backend.cpp src/sidebar.manifest)
target_link_libraries(Notepad4Sidebar PRIVATE advapi32 comctl32 comdlg32 dwmapi ole32 shell32 shcore)

include(CTest)
if(BUILD_TESTING)
  add_executable(model_tests tests/unit/model_tests.cpp)
  target_include_directories(model_tests PRIVATE src)
  add_test(NAME model COMMAND model_tests)

  add_executable(WindowTestHost WIN32 tests/windows/host.cpp)
  add_executable(win32_tests tests/windows/backend_tests.cpp src/win32_backend.cpp)
  target_include_directories(win32_tests PRIVATE src)
  target_link_libraries(win32_tests PRIVATE dwmapi advapi32 shcore)
  add_test(NAME win32_backend COMMAND win32_tests "$<TARGET_FILE:WindowTestHost>")
  set_tests_properties(win32_backend PROPERTIES LABELS interactive RUN_SERIAL TRUE TIMEOUT 25)

  add_executable(notepad_tests tests/windows/notepad_tests.cpp tests/windows/clip.cpp src/win32_backend.cpp)
  target_include_directories(notepad_tests PRIVATE src)
  target_link_libraries(notepad_tests PRIVATE dwmapi advapi32 shcore oleacc oleaut32 ole32 psapi vfw32)
endif()
