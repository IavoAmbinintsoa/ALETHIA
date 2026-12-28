find_path(STEMMER_INCLUDE_DIR libstemmer.h REQUIRED)
find_library(STEMMER_LIBRARY NAMES stemmer libstemmer REQUIRED)

add_library(alethia_core STATIC
    src/document_graph.cpp
    src/inverted_index.cpp
    src/metrics.cpp
    src/pagerank.cpp
    src/ranker.cpp
    src/text_analyzer.cpp
    src/version.cpp
)

add_library(alethia::core ALIAS alethia_core)

target_include_directories(alethia_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE
        ${STEMMER_INCLUDE_DIR}
)

target_link_libraries(alethia_core
    PRIVATE
        alethia_compile_options
        ${STEMMER_LIBRARY}
)
