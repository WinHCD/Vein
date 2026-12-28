find_package(Qt6 REQUIRED COMPONENTS Test)

set(VEIN_TESTS tst_formats tst_model tst_protocols tst_perf)

foreach(test_name ${VEIN_TESTS})
    qt_add_executable(${test_name} ${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE vein_core Qt6::Test)
    target_compile_definitions(${test_name} PRIVATE
        TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 300
    )
endforeach()
