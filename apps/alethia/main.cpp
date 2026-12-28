#include "commands/common.hpp"
#include "alethia/core/version.hpp"

#include <CLI/CLI.hpp>

#include <iostream>
#include <string>

int main(int argc, char** argv) {
    CLI::App app{"Alethia — PDF search engine (TF-IDF + query-personalized PageRank)"};
    app.set_version_flag("--version", std::string(alethia::core::version()));
    app.require_subcommand(1);

    alethia::cli::GlobalContext ctx;
    app.add_option("-d,--index-dir", ctx.index_dir, "Path to Alethia index directory")
        ->default_val(".alethia");
    app.add_flag("--json", ctx.json, "Output results as JSON");

    int exit_code = alethia::cli::kExitOk;
    alethia::cli::register_index_command(app, ctx, exit_code);
    alethia::cli::register_search_command(app, ctx, exit_code);
    alethia::cli::register_status_command(app, ctx, exit_code);
    alethia::cli::register_eval_command(app, ctx, exit_code);

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        const int cli_code = app.exit(e);
        return cli_code == 0 ? alethia::cli::kExitOk : alethia::cli::kExitUsageError;
    }

    return exit_code;
}
