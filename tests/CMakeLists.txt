find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

add_executable(alethia_unit_tests
    unit/core_tests.cpp
    unit/smoke_test.cpp
)

target_link_libraries(alethia_unit_tests
    PRIVATE
        alethia_compile_options
        alethia::core
        alethia::services
        alethia::adapters
        GTest::gtest_main
)

add_executable(alethia_integration_tests
    integration/adapters_services_tests.cpp
    integration/cli_tests.cpp
)

target_compile_definitions(alethia_integration_tests
    PRIVATE
        ALETHIA_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        ALETHIA_BIN_PATH="$<TARGET_FILE:alethia>"
)

add_dependencies(alethia_integration_tests alethia)

target_link_libraries(alethia_integration_tests
    PRIVATE
        alethia_compile_options
        alethia::core
        alethia::services
        alethia::adapters
        GTest::gtest_main
)

gtest_discover_tests(alethia_unit_tests)
gtest_discover_tests(alethia_integration_tests)
