#pragma once

#include "alethia/core/text_analyzer.hpp"
#include "alethia/services/ports.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace alethia::services {

struct EvalOptions {
    std::size_t cutoff_k = 10;
    double alpha = 0.85;
    double lambda = 0.7;
    double eps = 1e-8;
    double bm25_k1 = 1.2;
    double bm25_b = 0.75;
    core::AnalyzerConfig analyzer_config{};
};

struct ModelEvalResult {
    std::string model_name;
    double mean_precision_at_k = 0.0;
    double map = 0.0;
    double mean_ndcg_at_k = 0.0;
};

struct EvalReport {
    std::string snapshot_id;
    std::size_t num_queries = 0;
    std::size_t cutoff_k = 10;
    std::vector<ModelEvalResult> models;
};

class EvalService {
public:
    EvalService(
        const ICatalogRepository& catalog_repo,
        const IIndexStore& index_store,
        const ISnapshotManager& snapshot_manager);

    [[nodiscard]] EvalReport evaluate(
        const std::filesystem::path& alethia_dir,
        const std::filesystem::path& qrels_path,
        const EvalOptions& options = {}) const;

private:
    const ICatalogRepository& catalog_repo_;
    const IIndexStore& index_store_;
    const ISnapshotManager& snapshot_manager_;
};

} // namespace alethia::services
