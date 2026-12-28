#include "common.hpp"

#include "alethia/adapters/file_snapshot_manager.hpp"
#include "alethia/adapters/mmap_index_store.hpp"
#include "alethia/adapters/sqlite_catalog.hpp"
#include "alethia/services/eval_service.hpp"

#include <exception>
#include <iomanip>
#include <iostream>
#include <memory>

namespace alethia::cli {

void register_eval_command(CLI::App& app, GlobalContext& ctx, int& exit_code) {
    auto* cmd = app.add_subcommand("eval", "Evaluate retrieval models against relevance judgments");
    cmd->fallthrough();

    struct Params {
        std::filesystem::path qrels_path;
        std::size_t cutoff_k = 10;
        double alpha = 0.85;
        double lambda = 0.7;
        double eps = 1e-8;
        double bm25_k1 = 1.2;
        double bm25_b = 0.75;
    };
    auto params = std::make_shared<Params>();

    cmd->add_option("qrels", params->qrels_path, "Path to TSV qrels evaluation file")
        ->required();
    cmd->add_option("-k,--cutoff", params->cutoff_k, "Cutoff k for P@k and nDCG@k")
        ->check(CLI::PositiveNumber)
        ->default_str("10");
    cmd->add_option("--alpha", params->alpha, "PageRank damping factor in [0, 1)")
        ->check(CLI::Range(0.0, 0.999999999))
        ->default_str("0.85");
    cmd->add_option("--lambda", params->lambda, "Fusion weight in [0, 1] for personalized model")
        ->check(CLI::Range(0.0, 1.0))
        ->default_str("0.7");
    cmd->add_option("--eps", params->eps, "PageRank L1 stopping tolerance (> 0)")
        ->check(CLI::PositiveNumber)
        ->default_str("1e-8");
    cmd->add_option("--bm25-k1", params->bm25_k1, "BM25 k1 parameter (>= 0)")
        ->check(CLI::NonNegativeNumber)
        ->default_str("1.2");
    cmd->add_option("--bm25-b", params->bm25_b, "BM25 b parameter in [0, 1]")
        ->check(CLI::Range(0.0, 1.0))
        ->default_str("0.75");

    cmd->callback([&ctx, &exit_code, params]() {
        try {
            const adapters::SqliteCatalogRepository catalog;
            const adapters::MmapIndexStore index_store;
            const adapters::FileSnapshotManager snapshot_mgr;
            const services::EvalService service(catalog, index_store, snapshot_mgr);

            services::EvalOptions opts;
            opts.cutoff_k = params->cutoff_k;
            opts.alpha = params->alpha;
            opts.lambda = params->lambda;
            opts.eps = params->eps;
            opts.bm25_k1 = params->bm25_k1;
            opts.bm25_b = params->bm25_b;

            const auto report = service.evaluate(ctx.index_dir, params->qrels_path, opts);

            if (ctx.json) {
                std::cout << "{"
                          << "\"snapshot_id\":\"" << json_escape(report.snapshot_id) << "\","
                          << "\"queries\":" << report.num_queries << ","
                          << "\"cutoff_k\":" << report.cutoff_k << ","
                          << "\"models\":[";
                for (std::size_t i = 0; i < report.models.size(); ++i) {
                    const auto& m = report.models[i];
                    if (i > 0) {
                        std::cout << ',';
                    }
                    std::cout << std::fixed << std::setprecision(6)
                              << "{"
                              << "\"name\":\"" << json_escape(m.model_name) << "\","
                              << "\"precision_at_k\":" << m.mean_precision_at_k << ","
                              << "\"map\":" << m.map << ","
                              << "\"ndcg_at_k\":" << m.mean_ndcg_at_k
                              << "}";
                }
                std::cout << "]}\n";
            } else {
                std::cout << "Snapshot: " << report.snapshot_id
                          << " | Queries: " << report.num_queries
                          << " | Cutoff k=" << report.cutoff_k << "\n\n";
                std::cout << std::left << std::setw(24) << "Model"
                          << std::right << std::setw(12) << ("P@" + std::to_string(report.cutoff_k))
                          << std::setw(12) << "MAP"
                          << std::setw(14) << ("nDCG@" + std::to_string(report.cutoff_k)) << '\n';
                std::cout << std::string(62, '-') << '\n';
                for (const auto& m : report.models) {
                    std::cout << std::left << std::setw(24) << m.model_name
                              << std::right << std::fixed << std::setprecision(4)
                              << std::setw(12) << m.mean_precision_at_k
                              << std::setw(12) << m.map
                              << std::setw(14) << m.mean_ndcg_at_k << '\n';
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
