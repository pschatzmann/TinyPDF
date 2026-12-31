# We want to see only our own warnings
get_target_property(_emulator_dirs arduino_emulator INTERFACE_INCLUDE_DIRECTORIES)

function(tinypdf_executable name source)
  add_executable(${name} ${source})
  target_link_libraries(${name} PRIVATE TinyPDF arduino_emulator)
  target_include_directories(${name} SYSTEM PRIVATE ${_emulator_dirs})
  target_compile_options(${name} PRIVATE -Wall -Wextra)
  target_compile_definitions(${name} PRIVATE
    TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
endfunction()

foreach(test document images)
  tinypdf_executable(test_${test} test_${test}.cpp)
  add_test(NAME ${test} COMMAND test_${test})
  # The same tests with minimal buffers
  tinypdf_executable(test_${test}_small test_${test}.cpp)
  target_compile_definitions(test_${test}_small PRIVATE
    TINYPDF_OUTPUT_BUFFER=1 TINYPDF_LINE_BUFFER=16 TINYPDF_RLE_BUFFER=2
    TINYPDF_READ_BUFFER=16 TINYPDF_TABLE_INCREMENT=1)
  add_test(NAME ${test}-small COMMAND test_${test}_small)
  set_tests_properties(${test} ${test}-small PROPERTIES TIMEOUT 120)
endforeach()

# ---- Renderer
tinypdf_executable(test_render test_render.cpp)
add_test(NAME render COMMAND test_render)
# The same tests with minimal buffers
tinypdf_executable(test_render_small test_render.cpp)
target_compile_definitions(test_render_small PRIVATE
  TINYPDF_MAX_EDGES=24 TINYPDF_READ_BUFFER=16)
add_test(NAME render-small COMMAND test_render_small)
tinypdf_executable(test_render_review test_render_review.cpp)
add_test(NAME render-review COMMAND test_render_review)
tinypdf_executable(test_render_fuzz test_render_fuzz.cpp)
foreach(file cairo truetype type3 cff)
  add_test(NAME render-fuzz-${file} COMMAND test_render_fuzz)
  set_tests_properties(render-fuzz-${file} PROPERTIES TIMEOUT 120
    ENVIRONMENT "SEED=1;PDF_FILE=render-${file}.pdf")
endforeach()
set_tests_properties(render render-small render-review PROPERTIES TIMEOUT 120)

if(TINYPDF_TEST_INTEGRATIONS)
  tinypdf_executable(test_render_gpu test_render_gpu.cpp)
  target_compile_features(test_render_gpu PRIVATE cxx_std_17)
  foreach(library TinyGPU TinyJPEG TinyFonts)
    get_target_property(_dirs ${library} INTERFACE_INCLUDE_DIRECTORIES)
    target_include_directories(test_render_gpu SYSTEM PRIVATE ${_dirs})
  endforeach()
  add_test(NAME render-integrations COMMAND test_render_gpu)
endif()

# ---- The example sketches
if(TINYPDF_BUILD_EXAMPLES)
  add_test(NAME example-ExtractText COMMAND ExtractText)
  set_tests_properties(example-ExtractText PROPERTIES
    PASS_REGULAR_EXPRESSION "with a second line.*page 2.*This is page 2")
  add_test(NAME example-Callbacks COMMAND Callbacks)
  set_tests_properties(example-Callbacks PROPERTIES PASS_REGULAR_EXPRESSION "####")
endif()

# ---- Tests with other PDF software, if it is installed
tinypdf_executable(interop interop.cpp)
find_program(PDFINFO pdfinfo)
find_program(PDFTOTEXT pdftotext)
find_program(PDFIMAGES pdfimages)
find_program(PDFTOPPM pdftoppm)
if(PDFINFO AND PDFTOTEXT AND PDFIMAGES AND PDFTOPPM)
  add_test(NAME interop
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/run_interop.sh $<TARGET_FILE:interop>
            ${CMAKE_CURRENT_SOURCE_DIR}/data ${CMAKE_CURRENT_BINARY_DIR}/interop-files)
  set_tests_properties(interop PROPERTIES TIMEOUT 120)
else()
  message(STATUS "poppler-utils not found: the interoperability test is skipped")
endif()

# The output of the sketches must be a valid document
if(PDFINFO AND TINYPDF_BUILD_EXAMPLES)
  foreach(sketch HelloWorld Report Images)
    add_test(NAME example-${sketch}
      COMMAND sh -c "\"$<TARGET_FILE:${sketch}>\" > ${sketch}.pdf && \"${PDFINFO}\" ${sketch}.pdf")
    set_tests_properties(example-${sketch} PROPERTIES TIMEOUT 30
      FAIL_REGULAR_EXPRESSION "Error")
  endforeach()
endif()
