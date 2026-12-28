#include "alethia/core/document_graph.hpp"
#include "alethia/core/inverted_index.hpp"
#include "alethia/core/metrics.hpp"
#include "alethia/core/pagerank.hpp"
#include "alethia/core/ranker.hpp"
#include "alethia/core/text_analyzer.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using namespace alethia::core;

std::vector<std::vector<std::string>> section11_docs() {
    return {
        {"matrix", "spectral", "radius"},
        {"matrix", "graph", "pagerank"},
        {"graph", "pagerank", "web"},
    };
}

double l1_norm(const std::vector<double>& a, const std::vector<double>& b) {
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        sum += std::abs(a[i] - b[i]);
    }
    return sum;
}

TEST(Section11ReferenceTest, SimilaritiesAndGraphStructure) {
    const auto docs = section11_docs();
    const auto index = InvertedIndex::build(docs);

    ASSERT_EQ(index.num_docs(), 3U);

    // Verify sigma_12 and sigma_23 directly via score_lexical with each doc as query,
    // and check the induced 1-nearest-neighbor transition matrix Q (k=1, beta=0).
    const auto sim_from_d1 = index.score_lexical(docs[0]);
    const auto sim_from_d2 = index.score_lexical(docs[1]);

    EXPECT_NEAR(sim_from_d1[1], 0.1458, 1e-4); // sigma_12
    EXPECT_NEAR(sim_from_d1[2], 0.0, 1e-12);   // sigma_13
    EXPECT_NEAR(sim_from_d2[2], 0.3778, 1e-4); // sigma_23

    const auto q = build_document_graph(index, GraphBuildOptions{1, 0.0});
    ASSERT_EQ(q.num_docs, 3U);
    EXPECT_EQ(q.dangling_count(), 0U);
    EXPECT_EQ(q.nnz(), 3U);

    // Column 0 (D1) -> D2 (index 1)
    ASSERT_EQ(q.columns[0].size(), 1U);
    EXPECT_EQ(q.columns[0][0].row, 1U);
    EXPECT_NEAR(q.columns[0][0].value, 1.0, 1e-12);

    // Column 1 (D2) -> D3 (index 2)
    ASSERT_EQ(q.columns[1].size(), 1U);
    EXPECT_EQ(q.columns[1][0].row, 2U);
    EXPECT_NEAR(q.columns[1][0].value, 1.0, 1e-12);

    // Column 2 (D3) -> D2 (index 1)
    ASSERT_EQ(q.columns[2].size(), 1U);
    EXPECT_EQ(q.columns[2][0].row, 1U);
    EXPECT_NEAR(q.columns[2][0].value, 1.0, 1e-12);
}

TEST(Section11ReferenceTest, UniformTeleportationExactSolution) {
    const auto index = InvertedIndex::build(section11_docs());
    const auto q = build_document_graph(index, GraphBuildOptions{1, 0.0});

    const std::vector<double> v_uniform(3, 1.0 / 3.0);
    const auto pr = compute_personalized_pagerank(q, v_uniform, PageRankOptions{0.85, 1e-8, 10000});

    EXPECT_NEAR(pr.r[0], 1.0 / 20.0, 1e-4);
    EXPECT_NEAR(pr.r[1], 18.0 / 37.0, 1e-4);
    EXPECT_NEAR(pr.r[2], 343.0 / 740.0, 1e-4);
}

TEST(Section11ReferenceTest, PersonalizedQueryPagerankAndFusion) {
    const auto index = InvertedIndex::build(section11_docs());
    const auto q = build_document_graph(index, GraphBuildOptions{1, 0.0});

    const std::vector<std::string> query = {"pagerank"};
    const auto s = index.score_lexical(query);
    ASSERT_EQ(s.size(), 3U);
    EXPECT_NEAR(s[0], 0.0, 1e-12);
    EXPECT_NEAR(s[1], 0.5774, 1e-4);
    EXPECT_NEAR(s[2], 0.3272, 1e-4);

    const auto ranked = rank_query(index, q, query, RankingOptions{0.85, 0.7, 1e-8, false});

    EXPECT_NEAR(ranked.pagerank.r[0], 0.0, 1e-12);
    EXPECT_NEAR(ranked.pagerank.r[1], 0.5112, 1e-4);
    EXPECT_NEAR(ranked.pagerank.r[2], 0.4888, 1e-4);

    ASSERT_EQ(ranked.results.size(), 2U);
    EXPECT_EQ(ranked.results[0].doc_id, 1U); // D2
    EXPECT_NEAR(ranked.results[0].score, 1.0000, 1e-4);
    EXPECT_EQ(ranked.results[1].doc_id, 2U); // D3
    EXPECT_NEAR(ranked.results[1].score, 0.6835, 1e-4);

    // Verify D1 is absent from R(q)
    for (const auto& item : ranked.results) {
        EXPECT_NE(item.doc_id, 0U);
    }
}

