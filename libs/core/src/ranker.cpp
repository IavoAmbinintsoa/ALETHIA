#include "alethia/core/ranker.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace alethia::core {

RankingOutput rank_query(
    const InvertedIndex& index,
    const SparseMatrixCSC& graph,
    const std::vector<std::string>& query_tokens,
    const RankingOptions& options) {
    if (options.lambda < 0.0 || options.lambda > 1.0) {
        throw std::invalid_argument("lambda must be in [0, 1]");
    }
    if (index.num_docs() != graph.num_docs) {
        throw std::invalid_argument("index and graph document counts do not match");
    }

    const std::size_t n = index.num_docs();
    if (n == 0) {
        return RankingOutput{};
    }

    const std::vector<double> lexical = index.score_lexical(query_tokens);

    std::vector<DocumentId> matching_docs;
    double lexical_sum = 0.0;
    double max_lexical = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (lexical[i] > 0.0) {
            matching_docs.push_back(static_cast<DocumentId>(i));
            lexical_sum += lexical[i];
            if (lexical[i] > max_lexical) {
                max_lexical = lexical[i];
            }
        }
    }

    if (matching_docs.empty() || lexical_sum <= 0.0) {
        return RankingOutput{};
    }

    std::vector<double> v(n, 0.0);
    if (options.global_pagerank_only) {
        const double uniform = 1.0 / static_cast<double>(n);
        std::fill(v.begin(), v.end(), uniform);
    } else {
        for (DocumentId doc_id : matching_docs) {
            v[doc_id] = lexical[doc_id] / lexical_sum;
        }
    }

    PageRankResult pr = compute_personalized_pagerank(
        graph,
        v,
        PageRankOptions{options.alpha, options.eps, 100000});

    double max_pr = 0.0;
    for (DocumentId doc_id : matching_docs) {
        if (pr.r[doc_id] > max_pr) {
            max_pr = pr.r[doc_id];
        }
    }

    RankingOutput output;
    output.results.reserve(matching_docs.size());
    for (DocumentId doc_id : matching_docs) {
        const double s_norm = max_lexical > 0.0 ? lexical[doc_id] / max_lexical : 0.0;
        const double r_norm = max_pr > 0.0 ? pr.r[doc_id] / max_pr : 0.0;
        const double combined = options.lambda * s_norm + (1.0 - options.lambda) * r_norm;
        output.results.push_back(RankedDocument{
            doc_id,
            combined,
            lexical[doc_id],
            pr.r[doc_id],
        });
    }

    std::sort(output.results.begin(), output.results.end(), [](const RankedDocument& a, const RankedDocument& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        if (a.lexical_score != b.lexical_score) {
            return a.lexical_score > b.lexical_score;
        }
        return a.doc_id < b.doc_id;
    });

    output.pagerank = std::move(pr);
    return output;
}

} // namespace alethia::core
