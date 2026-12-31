# Desktop build with the Arduino-Emulator:
#
#  cmake -S . -B build
#  cmake --build build -j4
#  ctest --test-dir build --output-on-failure

cmake_minimum_required(VERSION 3.14)

project(TinyPDF
  VERSION 0.1.0
  DESCRIPTION "Header-only PDF generation and rendering for Arduino"
  LANGUAGES C CXX)

# The emulator calls project() as well, so keep our own copy
set(TINYPDF_VERSION ${PROJECT_VERSION})

include(GNUInstallDirs)
include(FetchContent)
include(CMakePackageConfigHelpers)

# ---- header-only target
add_library(TinyPDF INTERFACE)
add_library(TinyPDF::TinyPDF ALIAS TinyPDF)
target_include_directories(TinyPDF INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(TinyPDF INTERFACE cxx_std_11)

# ---- options
set(_tinypdf_top_level OFF)
if(CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
  set(_tinypdf_top_level ON)
endif()
option(TINYPDF_BUILD_TESTS "Build the tests" ${_tinypdf_top_level})
option(TINYPDF_BUILD_EXAMPLES "Build the example sketches for the desktop" ${_tinypdf_top_level})
option(TINYPDF_TEST_INTEGRATIONS "Test with TinyGPU, TinyJPEG and TinyFonts" ON)
option(TINYPDF_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(TINYPDF_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1)
  add_link_options(-fsanitize=address,undefined)
endif()

# ---- Arduino-Emulator: the Arduino API on the desktop. Use a local copy with
# -DFETCHCONTENT_SOURCE_DIR_ARDUINO_EMULATOR=/path/to/Arduino-Emulator
if((TINYPDF_BUILD_TESTS OR TINYPDF_BUILD_EXAMPLES) AND NOT TARGET arduino_emulator)
  set(USE_HTTPS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(arduino_emulator
    GIT_REPOSITORY https://github.com/pschatzmann/Arduino-Emulator.git
    GIT_TAG main)
  FetchContent_GetProperties(arduino_emulator)
  if(NOT arduino_emulator_POPULATED)
    FetchContent_Populate(arduino_emulator)
    # EXCLUDE_FROM_ALL: do not install the emulator
    add_subdirectory(${arduino_emulator_SOURCE_DIR} ${arduino_emulator_BINARY_DIR} EXCLUDE_FROM_ALL)
  endif()
endif()

# ---- Optional libraries for the renderer: only needed for the tests
if(TINYPDF_BUILD_TESTS AND TINYPDF_TEST_INTEGRATIONS)
  FetchContent_Declare(TinyGPU
    GIT_REPOSITORY https://github.com/pschatzmann/TinyGPU.git
    GIT_TAG main)
  FetchContent_Declare(TinyJPEG
    GIT_REPOSITORY https://github.com/pschatzmann/TinyJPEG.git
    GIT_TAG main)
  FetchContent_Declare(TinyFonts
    GIT_REPOSITORY https://github.com/pschatzmann/TinyFonts.git
    GIT_TAG main)
  foreach(library tinygpu tinyjpeg tinyfonts)
    FetchContent_GetProperties(${library})
    if(NOT ${library}_POPULATED)
      FetchContent_Populate(${library})
      add_subdirectory(${${library}_SOURCE_DIR} ${${library}_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
  endforeach()
endif()

if(TINYPDF_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
if(TINYPDF_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# ---- installation
install(TARGETS TinyPDF EXPORT TinyPDFTargets)
install(DIRECTORY src/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING PATTERN "*.h")
install(EXPORT TinyPDFTargets
        NAMESPACE TinyPDF::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/TinyPDF)
configure_package_config_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/cmake/TinyPDFConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/TinyPDFConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/TinyPDF)
write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/TinyPDFConfigVersion.cmake
  VERSION ${TINYPDF_VERSION}
  COMPATIBILITY SameMajorVersion)
install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/TinyPDFConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/TinyPDFConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/TinyPDF)
