#include "common.hpp"

#include "alethia/adapters/file_snapshot_manager.hpp"
#include "alethia/adapters/mmap_index_store.hpp"
#include "alethia/adapters/sqlite_catalog.hpp"
#include "alethia/services/search_service.hpp"

#include <exception>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>

namespace alethia::cli {

void register_search_command(CLI::App& app, GlobalContext& ctx, int& exit_code) {
    auto* cmd = app.add_subcommand("search", "Search indexed PDF documents");
    cmd->fallthrough();

    struct Params {
        std::string query;
        std::size_t top_k = 10;
        double alpha = 0.85;
        double lambda = 0.7;
        double eps = 1e-8;
        bool global_pagerank = false;
    };
    auto params = std::make_shared<Params>();

    cmd->add_option("query", params->query, "Search query string")->required();
    cmd->add_option("-n,--top-k", params->top_k, "Maximum number of results to display")
        ->default_str("10");
    cmd->add_option("--alpha", params->alpha, "PageRank damping factor in [0, 1)")
        ->check(CLI::Range(0.0, 0.999999999))
        ->default_str("0.85");
    cmd->add_option("--lambda", params->lambda, "Fusion weight between TF-IDF and PageRank in [0, 1]")
        ->check(CLI::Range(0.0, 1.0))
        ->default_str("0.7");
    cmd->add_option("--eps", params->eps, "PageRank L1 stopping tolerance (> 0)")
        ->check(CLI::PositiveNumber)
        ->default_str("1e-8");
    cmd->add_flag("--global-pagerank", params->global_pagerank, "Use uniform teleportation vector instead of query-personalized v(q)");

    cmd->callback([&ctx, &exit_code, params]() {
        try {
            const adapters::SqliteCatalogRepository catalog;
            const adapters::MmapIndexStore index_store;
            const adapters::FileSnapshotManager snapshot_mgr;
            const services::SearchService service(catalog, index_store, snapshot_mgr);

            services::SearchOptions opts;
            opts.top_k = params->top_k;
            opts.alpha = params->alpha;
            opts.lambda = params->lambda;
            opts.eps = params->eps;
            opts.global_pagerank_only = params->global_pagerank;

            const auto res = service.search(ctx.index_dir, params->query, opts);

            if (ctx.json) {
                std::cout << "{"
                          << "\"snapshot_id\":\"" << json_escape(res.snapshot_id) << "\","
                          << "\"total_hits\":" << res.total_hits << ","
                          << "\"pagerank_iterations\":" << res.pagerank_iterations << ","
                          << "\"results\":[";
                for (std::size_t i = 0; i < res.hits.size(); ++i) {
                    const auto& h = res.hits[i];
                    if (i > 0) {
                        std::cout << ',';
                    }
                    std::cout << "{"
                              << "\"rank\":" << (i + 1) << ","
                              << "\"doc_id\":" << h.doc_id << ","
                              << "\"title\":\"" << json_escape(h.title) << "\","
                              << "\"page\":" << h.best_page << ","
                              << "\"path\":\"" << json_escape(h.path) << "\","
                              << "\"snippet\":\"" << json_escape(h.snippet) << "\","
                              << "\"score\":" << std::fixed << std::setprecision(6) << h.score << ","
                              << "\"lexical_score\":" << h.lexical_score << ","
                              << "\"pagerank_score\":" << h.pagerank_score
                              << "}";
                }
                std::cout << "]}\n";
            } else {
                if (res.hits.empty()) {
                    std::cerr << "No matching documents found.\n";
                    exit_code = kExitOk;
                    return;
                }
                for (std::size_t i = 0; i < res.hits.size(); ++i) {
                    const auto& h = res.hits[i];
                    std::cout << "[" << (i + 1) << "] " << h.title
                              << " (score: " << std::fixed << std::setprecision(4) << h.score << ")\n"
                              << "    Page:    " << h.best_page << '\n'
                              << "    File:    " << h.path << '\n'
                              << "    Excerpt: " << (h.snippet.empty() ? "(no text excerpt)" : h.snippet) << '\n';
                    if (i + 1 < res.hits.size()) {
                        std::cout << '\n';
                    }
                }
            }
            exit_code = kExitOk;
        } catch (const std::exception& ex) {
            std::cerr << "Error: " << ex.what() << '\n';
            exit_code = kExitRuntimeError;
        }
    });
}

} // namespace alethia::cli
