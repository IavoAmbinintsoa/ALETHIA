#include "alethia/services/index_service.hpp"

#include "alethia/core/document_graph.hpp"
#include "alethia/core/inverted_index.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace alethia::services {
namespace {

bool has_pdf_extension(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".pdf";
}

bool is_inside_alethia_dir(const std::filesystem::path& path) {
    for (const auto& part : path) {
        if (part == ".alethia") {
            return true;
        }
    }
    return false;
}

std::string make_snapshot_id() {
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    return "snap_" + std::to_string(now_ms) + "_" + std::to_string(static_cast<long>(::getpid()));
}

std::int64_t file_mtime_ns(const std::filesystem::path& p) {
    std::error_code ec;
    const auto ftime = std::filesystem::last_write_time(p, ec);
    if (ec) {
        return 0;
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(ftime.time_since_epoch()).count();
}

} // namespace

IndexService::IndexService(
    const IPdfExtractor& pdf_extractor,
    const ICatalogRepository& catalog_repo,
    const IIndexStore& index_store,
    const ISnapshotManager& snapshot_manager)
    : pdf_extractor_(pdf_extractor),
      catalog_repo_(catalog_repo),
      index_store_(index_store),
      snapshot_manager_(snapshot_manager) {}

IndexSummary IndexService::index_directory(
    const std::filesystem::path& corpus_dir,
    const std::filesystem::path& alethia_dir,
    const IndexOptions& options) const {
    std::error_code ec;
    if (!std::filesystem::exists(corpus_dir, ec) || !std::filesystem::is_directory(corpus_dir, ec)) {
        throw std::runtime_error("Corpus directory does not exist: " + corpus_dir.string());
    }

    std::vector<std::filesystem::path> pdf_paths;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(corpus_dir, ec)) {
        if (ec) {
            throw std::runtime_error("Error scanning corpus directory: " + ec.message());
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        if (is_inside_alethia_dir(entry.path())) {
            continue;
        }
        if (has_pdf_extension(entry.path())) {
            pdf_paths.push_back(std::filesystem::weakly_canonical(entry.path(), ec));
        }
    }

    std::sort(pdf_paths.begin(), pdf_paths.end());
    if (pdf_paths.empty()) {
        throw std::runtime_error("No PDF files found in directory: " + corpus_dir.string());
    }

    const core::TextAnalyzer analyzer(options.analyzer_config);

    std::vector<DocumentRecord> documents;
    std::vector<PageRecord> pages;
    std::vector<std::vector<std::string>> doc_tokens;
    std::vector<std::string> padded_norm_texts;
    std::vector<std::string> norm_titles;

    std::size_t ocr_docs = 0;
    std::size_t failed_docs = 0;

    for (const auto& pdf_path : pdf_paths) {
        ExtractedDocument extracted;
        try {
            extracted = pdf_extractor_.extract(pdf_path, options.allow_ocr);
        } catch (const std::exception& ex) {
            ++failed_docs;
            if (options.on_warning) {
                options.on_warning("Skipping '" + pdf_path.string() + "': " + ex.what());
            }
            continue;
        }

        if (extracted.used_ocr) {
            ++ocr_docs;
        }

        const auto doc_id = static_cast<core::DocumentId>(documents.size());
        std::string title = extracted.title;
        if (title.empty()) {
            title = pdf_path.stem().string();
        }

        std::string full_text;
        for (const auto& page : extracted.pages) {
            pages.push_back(PageRecord{doc_id, page.page_number, page.text});
            if (!page.text.empty()) {
                full_text.append(page.text);
                full_text.push_back('\n');
            }
        }

        std::error_code sz_ec;
        const auto fsize = static_cast<std::int64_t>(std::filesystem::file_size(pdf_path, sz_ec));
        documents.push_back(DocumentRecord{
            doc_id,
            pdf_path.string(),
            title,
            static_cast<std::uint32_t>(extracted.pages.size()),
            sz_ec ? 0 : fsize,
            file_mtime_ns(pdf_path),
        });

        doc_tokens.push_back(analyzer.analyze(full_text));
        padded_norm_texts.push_back(" " + core::TextAnalyzer::normalize_for_matching(full_text) + " ");
        norm_titles.push_back(core::TextAnalyzer::normalize_for_matching(title));
    }

    if (documents.empty()) {
        throw std::runtime_error("Failed to extract text from all PDF files in: " + corpus_dir.string());
    }

    // Detect explicit citations: chi_{ij} = 1 if document j cites document i != j by exact normalized title.
    std::vector<core::CitationEdge> citations;
    if (options.beta_citation > 0.0) {
        for (std::size_t j = 0; j < documents.size(); ++j) {
            for (std::size_t i = 0; i < documents.size(); ++i) {
                if (i == j || norm_titles[i].size() < 4) {
                    continue;
                }
                const std::string needle = " " + norm_titles[i] + " ";
                if (padded_norm_texts[j].find(needle) != std::string::npos) {
                    citations.push_back(core::CitationEdge{
                        static_cast<core::DocumentId>(j),
                        static_cast<core::DocumentId>(i),
                    });
                }
            }
        }
    }

    const core::InvertedIndex index = core::InvertedIndex::build(doc_tokens);
    const core::SparseMatrixCSC graph = core::build_document_graph(
        index,
        core::GraphBuildOptions{options.k_neighbors, options.beta_citation},
        citations);

    const std::string snapshot_id = make_snapshot_id();
    const std::filesystem::path staging_dir =
        alethia_dir / "snapshots" / (snapshot_id + ".staging");

    std::filesystem::remove_all(staging_dir, ec);
    std::filesystem::create_directories(staging_dir);

    SnapshotStats stats{
        snapshot_id,
        1U,
        index.num_docs(),
        pages.size(),
        index.vocab_size(),
        graph.nnz(),
        graph.dangling_count(),
        options.k_neighbors,
        options.beta_citation,
    };

    catalog_repo_.write_catalog(staging_dir / "catalog.sqlite", snapshot_id, documents, pages);
    index_store_.write_binary_index(staging_dir / "index.bin", index, graph, stats);
    const std::string published_id =
        snapshot_manager_.publish_snapshot(alethia_dir, snapshot_id, staging_dir);
    stats.snapshot_id = published_id;

    return IndexSummary{
        std::move(stats),
        citations.size(),
        ocr_docs,
        failed_docs,
    };
}

} // namespace alethia::services
