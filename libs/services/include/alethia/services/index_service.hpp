#pragma once

#include "alethia/core/text_analyzer.hpp"
#include "alethia/services/ports.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace alethia::services {

struct IndexOptions {
    std::size_t k_neighbors = 10;
    double beta_citation = 1.0;
    bool allow_ocr = false;
    core::AnalyzerConfig analyzer_config{};
    std::function<void(const std::string&)> on_warning;
};

struct IndexSummary {
    SnapshotStats stats;
    std::size_t citations_detected = 0;
    std::size_t ocr_documents = 0;
    std::size_t failed_documents = 0;
};

class IndexService {
public:
    IndexService(
        const IPdfExtractor& pdf_extractor,
        const ICatalogRepository& catalog_repo,
        const IIndexStore& index_store,
        const ISnapshotManager& snapshot_manager);

    [[nodiscard]] IndexSummary index_directory(
        const std::filesystem::path& corpus_dir,
        const std::filesystem::path& alethia_dir,
        const IndexOptions& options = {}) const;

private:
    const IPdfExtractor& pdf_extractor_;
    const ICatalogRepository& catalog_repo_;
    const IIndexStore& index_store_;
    const ISnapshotManager& snapshot_manager_;
};

} // namespace alethia::services
