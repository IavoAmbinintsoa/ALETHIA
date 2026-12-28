#include "alethia/core/version.hpp"

#include <CLI/CLI.hpp>

#include <iostream>

int main(int argc, char** argv) {
    CLI::App app{"Alethia — PDF search engine (TF-IDF + query-personalized PageRank)"};
    app.set_version_flag("--version", std::string(alethia::core::version()));

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        const int code = app.exit(e);
        return code == 0 ? 0 : 2;
    }

    if (argc == 1) {
        std::cout << app.help();
    }
    return 0;
}
