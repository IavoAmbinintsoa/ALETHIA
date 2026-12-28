#pragma once

#include "alethia/core/inverted_index.hpp"
#include "alethia/core/pagerank.hpp"
#include "alethia/core/types.hpp"

#include <vector>

namespace alethia::core {

struct RankingOptions {
    double alpha = 0.85;
    double lambda = 0.7;
    double eps = 1e-8;
    bool global_pagerank_only = false;
};

struct RankedDocument {
    DocumentId doc_id = 0;
    double score = 0.0;
    double lexical_score = 0.0;
    double pagerank_score = 0.0;
};

struct RankingOutput {
    std::vector<RankedDocument> results;
    PageRankResult pagerank;
};

/// Executes Algorithm 3 and Equation (5) to rank R(q) = {i : s_i(q) > 0}.
[[nodiscard]] RankingOutput rank_query(
    const InvertedIndex& index,
    const SparseMatrixCSC& graph,
    const std::vector<std::string>& query_tokens,
    const RankingOptions& options = {});

} // namespace alethia::core
