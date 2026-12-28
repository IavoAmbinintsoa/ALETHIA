#include "alethia/core/metrics.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace alethia::core {

double precision_at_k(
    const std::vector<DocumentId>& ranked,
    const std::unordered_set<DocumentId>& relevant,
    std::size_t k) {
    if (k == 0) {
        return 0.0;
    }
    const std::size_t limit = std::min(k, ranked.size());
    std::size_t hits = 0;
    for (std::size_t i = 0; i < limit; ++i) {
        if (relevant.contains(ranked[i])) {
            ++hits;
        }
    }
    return static_cast<double>(hits) / static_cast<double>(k);
}

double average_precision(
    const std::vector<DocumentId>& ranked,
    const std::unordered_set<DocumentId>& relevant) {
    if (relevant.empty()) {
        return 0.0;
    }
    std::size_t hits = 0;
    double sum_prec = 0.0;
    for (std::size_t i = 0; i < ranked.size(); ++i) {
        if (relevant.contains(ranked[i])) {
            ++hits;
            sum_prec += static_cast<double>(hits) / static_cast<double>(i + 1);
        }
    }
    return sum_prec / static_cast<double>(relevant.size());
}

double mean_average_precision(const std::vector<double>& average_precisions) {
    if (average_precisions.empty()) {
        return 0.0;
    }
    const double total = std::accumulate(average_precisions.begin(), average_precisions.end(), 0.0);
    return total / static_cast<double>(average_precisions.size());
}

double ndcg_at_k(
    const std::vector<DocumentId>& ranked,
    const std::unordered_map<DocumentId, double>& relevance_grades,
    std::size_t k) {
    if (k == 0 || relevance_grades.empty()) {
        return 0.0;
    }

    auto dcg_gain = [](double rel, std::size_t rank_zero_based) {
        return (std::pow(2.0, rel) - 1.0) / std::log2(static_cast<double>(rank_zero_based + 2));
    };

    double dcg = 0.0;
    const std::size_t limit = std::min(k, ranked.size());
    for (std::size_t i = 0; i < limit; ++i) {
        const auto it = relevance_grades.find(ranked[i]);
        if (it != relevance_grades.end() && it->second > 0.0) {
            dcg += dcg_gain(it->second, i);
        }
    }

    std::vector<double> ideal_rels;
    ideal_rels.reserve(relevance_grades.size());
    for (const auto& [doc_id, rel] : relevance_grades) {
        (void)doc_id;
        if (rel > 0.0) {
            ideal_rels.push_back(rel);
        }
    }
    if (ideal_rels.empty()) {
        return 0.0;
    }
    std::sort(ideal_rels.begin(), ideal_rels.end(), std::greater<double>{});

    double idcg = 0.0;
    const std::size_t ideal_limit = std::min(k, ideal_rels.size());
    for (std::size_t i = 0; i < ideal_limit; ++i) {
        idcg += dcg_gain(ideal_rels[i], i);
    }

    return idcg > 0.0 ? (dcg / idcg) : 0.0;
}

} // namespace alethia::core
