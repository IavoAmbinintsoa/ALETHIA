#include "alethia/adapters/file_snapshot_manager.hpp"
#include "alethia/adapters/mmap_index_store.hpp"
#include "alethia/adapters/poppler_pdf_extractor.hpp"
#include "alethia/adapters/sqlite_catalog.hpp"
#include "alethia/core/document_graph.hpp"
#include "alethia/core/inverted_index.hpp"
#include "alethia/core/ranker.hpp"
#include "alethia/services/index_service.hpp"
#include "alethia/services/search_service.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace alethia::adapters;
using namespace alethia::services;
using namespace alethia::core;

class TempDirGuard {
public:
    explicit TempDirGuard(const std::string& prefix) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
        std::filesystem::create_directories(path_);
    }

    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

std::string escape_pdf_literal(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '(' || ch == ')' || ch == '\\') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

// Writes a minimal, valid multi-page PDF 1.4 file with optional /Title metadata.
void write_test_pdf(
    const std::filesystem::path& file_path,
    const std::string& title,
    const std::vector<std::string>& page_texts) {
    std::vector<std::string> objects;
    // 1: Catalog, 2: Pages, 3: Font, 4: Info (optional), then pairs of (Page, Content)
    const bool has_title = !title.empty();
    const std::size_t first_page_obj = has_title ? 5 : 4;

    std::ostringstream kids;
    for (std::size_t p = 0; p < page_texts.size(); ++p) {
        if (p > 0) {
            kids << ' ';
        }
        kids << (first_page_obj + p * 2) << " 0 R";
    }

    objects.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    objects.push_back("<< /Type /Pages /Kids [ " + kids.str() + " ] /Count " +
                      std::to_string(page_texts.size()) + " >>");
    objects.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
    if (has_title) {
        objects.push_back("<< /Title (" + escape_pdf_literal(title) + ") >>");
    }

    for (std::size_t p = 0; p < page_texts.size(); ++p) {
        const std::size_t content_obj = first_page_obj + p * 2 + 1;
        objects.push_back(
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
            "/Resources << /Font << /F1 3 0 R >> >> "
            "/Contents " +
            std::to_string(content_obj) + " 0 R >>");

        const std::string stream_body =
            "BT /F1 12 Tf 72 720 Td (" + escape_pdf_literal(page_texts[p]) + ") Tj ET\n";
        objects.push_back(
            "<< /Length " + std::to_string(stream_body.size()) + " >>\nstream\n" +
            stream_body + "endstream");
    }

    std::ostringstream pdf;
    pdf << "%PDF-1.4\n";
    std::vector<std::size_t> offsets(objects.size() + 1, 0);
    for (std::size_t i = 0; i < objects.size(); ++i) {
        offsets[i + 1] = static_cast<std::size_t>(pdf.tellp());
        pdf << (i + 1) << " 0 obj\n" << objects[i] << "\nendobj\n";
    }

    const std::size_t xref_offset = static_cast<std::size_t>(pdf.tellp());
    pdf << "xref\n0 " << (objects.size() + 1) << "\n";
    pdf << "0000000000 65535 f \n";
    for (std::size_t i = 1; i <= objects.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", offsets[i]);
        pdf << buf;
    }

    pdf << "trailer\n<< /Size " << (objects.size() + 1) << " /Root 1 0 R";
    if (has_title) {
        pdf << " /Info 4 0 R";
    }
    pdf << " >>\nstartxref\n" << xref_offset << "\n%%EOF\n";

    std::ofstream ofs(file_path, std::ios::binary);
    ofs << pdf.str();
    ASSERT_TRUE(ofs.good());
}

