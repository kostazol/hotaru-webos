# Exercise the exact loader shipped in the app, including its failure paths.
add_executable(core-loader-test loader_test.c "${hotaru}/src/chiaki/core_loader.c")
target_compile_definitions(core-loader-test PRIVATE HOTARU_HAVE_CORE=1)
target_include_directories(core-loader-test PRIVATE "${hotaru}/src")
target_compile_options(core-loader-test PRIVATE -Wall -Wextra -UNDEBUG)
target_link_libraries(core-loader-test PRIVATE ${CMAKE_DL_LIBS})
foreach(fault wrong_abi missing_symbol)
    add_library(${fault} SHARED loader_fixture.c)
    target_compile_definitions(${fault} PRIVATE "${fault}=1")
    target_include_directories(${fault} PRIVATE "${hotaru}/src")
    set_target_properties(${fault} PROPERTIES OUTPUT_NAME hotaru-core LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${fault}")
endforeach()
add_test(NAME core-loader COMMAND core-loader-test
    "$<TARGET_FILE_DIR:wrong_abi>" "$<TARGET_FILE_DIR:missing_symbol>" "$<TARGET_FILE_DIR:hotaru-core>")
