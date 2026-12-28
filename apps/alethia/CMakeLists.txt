find_package(CLI11 CONFIG REQUIRED)

add_executable(alethia
    main.cpp
    commands/eval_cmd.cpp
    commands/index_cmd.cpp
    commands/search_cmd.cpp
    commands/status_cmd.cpp
)

target_link_libraries(alethia
    PRIVATE
        alethia_compile_options
        alethia::core
        alethia::services
        alethia::adapters
        CLI11::CLI11
)