TEST(PopplerPdfExtractorTest, ExtractsMultiPageTextAndTitle) {
    TempDirGuard tmp("alethia_poppler_test");
    const auto pdf_path = tmp.path() / "sample.pdf";
    write_test_pdf(
        pdf_path,
        "Spectral Graph Notes",
        {
            "Page one introduces Markov chains and stochastic matrices.",
            "Page two covers personalized PageRank and teleportation.",
        });

    const PopplerPdfExtractor extractor;
    const ExtractedDocument doc = extractor.extract(pdf_path, false);

    EXPECT_EQ(doc.title, "Spectral Graph Notes");
    ASSERT_EQ(doc.pages.size(), 2U);
    EXPECT_EQ(doc.pages[0].page_number, 1U);
    EXPECT_NE(doc.pages[0].text.find("Markov"), std::string::npos);
    EXPECT_EQ(doc.pages[1].page_number, 2U);
    EXPECT_NE(doc.pages[1].text.find("PageRank"), std::string::npos);
    EXPECT_FALSE(doc.used_ocr);
}

TEST(PopplerPdfExtractorTest, ExtractsRealPaperPageByPage) {
#ifdef ALETHIA_SOURCE_DIR
    const std::filesystem::path paper =
        std::filesystem::path(ALETHIA_SOURCE_DIR) / "docs/adr/pagerank_search_engine-2.pdf";
    ASSERT_TRUE(std::filesystem::exists(paper));

    const PopplerPdfExtractor extractor;
    const ExtractedDocument doc = extractor.extract(paper, false);

    EXPECT_EQ(doc.pages.size(), 11U);
    EXPECT_NE(doc.pages[0].text.find("Query-Personalized PageRank"), std::string::npos);
    EXPECT_NE(doc.pages[7].text.find("worked example"), std::string::npos);
#endif
}

TEST(MmapIndexAndSqliteTest, RoundTripsBinaryIndexAndCatalog) {
    TempDirGuard tmp("alethia_roundtrip_test");
    const auto index_path = tmp.path() / "index.bin";
    const auto catalog_path = tmp.path() / "catalog.sqlite";

    const std::vector<std::vector<std::string>> docs = {
        {"matrix", "spectral", "radius"},
        {"matrix", "graph", "pagerank"},
        {"graph", "pagerank", "web"},
    };
    const auto index = InvertedIndex::build(docs);
    const auto graph = build_document_graph(index, GraphBuildOptions{1, 0.0});
    const SnapshotStats stats{"snap_test", 1, 3, 5, index.vocab_size(), graph.nnz(), graph.dangling_count(), 1, 0.0};

    const MmapIndexStore store;
    store.write_binary_index(index_path, index, graph, stats);
    const LoadedIndex loaded = store.load_binary_index(index_path, "snap_test");

    EXPECT_EQ(loaded.stats.num_docs, 3U);
    EXPECT_EQ(loaded.stats.num_pages, 5U);
    EXPECT_EQ(loaded.stats.vocab_size, index.vocab_size());
    EXPECT_EQ(loaded.stats.nnz_graph, graph.nnz());

    const auto orig_rank = rank_query(index, graph, {"pagerank"}, RankingOptions{0.85, 0.7, 1e-8, false});
    const auto mmap_rank =
        rank_query(loaded.index, loaded.graph, {"pagerank"}, RankingOptions{0.85, 0.7, 1e-8, false});
    ASSERT_EQ(orig_rank.results.size(), mmap_rank.results.size());
    for (std::size_t i = 0; i < orig_rank.results.size(); ++i) {
        EXPECT_EQ(orig_rank.results[i].doc_id, mmap_rank.results[i].doc_id);
        EXPECT_NEAR(orig_rank.results[i].score, mmap_rank.results[i].score, 1e-12);
    }

    // Corrupt index check
    {
        const auto bad_path = tmp.path() / "bad.bin";
        std::ofstream ofs(bad_path, std::ios::binary);
        ofs << "NOTALETHIA";
    }
    EXPECT_THROW(
        (void)store.load_binary_index(tmp.path() / "bad.bin", "bad"),
        std::runtime_error);

    // SQLite catalog round-trip
    const SqliteCatalogRepository repo;
    const std::vector<DocumentRecord> doc_recs = {
        {0, "/a.pdf", "Doc A", 2, 100, 1},
        {1, "/b.pdf", "Doc B", 1, 200, 2},
    };
    const std::vector<PageRecord> page_recs = {
        {0, 1, "Alpha page one"},
        {0, 2, "Alpha page two"},
        {1, 1, "Beta page one"},
    };
    repo.write_catalog(catalog_path, "snap_test", doc_recs, page_recs);

    const auto got_doc = repo.get_document(catalog_path, 0);
    ASSERT_TRUE(got_doc.has_value());
    EXPECT_EQ(got_doc->title, "Doc A");
    EXPECT_EQ(repo.list_documents(catalog_path).size(), 2U);
    const auto got_pages = repo.get_document_pages(catalog_path, 0);
    ASSERT_EQ(got_pages.size(), 2U);
    EXPECT_EQ(got_pages[1].page_number, 2U);
    EXPECT_EQ(got_pages[1].text, "Alpha page two");
}

