cmake_minimum_required(VERSION 3.25)
project(Notepad4Sidebar VERSION 0.1.0 LANGUAGES C CXX RC)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
  message(FATAL_ERROR "Use the Visual Studio 2022 x64 preset.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN WINVER=0x0A00 _WIN32_WINNT=0x0A00)
add_compile_options(/utf-8 "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/EHsc>")

add_library(md4c STATIC third_party/md4c/md4c.c third_party/md4c/entity.c)
target_compile_options(md4c PRIVATE /W3)
target_include_directories(md4c INTERFACE third_party/md4c)
target_compile_definitions(md4c PRIVATE MD4C_USE_UTF16)
add_library(markdown_render STATIC src/markdown.cpp src/mermaid_picture.cpp third_party/tinta/mermaid.cpp)
target_include_directories(markdown_render PUBLIC src)
target_include_directories(markdown_render PRIVATE third_party/tinta)
target_compile_definitions(markdown_render PRIVATE MD4C_USE_UTF16)
target_link_libraries(markdown_render PRIVATE md4c icu gdiplus)

add_executable(Notepad4Sidebar WIN32 src/sidebar.cpp src/group.cpp src/settings.cpp src/startup.cpp
               src/win32_backend.cpp src/preview.cpp src/link_target.cpp src/tab_list.cpp src/tab_labels.cpp
               src/sidebar.rc src/sidebar.manifest)
target_link_libraries(Notepad4Sidebar PRIVATE markdown_render advapi32 comctl32 comdlg32 d2d1 dwrite dwmapi ole32 oleaut32 shell32 shcore)

include(CTest)
if(BUILD_TESTING)
  add_executable(model_tests tests/unit/model_tests.cpp)
  target_include_directories(model_tests PRIVATE src)
  add_test(NAME model COMMAND model_tests)

  add_executable(tab_labels_tests tests/unit/tab_labels_tests.cpp src/tab_labels.cpp)
  target_include_directories(tab_labels_tests PRIVATE src)
  add_test(NAME tab_labels COMMAND tab_labels_tests)

  add_executable(markdown_tests tests/unit/markdown_tests.cpp)
  target_include_directories(markdown_tests PRIVATE third_party/tinta)
  target_link_libraries(markdown_tests PRIVATE markdown_render)
  add_test(NAME markdown_render COMMAND markdown_tests)

  add_executable(startup_tests tests/windows/startup_tests.cpp src/startup.cpp)
  target_include_directories(startup_tests PRIVATE src)
  target_link_libraries(startup_tests PRIVATE shell32 ole32)
  add_test(NAME startup_shortcut COMMAND startup_tests)

  add_executable(link_target_tests tests/windows/link_target_tests.cpp src/link_target.cpp)
  target_include_directories(link_target_tests PRIVATE src)
  target_link_libraries(link_target_tests PRIVATE shell32 ole32)
  add_test(NAME markdown_link_target COMMAND link_target_tests)

  add_executable(WindowTestHost WIN32 tests/windows/host.cpp)
  add_executable(win32_tests tests/windows/backend_tests.cpp src/win32_backend.cpp)
  target_include_directories(win32_tests PRIVATE src)
  target_link_libraries(win32_tests PRIVATE markdown_render dwmapi advapi32 shcore)
  add_test(NAME win32_backend COMMAND win32_tests "$<TARGET_FILE:WindowTestHost>")
  set_tests_properties(win32_backend PROPERTIES LABELS interactive RUN_SERIAL TRUE TIMEOUT 25)

  add_executable(notepad_tests tests/windows/notepad_tests.cpp tests/windows/desktop_checks.cpp tests/windows/clip.cpp
                 src/win32_backend.cpp src/preview.cpp src/link_target.cpp)
  target_include_directories(notepad_tests PRIVATE src)
  target_link_libraries(notepad_tests PRIVATE markdown_render dwmapi advapi32 shcore oleacc oleaut32 ole32 psapi vfw32 shell32 ws2_32)
endif()
