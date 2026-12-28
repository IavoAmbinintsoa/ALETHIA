#pragma once

#include "alethia/core/types.hpp"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace alethia::core {

/// Inverted index and TF-IDF representation (Section 5 of the paper).
/// Uses w_{t,i} = (1 + ln(f_{t,i})) * ln(N / df_t) and L2-normalized document vectors u_i.
class InvertedIndex {
public:
    /// Builds an inverted index from pre-tokenized documents (term lists per document).
    [[nodiscard]] static InvertedIndex build(const std::vector<std::vector<std::string>>& documents_tokens);

    /// Reconstructs an inverted index from already serialized components (e.g. mmap reader).
    [[nodiscard]] static InvertedIndex from_raw(
        std::size_t num_docs,
        std::vector<std::string> vocabulary,
        std::vector<std::vector<Posting>> postings,
        std::vector<double> doc_norms,
        std::vector<std::uint32_t> doc_lengths);

    [[nodiscard]] std::size_t num_docs() const noexcept { return num_docs_; }
    [[nodiscard]] std::size_t vocab_size() const noexcept { return vocabulary_.size(); }
    [[nodiscard]] double avg_doc_length() const noexcept { return avg_doc_length_; }

    [[nodiscard]] const std::vector<std::string>& vocabulary() const noexcept { return vocabulary_; }
    [[nodiscard]] const std::vector<std::vector<Posting>>& postings() const noexcept { return postings_; }
    [[nodiscard]] const std::vector<double>& doc_norms() const noexcept { return doc_norms_; }
    [[nodiscard]] const std::vector<std::uint32_t>& doc_lengths() const noexcept { return doc_lengths_; }

    /// Looks up a term ID by token string; returns nullptr if absent from vocabulary.
    [[nodiscard]] const TermId* find_term(std::string_view term) const noexcept;

    /// Returns IDF(t) = ln(N / df_t), or 0 if invalid.
    [[nodiscard]] double idf(TermId term_id) const noexcept;

    /// Computes lexical cosine scores s_i(q) = <u_q, u_i> for all i in {0, ..., N-1}.
    [[nodiscard]] std::vector<double> score_lexical(const std::vector<std::string>& query_tokens) const;

    /// Computes Okapi BM25 scores for all documents (used as an eval baseline).
    [[nodiscard]] std::vector<double> score_bm25(
        const std::vector<std::string>& query_tokens,
        double k1 = 1.2,
        double b = 0.75) const;

private:
    std::size_t num_docs_ = 0;
    double avg_doc_length_ = 0.0;
    std::vector<std::string> vocabulary_;
    std::unordered_map<std::string, TermId> term_to_id_;
    std::vector<std::vector<Posting>> postings_;
    std::vector<double> doc_norms_;
    std::vector<std::uint32_t> doc_lengths_;
};

} // namespace alethia::core