TEST(IndexAndSearchServiceIntegrationTest, IndexesRealPdfsPublishesCurrentAndFindsBestPage) {
    TempDirGuard tmp("alethia_service_e2e");
    const auto corpus_dir = tmp.path() / "corpus";
    const auto alethia_dir = tmp.path() / ".alethia";
    std::filesystem::create_directories(corpus_dir);

    write_test_pdf(
        corpus_dir / "doc1.pdf",
        "Linear Algebra Primer",
        {"Eigenvalues and spectral radius of non-negative matrices."});
    write_test_pdf(
        corpus_dir / "doc2.pdf",
        "PageRank Guide",
        {
            "Introduction to directed graphs and random walks.",
            "Personalized PageRank teleportation vector converges geometrically.",
        });
    write_test_pdf(
        corpus_dir / "doc3.pdf",
        "Web Search Architecture",
        {"Building on PageRank Guide for large inverted indexes and graph ranking."});

    const PopplerPdfExtractor extractor;
    const SqliteCatalogRepository catalog;
    const MmapIndexStore index_store;
    const FileSnapshotManager snap_mgr;

    const IndexService indexer(extractor, catalog, index_store, snap_mgr);
    const IndexSummary summary = indexer.index_directory(
        corpus_dir,
        alethia_dir,
        IndexOptions{1, 1.0, false, AnalyzerConfig{}, {}});

    EXPECT_EQ(summary.stats.num_docs, 3U);
    EXPECT_EQ(summary.stats.num_pages, 4U);
    EXPECT_GE(summary.citations_detected, 1U); // doc3 cites "PageRank Guide"
    EXPECT_TRUE(std::filesystem::exists(alethia_dir / "CURRENT"));

    const auto active = snap_mgr.resolve_current(alethia_dir);
    ASSERT_TRUE(active.has_value());
    EXPECT_EQ(*active, summary.stats.snapshot_id);

    const SearchService searcher(catalog, index_store, snap_mgr);
    const SearchResult res = searcher.search(alethia_dir, "teleportation pagerank");

    ASSERT_FALSE(res.hits.empty());
    EXPECT_EQ(res.hits[0].title, "PageRank Guide");
    EXPECT_EQ(res.hits[0].best_page, 2U); // Query match is on page 2
    EXPECT_NE(res.hits[0].snippet.find("teleportation"), std::string::npos);

    // Re-indexing updates CURRENT atomically and cleans up obsolete snapshot
    const IndexSummary summary2 = indexer.index_directory(
        corpus_dir,
        alethia_dir,
        IndexOptions{2, 0.5, false, AnalyzerConfig{}, {}});
    const auto active2 = snap_mgr.resolve_current(alethia_dir);
    ASSERT_TRUE(active2.has_value());
    EXPECT_EQ(*active2, summary2.stats.snapshot_id);
}

} // namespace
