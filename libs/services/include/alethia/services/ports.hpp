#pragma once

#include "alethia/core/inverted_index.hpp"
#include "alethia/core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace alethia::services {

struct ExtractedPage {
    std::uint32_t page_number = 0; // 1-based
    std::string text;
};

struct ExtractedDocument {
    std::string path;
    std::string title;
    std::vector<ExtractedPage> pages;
    bool used_ocr = false;
};

struct DocumentRecord {
    core::DocumentId doc_id = 0;
    std::string path;
    std::string title;
    std::uint32_t page_count = 0;
    std::int64_t file_size = 0;
    std::int64_t mtime_ns = 0;
};

struct PageRecord {
    core::DocumentId doc_id = 0;
    std::uint32_t page_number = 0;
    std::string text;
};

struct SnapshotStats {
    std::string snapshot_id;
    std::uint32_t format_version = 1;
    std::size_t num_docs = 0;
    std::size_t num_pages = 0;
    std::size_t vocab_size = 0;
    std::size_t nnz_graph = 0;
    std::size_t dangling_nodes = 0;
    std::size_t k_neighbors = 0;
    double beta_citation = 0.0;
};

struct LoadedIndex {
    core::InvertedIndex index;
    core::SparseMatrixCSC graph;
    SnapshotStats stats;
};

class IPdfExtractor {
public:
    virtual ~IPdfExtractor() = default;
    [[nodiscard]] virtual ExtractedDocument extract(
        const std::filesystem::path& pdf_path,
        bool allow_ocr) const = 0;
};

class ICatalogRepository {
public:
    virtual ~ICatalogRepository() = default;

    virtual void write_catalog(
        const std::filesystem::path& catalog_path,
        const std::string& snapshot_id,
        const std::vector<DocumentRecord>& documents,
        const std::vector<PageRecord>& pages) const = 0;

    [[nodiscard]] virtual std::optional<DocumentRecord> get_document(
        const std::filesystem::path& catalog_path,
        core::DocumentId doc_id) const = 0;

    [[nodiscard]] virtual std::vector<DocumentRecord> list_documents(
        const std::filesystem::path& catalog_path) const = 0;

    [[nodiscard]] virtual std::vector<PageRecord> get_document_pages(
        const std::filesystem::path& catalog_path,
        core::DocumentId doc_id) const = 0;
};

class IIndexStore {
public:
    virtual ~IIndexStore() = default;

    virtual void write_binary_index(
        const std::filesystem::path& index_path,
        const core::InvertedIndex& index,
        const core::SparseMatrixCSC& graph,
        const SnapshotStats& stats) const = 0;

    [[nodiscard]] virtual LoadedIndex load_binary_index(
        const std::filesystem::path& index_path,
        const std::string& snapshot_id) const = 0;
};

class ISnapshotManager {
public:
    virtual ~ISnapshotManager() = default;

    [[nodiscard]] virtual std::optional<std::string> resolve_current(
        const std::filesystem::path& alethia_dir) const = 0;

    [[nodiscard]] virtual std::filesystem::path snapshot_dir(
        const std::filesystem::path& alethia_dir,
        const std::string& snapshot_id) const = 0;

    [[nodiscard]] virtual std::string publish_snapshot(
        const std::filesystem::path& alethia_dir,
        const std::string& snapshot_id,
        const std::filesystem::path& staging_dir) const = 0;
};

} // namespace alethia::services
