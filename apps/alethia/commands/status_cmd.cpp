#include "common.hpp"

#include "alethia/adapters/file_snapshot_manager.hpp"
#include "alethia/adapters/mmap_index_store.hpp"
#include "alethia/adapters/sqlite_catalog.hpp"
#include "alethia/services/search_service.hpp"

#include <exception>
#include <iostream>

namespace alethia::cli {

void register_status_command(CLI::App& app, GlobalContext& ctx, int& exit_code) {
    auto* cmd = app.add_subcommand("status", "Show active index status and statistics");
    cmd->fallthrough();

    cmd->callback([&ctx, &exit_code]() {
        try {
            const adapters::SqliteCatalogRepository catalog;
            const adapters::MmapIndexStore index_store;
            const adapters::FileSnapshotManager snapshot_mgr;
            const services::SearchService service(catalog, index_store, snapshot_mgr);

            const auto stats = service.status(ctx.index_dir);
            if (ctx.json) {
                std::cout << "{"
                          << "\"index_dir\":\"" << json_escape(ctx.index_dir.string()) << "\","
                          << "\"snapshot_id\":\"" << json_escape(stats.snapshot_id) << "\","
                          << "\"format_version\":" << stats.format_version << ","
                          << "\"documents\":" << stats.num_docs << ","
                          << "\"pages\":" << stats.num_pages << ","
                          << "\"vocabulary\":" << stats.vocab_size << ","
                          << "\"graph_edges\":" << stats.nnz_graph << ","
                          << "\"dangling_nodes\":" << stats.dangling_nodes << ","
                          << "\"k_neighbors\":" << stats.k_neighbors << ","
                          << "\"beta_citation\":" << stats.beta_citation
                          << "}\n";
            } else {
                std::cout << "Index directory: " << ctx.index_dir.string() << '\n'
                          << "Active snapshot: " << stats.snapshot_id << '\n'
                          << "Format version:  " << stats.format_version << '\n'
                          << "Documents:       " << stats.num_docs << '\n'
                          << "Pages:           " << stats.num_pages << '\n'
                          << "Vocabulary:      " << stats.vocab_size << '\n'
                          << "Graph edges:     " << stats.nnz_graph << '\n'
                          << "Dangling nodes:  " << stats.dangling_nodes << '\n'
                          << "k-neighbors:     " << stats.k_neighbors << '\n'
                          << "Citation beta:   " << stats.beta_citation << '\n';
            }
            exit_code = kExitOk;
        } catch (const std::exception& ex) {
            std::cerr << "Error: " << ex.what() << '\n';
            exit_code = kExitRuntimeError;
        }
    });
}

} // namespace alethia::cli
