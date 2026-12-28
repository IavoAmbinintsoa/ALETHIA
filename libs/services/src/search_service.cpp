#include "alethia/services/search_service.hpp"

#include "alethia/core/ranker.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>

namespace alethia::services {
namespace {

std::string collapse_whitespace(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool in_ws = true;
    for (unsigned char ch : text) {
        if (std::isspace(ch) != 0) {
            if (!in_ws) {
                out.push_back(' ');
                in_ws = true;
            }
        } else {
            out.push_back(static_cast<char>(ch));
            in_ws = false;
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string extract_snippet(
    std::string_view page_text,
    const std::vector<std::string>& raw_query_terms,
    std::size_t max_chars = 220) {
    const std::string clean = collapse_whitespace(page_text);
    if (clean.empty()) {
        return {};
    }

    const std::string lowered = core::TextAnalyzer::normalize_for_matching(clean, true);
    std::size_t match_pos = std::string::npos;
    for (const auto& term : raw_query_terms) {
        if (term.empty()) {
            continue;
        }
        const std::size_t pos = lowered.find(term);
        if (pos != std::string::npos && (match_pos == std::string::npos || pos < match_pos)) {
            match_pos = pos;
        }
    }

    std::size_t start = 0;
    if (match_pos != std::string::npos && match_pos > 60) {
        start = match_pos - 60;
        // Align to a UTF-8 boundary and word boundary if possible.
        while (start < clean.size() && (static_cast<unsigned char>(clean[start]) & 0xC0) == 0x80) {
            ++start;
        }
        const std::size_t space_pos = clean.find(' ', start);
        if (space_pos != std::string::npos && space_pos < match_pos) {
            start = space_pos + 1;
        }
    }

    std::size_t len = std::min(max_chars, clean.size() - start);
    while (start + len < clean.size() &&
           (static_cast<unsigned char>(clean[start + len]) & 0xC0) == 0x80) {
        --len;
    }

    std::string snippet;
    if (start > 0) {
        snippet.append("...");
    }
    snippet.append(clean.substr(start, len));
    if (start + len < clean.size()) {
        snippet.append("...");
    }
    return snippet;
}

std::pair<std::uint32_t, std::string> select_best_page_and_snippet(
    const std::vector<PageRecord>& pages,
    const core::TextAnalyzer& analyzer,
    const std::unordered_set<std::string>& query_stem_set,
    const std::vector<std::string>& raw_query_terms) {
    if (pages.empty()) {
        return {1U, ""};
    }

    std::size_t best_idx = 0;
    std::size_t best_hits = 0;

    for (std::size_t i = 0; i < pages.size(); ++i) {
        const auto page_tokens = analyzer.analyze(pages[i].text);
        std::size_t hits = 0;
        for (const auto& tok : page_tokens) {
            if (query_stem_set.contains(tok)) {
                ++hits;
            }
        }
        if (hits > best_hits) {
            best_hits = hits;
            best_idx = i;
        }
    }

    return {
        pages[best_idx].page_number,
        extract_snippet(pages[best_idx].text, raw_query_terms),
    };
}

} // namespace

SearchService::SearchService(
    const ICatalogRepository& catalog_repo,
    const IIndexStore& index_store,
    const ISnapshotManager& snapshot_manager)
    : catalog_repo_(catalog_repo),
      index_store_(index_store),
      snapshot_manager_(snapshot_manager) {}

SnapshotStats SearchService::status(const std::filesystem::path& alethia_dir) const {
    const auto snapshot_id = snapshot_manager_.resolve_current(alethia_dir);
    if (!snapshot_id.has_value()) {
        throw std::runtime_error("No active index found in: " + alethia_dir.string());
    }
    const std::filesystem::path snap_dir = snapshot_manager_.snapshot_dir(alethia_dir, *snapshot_id);
    const LoadedIndex loaded = index_store_.load_binary_index(snap_dir / "index.bin", *snapshot_id);
    return loaded.stats;
}

SearchResult SearchService::search(
    const std::filesystem::path& alethia_dir,
    const std::string& query,
    const SearchOptions& options) const {
    const auto snapshot_id = snapshot_manager_.resolve_current(alethia_dir);
    if (!snapshot_id.has_value()) {
        throw std::runtime_error("No active index found in: " + alethia_dir.string());
    }
    const std::filesystem::path snap_dir = snapshot_manager_.snapshot_dir(alethia_dir, *snapshot_id);
    const std::filesystem::path catalog_path = snap_dir / "catalog.sqlite";
    const LoadedIndex loaded = index_store_.load_binary_index(snap_dir / "index.bin", *snapshot_id);

    const core::TextAnalyzer analyzer(options.analyzer_config);
    const std::vector<std::string> query_tokens = analyzer.analyze(query);

    const core::RankingOutput ranking = core::rank_query(
        loaded.index,
        loaded.graph,
        query_tokens,
        core::RankingOptions{
            options.alpha,
            options.lambda,
            options.eps,
            options.global_pagerank_only,
        });

    std::unordered_set<std::string> query_stem_set(query_tokens.begin(), query_tokens.end());

    // Raw normalized query terms (without stemming) help locate readable snippet windows.
    core::AnalyzerConfig raw_cfg = options.analyzer_config;
    raw_cfg.stemmer = core::StemmerLanguage::None;
    const core::TextAnalyzer raw_analyzer(raw_cfg);
    std::vector<std::string> raw_query_terms = raw_analyzer.analyze(query);
    if (raw_query_terms.empty()) {
        raw_query_terms = query_tokens;
    }

    SearchResult out;
    out.snapshot_id = *snapshot_id;
    out.total_hits = ranking.results.size();
    out.pagerank_iterations = ranking.pagerank.iterations;
    out.pagerank_error_bound = ranking.pagerank.error_bound;

    const std::size_t limit =
        options.top_k == 0 ? ranking.results.size() : std::min(options.top_k, ranking.results.size());
    out.hits.reserve(limit);

    for (std::size_t i = 0; i < limit; ++i) {
        const auto& rdoc = ranking.results[i];
        const auto doc_rec = catalog_repo_.get_document(catalog_path, rdoc.doc_id);
        const auto pages = catalog_repo_.get_document_pages(catalog_path, rdoc.doc_id);
        const auto [best_page, snippet] =
            select_best_page_and_snippet(pages, analyzer, query_stem_set, raw_query_terms);

        out.hits.push_back(SearchHit{
            rdoc.doc_id,
            doc_rec ? doc_rec->title : ("Document #" + std::to_string(rdoc.doc_id)),
            doc_rec ? doc_rec->path : "",
            best_page,
            snippet,
            rdoc.score,
            rdoc.lexical_score,
            rdoc.pagerank_score,
        });
    }

    return out;
}

} // namespace alethia::services
