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

gtest_discover_tests(alethia_unit_tests)
