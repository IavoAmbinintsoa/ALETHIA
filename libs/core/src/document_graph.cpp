#include "alethia/core/document_graph.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace alethia::core {

SparseMatrixCSC build_document_graph(
    const InvertedIndex& index,
    const GraphBuildOptions& options,
    const std::vector<CitationEdge>& citations) {
    const std::size_t n = index.num_docs();
    SparseMatrixCSC q;
    q.num_docs = n;
    q.columns.resize(n);
    q.dangling.assign(n, 1);

    if (n == 0) {
        return q;
    }

    // Build per-document list of (term_id, normalized weight u_{t, doc}) from postings.
    struct DocTermWeight {
        TermId term_id = 0;
        double weight = 0.0;
    };
    std::vector<std::vector<DocTermWeight>> doc_terms(n);

    const auto& postings = index.postings();
    const auto& doc_norms = index.doc_norms();
    for (TermId tid = 0; tid < static_cast<TermId>(postings.size()); ++tid) {
        const double term_idf = index.idf(tid);
        if (term_idf <= 0.0) {
            continue;
        }
        for (const Posting& p : postings[tid]) {
            const double norm = doc_norms[p.doc_id];
            if (norm <= 0.0) {
                continue;
            }
            const double w = (1.0 + std::log(static_cast<double>(p.tf))) * term_idf;
            doc_terms[p.doc_id].push_back(DocTermWeight{tid, w / norm});
        }
    }

    // Deduplicate explicit citations per source column j -> target i (chi_{ij} in {0, 1}).
    std::vector<std::vector<DocumentId>> citations_from(n);
    if (options.beta_citation > 0.0) {
        for (const CitationEdge& edge : citations) {
            if (edge.source_doc < n && edge.target_doc < n && edge.source_doc != edge.target_doc) {
                citations_from[edge.source_doc].push_back(edge.target_doc);
            }
        }
        for (auto& targets : citations_from) {
            std::sort(targets.begin(), targets.end());
            targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
        }
    }

    // Scratch buffers for O(N) memory accumulation across columns j.
    std::vector<double> dots(n, 0.0);
    std::vector<DocumentId> touched;
    touched.reserve(std::min<std::size_t>(n, 256));

    for (std::size_t j = 0; j < n; ++j) {
        if (options.k_neighbors > 0 && doc_norms[j] > 0.0) {
            for (const DocTermWeight& dt : doc_terms[j]) {
                const double term_idf = index.idf(dt.term_id);
                for (const Posting& p : postings[dt.term_id]) {
                    if (p.doc_id == j || doc_norms[p.doc_id] <= 0.0) {
                        continue;
                    }
                    if (dots[p.doc_id] == 0.0) {
                        touched.push_back(p.doc_id);
                    }
                    const double u_ti =
                        ((1.0 + std::log(static_cast<double>(p.tf))) * term_idf) / doc_norms[p.doc_id];
                    dots[p.doc_id] += dt.weight * u_ti;
                }
            }
        }

        struct Candidate {
            DocumentId doc_id;
            double sim;
        };
        std::vector<Candidate> candidates;
        candidates.reserve(touched.size());
        for (DocumentId i : touched) {
            if (dots[i] > 0.0) {
                candidates.push_back(Candidate{i, dots[i]});
            }
            dots[i] = 0.0;
        }
        touched.clear();

        // Keep top-k positive similarities, ties broken by ascending document index.
        const std::size_t keep = std::min(options.k_neighbors, candidates.size());
        if (keep > 0) {
            std::partial_sort(
                candidates.begin(),
                candidates.begin() + static_cast<std::ptrdiff_t>(keep),
                candidates.end(),
                [](const Candidate& a, const Candidate& b) {
                    if (a.sim != b.sim) {
                        return a.sim > b.sim;
                    }
                    return a.doc_id < b.doc_id;
                });
            candidates.resize(keep);
        } else {
            candidates.clear();
        }

        std::unordered_map<DocumentId, double> col_weights;
        col_weights.reserve(candidates.size() + citations_from[j].size());
        for (const Candidate& c : candidates) {
            col_weights[c.doc_id] += c.sim;
        }
        for (DocumentId target_i : citations_from[j]) {
            col_weights[target_i] += options.beta_citation;
        }

        if (col_weights.empty()) {
            q.dangling[j] = 1;
            continue;
        }

        double omega_j = 0.0;
        std::vector<SparseMatrixCSC::Entry> entries;
        entries.reserve(col_weights.size());
        for (const auto& [row, weight] : col_weights) {
            if (weight > 0.0) {
                omega_j += weight;
                entries.push_back(SparseMatrixCSC::Entry{row, weight});
            }
        }

        if (omega_j <= 0.0 || entries.empty()) {
            q.dangling[j] = 1;
            continue;
        }

        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
            return a.row < b.row;
        });
        for (auto& entry : entries) {
            entry.value /= omega_j;
        }

        q.dangling[j] = 0;
        q.columns[j] = std::move(entries);
    }

    return q;
}

} // namespace alethia::core
