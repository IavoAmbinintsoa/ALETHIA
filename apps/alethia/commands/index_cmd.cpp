#include "common.hpp"

#include "alethia/adapters/file_snapshot_manager.hpp"
#include "alethia/adapters/mmap_index_store.hpp"
#include "alethia/adapters/poppler_pdf_extractor.hpp"
#include "alethia/adapters/sqlite_catalog.hpp"
#include "alethia/services/index_service.hpp"

#include <exception>
#include <iostream>
#include <string>

namespace alethia::cli {

void register_index_command(CLI::App& app, GlobalContext& ctx, int& exit_code) {
    auto* cmd = app.add_subcommand("index", "Index a directory of PDF documents");
    cmd->fallthrough();

    struct Params {
        std::filesystem::path corpus_dir;
        std::size_t k_neighbors = 10;
        double beta_citation = 1.0;
        bool allow_ocr = false;
    };
    auto params = std::make_shared<Params>();

    cmd->add_option("directory", params->corpus_dir, "Directory containing PDF files")
        ->required();
    cmd->add_option("-k,--neighbors", params->k_neighbors, "Number of nearest neighbors in document graph")
        ->default_str("10");
    cmd->add_option("--beta", params->beta_citation, "Citation bonus weight beta (>= 0)")
        ->check(CLI::NonNegativeNumber)
        ->default_str("1.0");
    cmd->add_flag("--ocr", params->allow_ocr, "Run ocrmypdf fallback on scanned PDFs without text");

    cmd->callback([&ctx, &exit_code, params]() {
        try {
            const adapters::PopplerPdfExtractor extractor;
            const adapters::SqliteCatalogRepository catalog;
            const adapters::MmapIndexStore index_store;
            const adapters::FileSnapshotManager snapshot_mgr;
            const services::IndexService service(extractor, catalog, index_store, snapshot_mgr);

            services::IndexOptions opts;
            opts.k_neighbors = params->k_neighbors;
            opts.beta_citation = params->beta_citation;
            opts.allow_ocr = params->allow_ocr;
            opts.on_warning = [](const std::string& msg) {
                std::cerr << "Warning: " << msg << '\n';
            };

            std::cerr << "Indexing PDFs in " << params->corpus_dir.string() << "...\n";
            const auto summary = service.index_directory(params->corpus_dir, ctx.index_dir, opts);

            if (ctx.json) {
                std::cout << "{"
                          << "\"snapshot_id\":\"" << json_escape(summary.stats.snapshot_id) << "\","
                          << "\"documents\":" << summary.stats.num_docs << ","
                          << "\"pages\":" << summary.stats.num_pages << ","
                          << "\"vocabulary\":" << summary.stats.vocab_size << ","
                          << "\"graph_edges\":" << summary.stats.nnz_graph << ","
                          << "\"dangling_nodes\":" << summary.stats.dangling_nodes << ","
                          << "\"citations\":" << summary.citations_detected << ","
                          << "\"ocr_documents\":" << summary.ocr_documents << ","
                          << "\"failed_documents\":" << summary.failed_documents
                          << "}\n";
            } else {
                std::cout << "Indexed snapshot: " << summary.stats.snapshot_id << '\n'
                          << "  Documents:      " << summary.stats.num_docs << '\n'
                          << "  Pages:          " << summary.stats.num_pages << '\n'
                          << "  Vocabulary:     " << summary.stats.vocab_size << '\n'
                          << "  Graph edges:    " << summary.stats.nnz_graph << '\n'
                          << "  Dangling nodes: " << summary.stats.dangling_nodes << '\n'
                          << "  Citations:      " << summary.citations_detected << '\n';
            }
            exit_code = kExitOk;
        } catch (const std::exception& ex) {
            std::cerr << "Error: " << ex.what() << '\n';
            exit_code = kExitRuntimeError;
        }
    });
}

} // namespace alethia::cli