TEST(MathematicalPropertiesTest, SimplexNonNegativeAndSumOneWithDanglingNodes) {
    // 4 documents: doc 3 has unique terms so it is dangling when k=1, beta=0.
    const std::vector<std::vector<std::string>> docs = {
        {"alpha", "beta", "gamma"},
        {"alpha", "beta", "delta"},
        {"delta", "epsilon"},
        {"unique", "isolated"},
    };
    const auto index = InvertedIndex::build(docs);
    const auto q = build_document_graph(index, GraphBuildOptions{1, 0.0});
    EXPECT_GE(q.dangling_count(), 1U);

    const std::vector<double> v = {0.5, 0.25, 0.25, 0.0};
    const auto pr = compute_personalized_pagerank(q, v, PageRankOptions{0.85, 1e-10, 10000});

    double sum = 0.0;
    for (double val : pr.r) {
        EXPECT_GE(val, 0.0);
        sum += val;
    }
    EXPECT_NEAR(sum, 1.0, 1e-9);
}

TEST(MathematicalPropertiesTest, ErrorBoundProposition79) {
    const auto index = InvertedIndex::build(section11_docs());
    const auto q = build_document_graph(index, GraphBuildOptions{1, 0.0});
    const std::vector<double> v_uniform(3, 1.0 / 3.0);
    const std::vector<double> r_exact = {1.0 / 20.0, 18.0 / 37.0, 343.0 / 740.0};

    constexpr double alpha = 0.85;
    constexpr double eps = 1e-6;
    const auto pr = compute_personalized_pagerank(q, v_uniform, PageRankOptions{alpha, eps, 10000});

    const double actual_err = l1_norm(pr.r, r_exact);
    EXPECT_LE(actual_err, pr.error_bound + 1e-12);
    EXPECT_LE(actual_err, eps);

    // Proposition 7.9 a priori bound: n >= ceil(ln(eps/2) / ln(alpha)) = 90
    // guarantees ||x^(n) - r||_1 <= eps (Section 7.5).
    const std::size_t apriori = pagerank_apriori_iterations(alpha, eps);
    EXPECT_EQ(apriori, 90U);
    const auto pr_apriori = compute_personalized_pagerank(q, v_uniform, PageRankOptions{alpha, 1e-15, apriori});
    EXPECT_LE(l1_norm(pr_apriori.r, r_exact), eps);
}

TEST(MathematicalPropertiesTest, StabilityProposition78) {
    const auto index = InvertedIndex::build(section11_docs());
    const auto q = build_document_graph(index, GraphBuildOptions{1, 0.0});

    constexpr double alpha = 0.85;
    constexpr double eps = 1e-11;

    const std::vector<double> v1 = {0.2, 0.5, 0.3};
    const std::vector<double> v2 = {0.25, 0.45, 0.3};

    const auto pr1 = compute_personalized_pagerank(q, v1, PageRankOptions{alpha, eps, 10000});
    const auto pr2 = compute_personalized_pagerank(q, v2, PageRankOptions{alpha, eps, 10000});

    const double lhs = l1_norm(pr1.r, pr2.r);
    const double rhs = l1_norm(v1, v2) / (1.0 - alpha);
    EXPECT_LE(lhs, rhs + 1e-9);
}

TEST(MathematicalPropertiesTest, LambdaOneMatchesPureTfIdfRanking) {
    const std::vector<std::vector<std::string>> docs = {
        {"pagerank", "graph", "matrix", "web", "eigenvalue"},
        {"pagerank", "pagerank", "matrix"},
        {"pagerank", "graph", "spectral", "radius"},
        {"unrelated", "topic"},
    };
    const auto index = InvertedIndex::build(docs);
    const auto q = build_document_graph(index, GraphBuildOptions{2, 0.0});

    const std::vector<std::string> query = {"pagerank", "matrix"};
    const auto s = index.score_lexical(query);
    const auto ranked = rank_query(index, q, query, RankingOptions{0.85, 1.0, 1e-8, false});

    std::vector<DocumentId> tfidf_order;
    for (DocumentId i = 0; i < docs.size(); ++i) {
        if (s[i] > 0.0) {
            tfidf_order.push_back(i);
        }
    }
    std::sort(tfidf_order.begin(), tfidf_order.end(), [&](DocumentId a, DocumentId b) {
        if (s[a] != s[b]) {
            return s[a] > s[b];
        }
        return a < b;
    });

    ASSERT_EQ(ranked.results.size(), tfidf_order.size());
    for (std::size_t idx = 0; idx < tfidf_order.size(); ++idx) {
        EXPECT_EQ(ranked.results[idx].doc_id, tfidf_order[idx]);
    }
}

