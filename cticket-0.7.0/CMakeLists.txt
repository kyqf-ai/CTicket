cmake_minimum_required(VERSION 3.15)
project(cticket VERSION 0.7.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(MSVC)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
  add_compile_options(/utf-8)   # 源码是无 BOM 的 UTF-8；测试与示例同样需要
endif()

# ---- 选项 ----
if(DEFINED BUILD_SHARED_LIBS)
  set(CTICKET_BUILD_SHARED_DEFAULT ${BUILD_SHARED_LIBS})
else()
  set(CTICKET_BUILD_SHARED_DEFAULT OFF)
endif()
option(CTICKET_BUILD_SHARED      "Build cticket as a shared library (STATIC otherwise)" ${CTICKET_BUILD_SHARED_DEFAULT})
option(CTICKET_OMIT_WIN32        "Build only the portable C core (no Win32 printing/preview)" OFF)
option(CTICKET_USE_AMALGAMATION  "Build from dist/cticket.c instead of src/*.c" OFF)
option(CTICKET_BUILD_TESTS       "Build tests" ON)
option(CTICKET_BUILD_EXAMPLES    "Build examples" ON)
option(CTICKET_BUILD_TOOLS       "Build ctkt_tool" ON)
option(CTICKET_INSTALL           "Add install/export rules" ON)

if(NOT WIN32)
  set(CTICKET_OMIT_WIN32 ON)
endif()

# ---- 源文件（显式列出，保证 dist/ 与 src/ 一致） ----
set(TK_CORE_SOURCES
  src/tk_util.c
  src/tk_text.c
  src/tk_fields.c
  src/tk_displaylist.c
  src/tk_profile.c
  src/tk_template.c
  src/tk_report.c
  src/tk_raster.c
  src/tk_io.c
  src/tk_layout.c
  src/tk_frf.c
  src/tk_editor.c
)
set(TK_WIN_SOURCES
  src/tk_win_common.c
  src/tk_win_font.c
  src/tk_win_print.c
  src/tk_win_preview.c
)
set(TK_SOURCES ${TK_CORE_SOURCES})
if(NOT CTICKET_OMIT_WIN32)
  list(APPEND TK_SOURCES ${TK_WIN_SOURCES})
endif()

if(CTICKET_USE_AMALGAMATION)
  set(CTICKET_LIBRARY_SOURCES dist/cticket.c)
else()
  set(CTICKET_LIBRARY_SOURCES ${TK_SOURCES})
endif()

# ---- 库目标 ----
if(CTICKET_BUILD_SHARED)
  add_library(cticket SHARED ${CTICKET_LIBRARY_SOURCES})
else()
  add_library(cticket STATIC ${CTICKET_LIBRARY_SOURCES})
endif()
add_library(cticket::cticket ALIAS cticket)

target_include_directories(cticket
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
if(CTICKET_USE_AMALGAMATION)
  target_include_directories(cticket PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/dist)
endif()

set_target_properties(cticket PROPERTIES
  OUTPUT_NAME cticket
  EXPORT_NAME cticket
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
)

if(CTICKET_OMIT_WIN32)
  target_compile_definitions(cticket PUBLIC CTICKET_OMIT_WIN32)
else()
  target_link_libraries(cticket PUBLIC gdi32 user32 comdlg32 winspool)
endif()

if(CTICKET_BUILD_SHARED AND WIN32)
  target_compile_definitions(cticket PRIVATE CTICKET_DLL_BUILD)
  target_compile_definitions(cticket INTERFACE CTICKET_DLL)
endif()

if(MSVC)
  target_compile_options(cticket PRIVATE /W4 /utf-8)
else()
  target_compile_options(cticket PRIVATE -Wall -Wextra -pedantic)
endif()

# 单文件发布形态：有 python3 时重新生成，保证 dist/ 与 src/ 同步。
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  add_custom_target(cticket_amalgamation
    COMMAND ${Python3_EXECUTABLE} tools/amalgamate.py
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Regenerating dist/cticket.{h,c}"
    VERBATIM
  )
  add_dependencies(cticket cticket_amalgamation)
endif()

# ---- 示例 / 工具 ----
if(CTICKET_BUILD_EXAMPLES)
  add_executable(sample_invoice examples/sample_invoice.c)
  add_executable(render_pbm examples/render_pbm.c)
  foreach(E sample_invoice render_pbm)
    target_include_directories(${E} PRIVATE examples)
    target_link_libraries(${E} PRIVATE cticket::cticket)
    if(MSVC)
      target_compile_options(${E} PRIVATE /W4 /utf-8)
    endif()
  endforeach()
  if(NOT CTICKET_OMIT_WIN32)
    add_executable(cticket_print examples/print_invoice.c)
    add_executable(cticket_preview examples/preview_demo.c)
    add_executable(cticket_live examples/live_preview.c)
    add_executable(cticket_editor examples/editor_win.c)
    foreach(E cticket_print cticket_preview cticket_live cticket_editor)
      target_include_directories(${E} PRIVATE examples tools)
      target_link_libraries(${E} PRIVATE cticket::cticket)
      if(MSVC)
        target_compile_options(${E} PRIVATE /W4 /utf-8)
      endif()
    endforeach()
  endif()
endif()

if(CTICKET_BUILD_TOOLS)
  add_executable(ctkt_tool tools/ctkt_tool.c)
  target_include_directories(ctkt_tool PRIVATE tools)
  target_link_libraries(ctkt_tool PRIVATE cticket::cticket)
  if(MSVC)
    target_compile_options(ctkt_tool PRIVATE /W4 /utf-8)
  endif()
endif()

# ---- 测试 ----
if(CTICKET_BUILD_TESTS)
  enable_testing()
  # 部分测试调用 tkI_ 内部函数，DLL 不导出它们：Windows 动态库构建时改链一个静态副本
  set(CTICKET_INTERNAL_TEST_LIB cticket::cticket)
  if(CTICKET_BUILD_SHARED AND WIN32)
    add_library(cticket_internal STATIC ${CTICKET_LIBRARY_SOURCES})
    target_include_directories(cticket_internal PUBLIC include PRIVATE src dist)
    if(CTICKET_OMIT_WIN32)
      target_compile_definitions(cticket_internal PUBLIC CTICKET_OMIT_WIN32)
    else()
      target_link_libraries(cticket_internal PUBLIC gdi32 user32 comdlg32 winspool)
    endif()
    set(CTICKET_INTERNAL_TEST_LIB cticket_internal)
  endif()
  foreach(T core layout io path raster profile skeleton script fuzz hit live frf editor report regress)
    add_executable(test_${T} tests/test_${T}.c)
    target_include_directories(test_${T} PRIVATE src tests tools)
    if(T MATCHES "^(core|path|raster)$")
      target_link_libraries(test_${T} PRIVATE ${CTICKET_INTERNAL_TEST_LIB})
    else()
      target_link_libraries(test_${T} PRIVATE cticket::cticket)
    endif()
    add_test(NAME ${T} COMMAND test_${T})
  endforeach()

  # 单文件发布形态：只编译 dist/cticket.c + dist/cticket.h，不链接库目标。
  # 故障注入回归：自带源文件，不链接库
  add_executable(test_robust tests/test_robust.c)
  target_include_directories(test_robust PRIVATE include src tests)
  target_compile_definitions(test_robust PRIVATE CTICKET_OMIT_WIN32)
  add_test(NAME robust COMMAND test_robust)

  add_executable(test_dist tests/test_dist.c dist/cticket.c)
  target_include_directories(test_dist PRIVATE dist)
  if(CTICKET_OMIT_WIN32)
    target_compile_definitions(test_dist PRIVATE CTICKET_OMIT_WIN32)
  else()
    target_link_libraries(test_dist PRIVATE gdi32 user32 comdlg32 winspool)
  endif()
  if(Python3_FOUND)
    add_dependencies(test_dist cticket_amalgamation)
  endif()
  add_test(NAME dist COMMAND test_dist)
  if(Python3_FOUND)
    # 接口一致性：头文件声明/实现一一对应、命名与返回类型约定、分区编号、dist 头同步
    add_test(NAME api COMMAND ${Python3_EXECUTABLE} tools/check_api.py
             WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  # CLI 端到端测试需要 ctkt_tool 与夹具导出器。
  if(CTICKET_BUILD_TOOLS AND UNIX)   # test_cli.sh 是 POSIX 脚本
    add_executable(frf_dump tests/frf_dump.c)
    target_include_directories(frf_dump PRIVATE tests)
    add_test(NAME cli
      COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.sh
              $<TARGET_FILE:ctkt_tool> $<TARGET_FILE:frf_dump>)
  endif()

  # Win32 层对“模拟 GDI”的测试：仅在非 Windows 上（用 tools/winshim 的声明垫片代替 windows.h）
  if(NOT WIN32)
    add_library(cticket_winmock STATIC ${TK_CORE_SOURCES} ${TK_WIN_SOURCES} tests/winmock/mock_win.c)
    target_include_directories(cticket_winmock PUBLIC include tests/winmock tools/winshim PRIVATE src)
    add_executable(test_win tests/test_win.c)
    target_include_directories(test_win PRIVATE src tests)
    target_link_libraries(test_win PRIVATE cticket_winmock)
    add_test(NAME win_mock COMMAND test_win)
  endif()
endif()

# ---- 安装 / 导出 ----
if(CTICKET_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)

  install(TARGETS cticket
    EXPORT cticketTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  )
  install(FILES include/cticket.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES dist/cticket.h dist/cticket.c
          DESTINATION ${CMAKE_INSTALL_DATADIR}/cticket/amalgamation)
  install(FILES LICENSE README.md CHANGELOG.md
          DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/cticket)

  install(EXPORT cticketTargets
    FILE cticketTargets.cmake
    NAMESPACE cticket::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/cticket
  )
  configure_package_config_file(
    cmake/cticketConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/cticketConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/cticket
  )
  write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/cticketConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
  )
  install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/cticketConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/cticketConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/cticket
  )

  configure_file(cmake/cticket.pc.in ${CMAKE_CURRENT_BINARY_DIR}/cticket.pc @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/cticket.pc
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()
