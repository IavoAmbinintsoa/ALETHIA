find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(POPPLER_CPP REQUIRED IMPORTED_TARGET poppler-cpp)

add_library(alethia_adapters STATIC
    src/file_snapshot_manager.cpp
    src/mmap_index_store.cpp
    src/poppler_pdf_extractor.cpp
    src/sqlite_catalog.cpp
)

add_library(alethia::adapters ALIAS alethia_adapters)

target_include_directories(alethia_adapters
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(alethia_adapters
    PUBLIC
        alethia::services
    PRIVATE
        alethia_compile_options
        unofficial::sqlite3::sqlite3
        PkgConfig::POPPLER_CPP
)
