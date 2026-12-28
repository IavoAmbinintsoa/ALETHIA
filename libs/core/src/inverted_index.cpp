#include "alethia/core/inverted_index.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <stdexcept>
#include <unordered_map>

namespace alethia::core {

InvertedIndex InvertedIndex::build(const std::vector<std::vector<std::string>>& documents_tokens) {
    InvertedIndex idx;
    idx.num_docs_ = documents_tokens.size();
    idx.doc_lengths_.assign(idx.num_docs_, 0);
    idx.doc_norms_.assign(idx.num_docs_, 0.0);

    if (idx.num_docs_ == 0) {
        return idx;
    }

    // Collect sorted vocabulary and per-term posting lists.
    std::map<std::string, std::vector<Posting>> postings_by_term;
    std::size_t total_tokens = 0;

    for (std::size_t doc = 0; doc < idx.num_docs_; ++doc) {
        const auto& tokens = documents_tokens[doc];
        idx.doc_lengths_[doc] = static_cast<std::uint32_t>(tokens.size());
        total_tokens += tokens.size();

        std::unordered_map<std::string_view, std::uint32_t> tf_map;
        tf_map.reserve(tokens.size());
        for (const std::string& tok : tokens) {
            ++tf_map[tok];
        }

        for (const auto& [term_sv, tf] : tf_map) {
            postings_by_term[std::string(term_sv)].push_back(
                Posting{static_cast<DocumentId>(doc), tf});
        }
    }

    idx.avg_doc_length_ = static_cast<double>(total_tokens) / static_cast<double>(idx.num_docs_);

    const std::size_t vocab_sz = postings_by_term.size();
    idx.vocabulary_.reserve(vocab_sz);
    idx.postings_.reserve(vocab_sz);
    idx.term_to_id_.reserve(vocab_sz);

    std::vector<double> norm_sq(idx.num_docs_, 0.0);
    const double n_docs_d = static_cast<double>(idx.num_docs_);

    TermId tid = 0;
    for (auto& [term, plist] : postings_by_term) {
        // Postings were inserted in increasing doc_id order, so already sorted.
        const double df = static_cast<double>(plist.size());
        const double term_idf = std::log(n_docs_d / df);

        for (const Posting& p : plist) {
            const double w = (1.0 + std::log(static_cast<double>(p.tf))) * term_idf;
            norm_sq[p.doc_id] += w * w;
        }

        idx.term_to_id_.emplace(term, tid);
        idx.vocabulary_.push_back(term);
        idx.postings_.push_back(std::move(plist));
        ++tid;
    }

    for (std::size_t doc = 0; doc < idx.num_docs_; ++doc) {
        idx.doc_norms_[doc] = std::sqrt(norm_sq[doc]);
    }

    return idx;
}

InvertedIndex InvertedIndex::from_raw(
    std::size_t num_docs,
    std::vector<std::string> vocabulary,
    std::vector<std::vector<Posting>> postings,
    std::vector<double> doc_norms,
    std::vector<std::uint32_t> doc_lengths) {
    if (vocabulary.size() != postings.size()) {
        throw std::invalid_argument("vocabulary and postings sizes do not match");
    }
    if (doc_norms.size() != num_docs || doc_lengths.size() != num_docs) {
        throw std::invalid_argument("doc_norms or doc_lengths size does not match num_docs");
    }

    InvertedIndex idx;
    idx.num_docs_ = num_docs;
    idx.vocabulary_ = std::move(vocabulary);
    idx.postings_ = std::move(postings);
    idx.doc_norms_ = std::move(doc_norms);
    idx.doc_lengths_ = std::move(doc_lengths);

    idx.term_to_id_.reserve(idx.vocabulary_.size());
    for (TermId tid = 0; tid < static_cast<TermId>(idx.vocabulary_.size()); ++tid) {
        idx.term_to_id_.emplace(idx.vocabulary_[tid], tid);
    }

    if (num_docs > 0) {
        const std::uint64_t total_len = std::accumulate(
            idx.doc_lengths_.begin(), idx.doc_lengths_.end(), std::uint64_t{0});
        idx.avg_doc_length_ = static_cast<double>(total_len) / static_cast<double>(num_docs);
    }
    return idx;
}

const TermId* InvertedIndex::find_term(std::string_view term) const noexcept {
    const auto it = term_to_id_.find(std::string(term));
    if (it == term_to_id_.end()) {
        return nullptr;
    }
    return &it->second;
}

double InvertedIndex::idf(TermId term_id) const noexcept {
    if (term_id >= postings_.size() || num_docs_ == 0 || postings_[term_id].empty()) {
        return 0.0;
    }
    return std::log(static_cast<double>(num_docs_) / static_cast<double>(postings_[term_id].size()));
}

std::vector<double> InvertedIndex::score_lexical(const std::vector<std::string>& query_tokens) const {
    std::vector<double> scores(num_docs_, 0.0);
    if (num_docs_ == 0 || query_tokens.empty()) {
        return scores;
    }

    std::unordered_map<TermId, std::uint32_t> q_tf;
    for (const std::string& tok : query_tokens) {
        const TermId* tid = find_term(tok);
        if (tid != nullptr) {
            ++q_tf[*tid];
        }
    }

    if (q_tf.empty()) {
        return scores;
    }

    double q_norm_sq = 0.0;
    std::vector<std::pair<TermId, double>> q_weights;
    q_weights.reserve(q_tf.size());

    for (const auto& [tid, tf] : q_tf) {
        const double term_idf = idf(tid);
        if (term_idf <= 0.0) {
            continue;
        }
        const double w_q = (1.0 + std::log(static_cast<double>(tf))) * term_idf;
        q_norm_sq += w_q * w_q;
        q_weights.emplace_back(tid, w_q);
    }

    if (q_norm_sq <= 0.0) {
        return scores;
    }
    const double q_norm = std::sqrt(q_norm_sq);

    for (const auto& [tid, w_q] : q_weights) {
        const double term_idf = idf(tid);
        for (const Posting& p : postings_[tid]) {
            const double w_i = (1.0 + std::log(static_cast<double>(p.tf))) * term_idf;
            scores[p.doc_id] += w_q * w_i;
        }
    }

    for (std::size_t doc = 0; doc < num_docs_; ++doc) {
        if (scores[doc] > 0.0 && doc_norms_[doc] > 0.0) {
            scores[doc] /= (q_norm * doc_norms_[doc]);
            if (scores[doc] > 1.0) {
                scores[doc] = 1.0;
            }
        } else {
            scores[doc] = 0.0;
        }
    }

    return scores;
}

std::vector<double> InvertedIndex::score_bm25(
    const std::vector<std::string>& query_tokens,
    double k1,
    double b) const {
    std::vector<double> scores(num_docs_, 0.0);
    if (num_docs_ == 0 || query_tokens.empty() || avg_doc_length_ <= 0.0) {
        return scores;
    }

    std::unordered_map<TermId, std::uint32_t> q_tf;
    for (const std::string& tok : query_tokens) {
        const TermId* tid = find_term(tok);
        if (tid != nullptr) {
            ++q_tf[*tid];
        }
    }

    const double n_docs_d = static_cast<double>(num_docs_);
    for (const auto& [tid, unused_tf] : q_tf) {
        (void)unused_tf;
        const double df = static_cast<double>(postings_[tid].size());
        const double bm25_idf = std::log(1.0 + (n_docs_d - df + 0.5) / (df + 0.5));
        for (const Posting& p : postings_[tid]) {
            const double tf = static_cast<double>(p.tf);
            const double dl = static_cast<double>(doc_lengths_[p.doc_id]);
            const double denom = tf + k1 * (1.0 - b + b * (dl / avg_doc_length_));
            if (denom > 0.0) {
                scores[p.doc_id] += bm25_idf * ((tf * (k1 + 1.0)) / denom);
            }
        }
    }
    return scores;
}

} // namespace alethia::core
