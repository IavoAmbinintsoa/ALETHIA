add_library(alethia_services STATIC
    src/eval_service.cpp
    src/index_service.cpp
    src/search_service.cpp
)

add_library(alethia::services ALIAS alethia_services)

target_include_directories(alethia_services
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(alethia_services
    PUBLIC
        alethia::core
    PRIVATE
        alethia_compile_options
)