TEST(DocumentGraphTest, CitationsAndTieBreakingByIndex) {
    // D0 shares t1 with D1 and t2 with D2 symmetrically (df(t1)=df(t2)=2 < N=3),
    // so sigma(0,1) == sigma(0,2) > 0 and sigma(1,2) == 0.
    // With k=1, D0 must pick D1 (smaller index) over D2.
    // With citation D2 -> D0 and beta=1.0, column 2 gains edge to D0.
    const std::vector<std::vector<std::string>> docs = {
        {"t1", "t2"},
        {"t1", "x"},
        {"t2", "y"},
    };
    const auto index = InvertedIndex::build(docs);
    const std::vector<CitationEdge> citations = {{2, 0}};
    const auto q = build_document_graph(index, GraphBuildOptions{1, 1.0}, citations);

    ASSERT_EQ(q.columns[0].size(), 1U);
    EXPECT_EQ(q.columns[0][0].row, 1U); // tie broken in favor of doc 1 < doc 2

    ASSERT_EQ(q.columns[2].size(), 1U); // D0 from both similarity (N_1(2)={0}) and citation (2->0)
    EXPECT_EQ(q.columns[2][0].row, 0U);
    EXPECT_NEAR(q.columns[2][0].value, 1.0, 1e-12);
}

TEST(TextAnalyzerTest, SharedFrenchEnglishNormalizationAndStemming) {
    const TextAnalyzer analyzer;
    const auto doc_tokens = analyzer.analyze("Les équations différentielles et l'algorithme PageRank!");
    const auto query_tokens = analyzer.analyze("equation algorithme pagerank");

    ASSERT_FALSE(doc_tokens.empty());
    ASSERT_EQ(query_tokens.size(), 3U);

    // Every query stem must appear in doc_tokens (accent folding + Snowball consistency)
    for (const auto& qt : query_tokens) {
        EXPECT_NE(std::find(doc_tokens.begin(), doc_tokens.end(), qt), doc_tokens.end())
            << "Missing query stem: " << qt;
    }

    // Stop words ("les", "et", "l") must be removed
    EXPECT_EQ(std::find(doc_tokens.begin(), doc_tokens.end(), "les"), doc_tokens.end());
    EXPECT_EQ(std::find(doc_tokens.begin(), doc_tokens.end(), "et"), doc_tokens.end());

    // NFD decomposed accents from PDFs (e.g., e + U+0301) must match NFC/ASCII queries.
    const auto nfd_tokens = analyzer.analyze("expe\xCC\x81rience probabilite\xCC\x81");
    const auto ascii_tokens = analyzer.analyze("experience probabilite");
    EXPECT_EQ(nfd_tokens, ascii_tokens);
}

TEST(MetricsAndBm25Test, PrecisionMapNdcgAndBm25) {
    const std::vector<DocumentId> ranked = {2, 0, 1, 3};
    const std::unordered_set<DocumentId> rel = {0, 2};
    const std::unordered_map<DocumentId, double> grades = {{2, 2.0}, {0, 1.0}};

    EXPECT_NEAR(precision_at_k(ranked, rel, 2), 1.0, 1e-12);
    EXPECT_NEAR(precision_at_k(ranked, rel, 4), 0.5, 1e-12);
    EXPECT_NEAR(average_precision(ranked, rel), 1.0, 1e-12);
    EXPECT_NEAR(ndcg_at_k(ranked, grades, 2), 1.0, 1e-12);

    const auto index = InvertedIndex::build(section11_docs());
    const auto bm25 = index.score_bm25({"pagerank"});
    EXPECT_EQ(bm25[0], 0.0);
    EXPECT_GT(bm25[1], 0.0);
    EXPECT_GT(bm25[2], 0.0);
}

} // namespace
