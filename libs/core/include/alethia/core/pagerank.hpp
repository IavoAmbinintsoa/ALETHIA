#pragma once

#include "alethia/core/types.hpp"

#include <cstddef>
#include <vector>

namespace alethia::core {

struct PageRankOptions {
    double alpha = 0.85;
    double eps = 1e-8;
    std::size_t max_iterations = 100000;
};

struct PageRankResult {
    std::vector<double> r;
    std::size_t iterations = 0;
    double last_delta = 0.0;
    double error_bound = 0.0;
};

/// Executes sparse personalized PageRank (Algorithm 2) without ever assembling dense G.
/// Requires v in Delta_N (v >= 0, sum(v) == 1) and alpha in [0, 1), eps > 0.
[[nodiscard]] PageRankResult compute_personalized_pagerank(
    const SparseMatrixCSC& q,
    const std::vector<double>& v,
    const PageRankOptions& options = {});

/// Returns Proposition 7.9 a priori iteration bound ceil(ln(eps / 2) / ln(alpha)).
[[nodiscard]] std::size_t pagerank_apriori_iterations(double alpha, double eps);

} // namespace alethia::core
