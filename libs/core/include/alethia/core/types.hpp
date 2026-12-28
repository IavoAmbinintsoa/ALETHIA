#pragma once

#include <cstdint>
#include <vector>

namespace alethia::core {

using DocumentId = std::uint32_t;
using TermId = std::uint32_t;

/// A single term occurrence count within a document.
struct Posting {
    DocumentId doc_id = 0;
    std::uint32_t tf = 0;
};

/// A column-normalized sparse transition matrix Q stored in CSC format.
/// Column j holds outgoing edges j -> i with weight Q_{ij}.
struct SparseMatrixCSC {
    struct Entry {
        DocumentId row = 0;
        double value = 0.0;
    };

    std::size_t num_docs = 0;
    std::vector<std::vector<Entry>> columns;
    /// Dangling indicator d_j = true iff column j has zero out-weight (omega_j == 0).
    std::vector<std::uint8_t> dangling;

    /// Returns total number of stored non-zero entries nnz(Q).
    [[nodiscard]] std::size_t nnz() const noexcept {
        std::size_t count = 0;
        for (const auto& col : columns) {
            count += col.size();
        }
        return count;
    }

    /// Returns number of dangling nodes sum_j d_j.
    [[nodiscard]] std::size_t dangling_count() const noexcept {
        std::size_t count = 0;
        for (std::uint8_t d : dangling) {
            count += d != 0 ? 1U : 0U;
        }
        return count;
    }
};

/// Directed citation edge: source_doc cites target_doc (source_doc -> target_doc).
struct CitationEdge {
    DocumentId source_doc = 0;
    DocumentId target_doc = 0;
};

} // namespace alethia::core
