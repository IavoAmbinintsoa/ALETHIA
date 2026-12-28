#pragma once

#include "alethia/core/types.hpp"

#include <cstddef>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace alethia::core {

/// Precision at cutoff k.
[[nodiscard]] double precision_at_k(
    const std::vector<DocumentId>& ranked,
    const std::unordered_set<DocumentId>& relevant,
    std::size_t k);

/// Average Precision (AP) for one query given binary relevance judgments.
[[nodiscard]] double average_precision(
    const std::vector<DocumentId>& ranked,
    const std::unordered_set<DocumentId>& relevant);

/// Mean Average Precision (MAP) over a set of queries.
[[nodiscard]] double mean_average_precision(const std::vector<double>& average_precisions);

/// Normalized Discounted Cumulative Gain at cutoff k (supports graded relevance).
[[nodiscard]] double ndcg_at_k(
    const std::vector<DocumentId>& ranked,
    const std::unordered_map<DocumentId, double>& relevance_grades,
    std::size_t k);

} // namespace alethia::core
