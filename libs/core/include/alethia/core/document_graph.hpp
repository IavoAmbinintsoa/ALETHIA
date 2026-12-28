#pragma once

#include "alethia/core/inverted_index.hpp"
#include "alethia/core/types.hpp"

#include <vector>

namespace alethia::core {

struct GraphBuildOptions {
    std::size_t k_neighbors = 10;
    double beta_citation = 1.0;
};

/// Builds the column-normalized sparse document transition matrix Q (Definition 6.1)
/// by accumulating pairwise cosine similarities sigma(i, j) = <u_i, u_j> via posting lists,
/// retaining the top-k positive neighbors N_k(j) (ties broken by ascending index),
/// adding citation bonuses beta * chi_{ij}, and normalizing columns.
[[nodiscard]] SparseMatrixCSC build_document_graph(
    const InvertedIndex& index,
    const GraphBuildOptions& options = {},
    const std::vector<CitationEdge>& citations = {});

} // namespace alethia::core
