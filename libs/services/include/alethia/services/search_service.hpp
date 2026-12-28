#pragma once

#include "alethia/core/text_analyzer.hpp"
#include "alethia/services/ports.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace alethia::services {

struct SearchOptions {
    std::size_t top_k = 10;
    double alpha = 0.85;
    double lambda = 0.7;
    double eps = 1e-8;
    bool global_pagerank_only = false;
    core::AnalyzerConfig analyzer_config{};
};

struct SearchHit {
    core::DocumentId doc_id = 0;
    std::string title;
    std::string path;
    std::uint32_t best_page = 1;
    std::string snippet;
    double score = 0.0;
    double lexical_score = 0.0;
    double pagerank_score = 0.0;
};

struct SearchResult {
    std::string snapshot_id;
    std::size_t total_hits = 0;
    std::size_t pagerank_iterations = 0;
    double pagerank_error_bound = 0.0;
    std::vector<SearchHit> hits;
};

class SearchService {
public:
    SearchService(
        const ICatalogRepository& catalog_repo,
        const IIndexStore& index_store,
        const ISnapshotManager& snapshot_manager);

    [[nodiscard]] SearchResult search(
        const std::filesystem::path& alethia_dir,
        const std::string& query,
        const SearchOptions& options = {}) const;

    [[nodiscard]] SnapshotStats status(const std::filesystem::path& alethia_dir) const;

private:
    const ICatalogRepository& catalog_repo_;
    const IIndexStore& index_store_;
    const ISnapshotManager& snapshot_manager_;
};

} // namespace alethia::services
