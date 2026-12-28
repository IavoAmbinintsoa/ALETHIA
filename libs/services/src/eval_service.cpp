#include "alethia/services/eval_service.hpp"

#include "alethia/core/metrics.hpp"
#include "alethia/core/ranker.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace alethia::services {
namespace {

struct RawQuery {
    std::string query_id;
    std::string query_text;
    std::vector<std::pair<std::string, double>> judgments;
};

std::string trim_ws(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) {
        s.pop_back();
    }
    std::size_t pos = 0;
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos])) != 0) {
        ++pos;
    }
    return s.substr(pos);
}

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (start <= line.size()) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            fields.push_back(trim_ws(line.substr(start)));
            break;
        }
        fields.push_back(trim_ws(line.substr(start, tab - start)));
        start = tab + 1;
    }
    return fields;
}

std::vector<RawQuery> parse_qrels_file(const std::filesystem::path& qrels_path) {
    std::ifstream ifs(qrels_path);
    if (!ifs) {
        throw std::runtime_error("Cannot open qrels file: " + qrels_path.string());
    }

    std::vector<RawQuery> queries;
    std::unordered_map<std::string, std::size_t> qid_to_idx;

    std::string line;
    std::size_t line_no = 0;
    while (std::getline(ifs, line)) {
        ++line_no;
        const std::string cleaned = trim_ws(line);
        if (cleaned.empty() || cleaned[0] == '#') {
            continue;
        }

        const auto fields = split_tabs(cleaned);
        if (fields.size() == 3 && fields[0] == "Q") {
            const std::string& qid = fields[1];
            const std::string& qtext = fields[2];
            if (qid.empty() || qtext.empty()) {
                throw std::runtime_error("Invalid Q line at line " + std::to_string(line_no));
            }
            if (!qid_to_idx.contains(qid)) {
                qid_to_idx[qid] = queries.size();
                queries.push_back(RawQuery{qid, qtext, {}});
            } else {
                queries[qid_to_idx[qid]].query_text = qtext;
            }
        } else if (fields.size() == 4 && fields[0] == "R") {
            const std::string& qid = fields[1];
            const std::string& target = fields[2];
            double grade = 0.0;
            try {
                grade = std::stod(fields[3]);
            } catch (...) {
                throw std::runtime_error("Invalid relevance grade at line " + std::to_string(line_no));
            }
            const auto it = qid_to_idx.find(qid);
            if (it == qid_to_idx.end()) {
                throw std::runtime_error(
                    "Judgment references unknown query_id '" + qid + "' at line " + std::to_string(line_no));
            }
            queries[it->second].judgments.emplace_back(target, grade);
        } else if (fields.size() == 3 && fields[0] != "Q" && fields[0] != "R") {
            // Simple 3-column TSV fallback: <query_text>\t<doc_target>\t<grade>
            const std::string& qtext = fields[0];
            const std::string& target = fields[1];
            double grade = 0.0;
            try {
                grade = std::stod(fields[2]);
            } catch (...) {
                throw std::runtime_error("Invalid relevance grade at line " + std::to_string(line_no));
            }
            auto it = qid_to_idx.find(qtext);
            if (it == qid_to_idx.end()) {
                qid_to_idx[qtext] = queries.size();
                queries.push_back(RawQuery{qtext, qtext, {}});
                it = qid_to_idx.find(qtext);
            }
            queries[it->second].judgments.emplace_back(target, grade);
        } else {
            throw std::runtime_error("Unrecognized qrels format at line " + std::to_string(line_no));
        }
    }

    if (queries.empty()) {
        throw std::runtime_error("No queries found in qrels file: " + qrels_path.string());
    }
    return queries;
}

std::optional<core::DocumentId> resolve_doc_target(
    const std::string& target,
    const std::vector<DocumentRecord>& docs) {
    for (const auto& doc : docs) {
        if (doc.path == target ||
            std::filesystem::path(doc.path).filename().string() == target ||
            doc.title == target) {
            return doc.doc_id;
        }
    }
    const std::string norm_target = core::TextAnalyzer::normalize_for_matching(target);
    for (const auto& doc : docs) {
        if (core::TextAnalyzer::normalize_for_matching(doc.title) == norm_target) {
            return doc.doc_id;
        }
    }
    return std::nullopt;
}

std::vector<core::DocumentId> extract_doc_ids(const std::vector<core::RankedDocument>& ranked) {
    std::vector<core::DocumentId> ids;
    ids.reserve(ranked.size());
    for (const auto& item : ranked) {
        ids.push_back(item.doc_id);
    }
    return ids;
}

std::vector<core::DocumentId> rank_bm25_docs(
    const core::InvertedIndex& index,
    const std::vector<std::string>& query_tokens,
    double k1,
    double b) {
    const std::vector<double> scores = index.score_bm25(query_tokens, k1, b);
    std::vector<core::DocumentId> docs;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (scores[i] > 0.0) {
            docs.push_back(static_cast<core::DocumentId>(i));
        }
    }
    std::sort(docs.begin(), docs.end(), [&](core::DocumentId a, core::DocumentId c) {
        if (scores[a] != scores[c]) {
            return scores[a] > scores[c];
        }
        return a < c;
    });
    return docs;
}

} // namespace

EvalService::EvalService(
    const ICatalogRepository& catalog_repo,
    const IIndexStore& index_store,
    const ISnapshotManager& snapshot_manager)
    : catalog_repo_(catalog_repo),
      index_store_(index_store),
      snapshot_manager_(snapshot_manager) {}

EvalReport EvalService::evaluate(
    const std::filesystem::path& alethia_dir,
    const std::filesystem::path& qrels_path,
    const EvalOptions& options) const {
    if (options.cutoff_k == 0) {
        throw std::invalid_argument("cutoff_k must be positive");
    }

    const auto snapshot_id = snapshot_manager_.resolve_current(alethia_dir);
    if (!snapshot_id.has_value()) {
        throw std::runtime_error("No active index found in: " + alethia_dir.string());
    }
    const std::filesystem::path snap_dir = snapshot_manager_.snapshot_dir(alethia_dir, *snapshot_id);
    const LoadedIndex loaded = index_store_.load_binary_index(snap_dir / "index.bin", *snapshot_id);
    const std::vector<DocumentRecord> docs = catalog_repo_.list_documents(snap_dir / "catalog.sqlite");

    const std::vector<RawQuery> raw_queries = parse_qrels_file(qrels_path);
    const core::TextAnalyzer analyzer(options.analyzer_config);

    struct Accumulator {
        std::string name;
        double sum_p_at_k = 0.0;
        std::vector<double> aps;
        double sum_ndcg_at_k = 0.0;
    };

    std::vector<Accumulator> accs = {
        {"TF-IDF (lambda=1)", 0.0, {}, 0.0},
        {"BM25", 0.0, {}, 0.0},
        {"Global PageRank", 0.0, {}, 0.0},
        {"Alethia Personalized", 0.0, {}, 0.0},
    };

    std::size_t evaluated_queries = 0;
    for (const RawQuery& rq : raw_queries) {
        std::unordered_set<core::DocumentId> relevant_binary;
        std::unordered_map<core::DocumentId, double> grades;

        for (const auto& [target, grade] : rq.judgments) {
            const auto doc_id = resolve_doc_target(target, docs);
            if (!doc_id.has_value()) {
                throw std::runtime_error("Document target not found in catalog: " + target);
            }
            if (grade > 0.0) {
                relevant_binary.insert(*doc_id);
                grades[*doc_id] = grade;
            }
        }

        const std::vector<std::string> q_tokens = analyzer.analyze(rq.query_text);

        const auto tfidf_rank = extract_doc_ids(
            core::rank_query(loaded.index, loaded.graph, q_tokens, core::RankingOptions{options.alpha, 1.0, options.eps, false}).results);
        const auto bm25_rank = rank_bm25_docs(loaded.index, q_tokens, options.bm25_k1, options.bm25_b);
        const auto global_pr_rank = extract_doc_ids(
            core::rank_query(loaded.index, loaded.graph, q_tokens, core::RankingOptions{options.alpha, 0.0, options.eps, true}).results);
        const auto personalized_rank = extract_doc_ids(
            core::rank_query(loaded.index, loaded.graph, q_tokens, core::RankingOptions{options.alpha, options.lambda, options.eps, false}).results);

        const std::vector<std::vector<core::DocumentId>> rankings = {
            tfidf_rank,
            bm25_rank,
            global_pr_rank,
            personalized_rank,
        };

        for (std::size_t m = 0; m < rankings.size(); ++m) {
            accs[m].sum_p_at_k += core::precision_at_k(rankings[m], relevant_binary, options.cutoff_k);
            accs[m].aps.push_back(core::average_precision(rankings[m], relevant_binary));
            accs[m].sum_ndcg_at_k += core::ndcg_at_k(rankings[m], grades, options.cutoff_k);
        }
        ++evaluated_queries;
    }

    EvalReport report;
    report.snapshot_id = *snapshot_id;
    report.num_queries = evaluated_queries;
    report.cutoff_k = options.cutoff_k;
    report.models.reserve(accs.size());

    for (const auto& acc : accs) {
        report.models.push_back(ModelEvalResult{
            acc.name,
            acc.sum_p_at_k / static_cast<double>(evaluated_queries),
            core::mean_average_precision(acc.aps),
            acc.sum_ndcg_at_k / static_cast<double>(evaluated_queries),
        });
    }

    return report;
}

} // namespace alethia::services
