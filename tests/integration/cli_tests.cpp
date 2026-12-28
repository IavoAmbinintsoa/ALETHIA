#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

class TempDirGuard {
public:
    explicit TempDirGuard(const std::string& prefix) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
        std::filesystem::create_directories(path_);
    }

    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

struct CommandResult {
    int exit_code = -1;
    std::string stdout_str;
    std::string stderr_str;
};

CommandResult run_cli(const std::vector<std::string>& args) {
    int out_pipe[2];
    int err_pipe[2];
    if (::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0) {
        throw std::runtime_error("pipe() failed");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        throw std::runtime_error("fork() failed");
    }
    if (pid == 0) {
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);

        std::vector<std::string> owned = args;
        std::vector<char*> argv;
        argv.reserve(owned.size() + 1);
        for (auto& s : owned) {
            argv.push_back(s.data());
        }
        argv.push_back(nullptr);
        ::execv(ALETHIA_BIN_PATH, argv.data());
        ::_exit(127);
    }

    ::close(out_pipe[1]);
    ::close(err_pipe[1]);

    auto read_all = [](int fd) {
        std::string res;
        char buf[4096];
        ssize_t n = 0;
        while ((n = ::read(fd, buf, sizeof(buf))) > 0) {
            res.append(buf, static_cast<std::size_t>(n));
        }
        ::close(fd);
        return res;
    };

    CommandResult result;
    result.stdout_str = read_all(out_pipe[0]);
    result.stderr_str = read_all(err_pipe[0]);

    int status = 0;
    ::waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
    }
    return result;
}

TEST(CliEndToEndTest, IndexStatusSearchAndExitCodesOnRealPdf) {
    TempDirGuard tmp("alethia_cli_e2e");
    const auto corpus_dir = tmp.path() / "docs_corpus";
    const auto index_dir = tmp.path() / ".alethia";
    std::filesystem::create_directories(corpus_dir);

    // Copy the real 11-page math paper and add a second distinct PDF so N = 2 (df_t < N).
    const std::filesystem::path real_pdf =
        std::filesystem::path(ALETHIA_SOURCE_DIR) / "docs/adr/pagerank_search_engine-2.pdf";
    ASSERT_TRUE(std::filesystem::exists(real_pdf));
    std::filesystem::copy_file(real_pdf, corpus_dir / "pagerank_paper.pdf");
    {
        const std::string body = "BT /F1 12 Tf 72 720 Td (Linear algebra notes on matrices.) Tj ET\n";
        std::ostringstream pdf;
        pdf << "%PDF-1.4\n"
            << "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"
            << "2 0 obj\n<< /Type /Pages /Kids [ 4 0 R ] /Count 1 >>\nendobj\n"
            << "3 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n"
            << "4 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents 5 0 R >>\nendobj\n"
            << "5 0 obj\n<< /Length " << body.size() << " >>\nstream\n" << body << "endstream\nendobj\n";
        std::ofstream ofs(corpus_dir / "notes.pdf", std::ios::binary);
        ofs << pdf.str() << "trailer\n<< /Root 1 0 R >>\n%%EOF\n";
    }

    // 1. CLI usage error -> exit code 2
    const auto bad_args = run_cli({ALETHIA_BIN_PATH, "search", "query", "--alpha", "1.5"});
    EXPECT_EQ(bad_args.exit_code, 2);
    EXPECT_TRUE(bad_args.stdout_str.empty());
    EXPECT_FALSE(bad_args.stderr_str.empty());

    // 2. Runtime error (status on missing index) -> exit code 1
    const auto missing_idx = run_cli({ALETHIA_BIN_PATH, "status", "-d", index_dir.string()});
    EXPECT_EQ(missing_idx.exit_code, 1);
    EXPECT_TRUE(missing_idx.stdout_str.empty());
    EXPECT_FALSE(missing_idx.stderr_str.empty());

    // 3. Index real PDFs -> exit code 0
    const auto idx_res =
        run_cli({ALETHIA_BIN_PATH, "index", corpus_dir.string(), "-d", index_dir.string()});
    EXPECT_EQ(idx_res.exit_code, 0) << idx_res.stderr_str;
    EXPECT_NE(idx_res.stdout_str.find("Documents:      2"), std::string::npos);
    EXPECT_NE(idx_res.stdout_str.find("Pages:          12"), std::string::npos);

    // 4. Status -> exit code 0
    const auto status_res = run_cli({ALETHIA_BIN_PATH, "status", "-d", index_dir.string()});
    EXPECT_EQ(status_res.exit_code, 0) << status_res.stderr_str;
    EXPECT_NE(status_res.stdout_str.find("Documents:       2"), std::string::npos);
    EXPECT_NE(status_res.stdout_str.find("Pages:           12"), std::string::npos);

    // 5. Search -> exit code 0, outputs title, page, excerpt, score
    const auto search_res =
        run_cli({ALETHIA_BIN_PATH, "search", "worked example", "-d", index_dir.string()});
    EXPECT_EQ(search_res.exit_code, 0) << search_res.stderr_str;
    EXPECT_NE(search_res.stdout_str.find("score:"), std::string::npos);
    EXPECT_NE(search_res.stdout_str.find("Page:"), std::string::npos);
    EXPECT_NE(search_res.stdout_str.find("Excerpt:"), std::string::npos);

    // 6. Eval -> exit code 0, prints comparison table for all 4 models
    const auto qrels_path = tmp.path() / "qrels.tsv";
    {
        std::ofstream qfs(qrels_path);
        qfs << "Q\tq1\tpersonalized pagerank teleportation\n"
            << "R\tq1\tpagerank_paper.pdf\t2\n"
            << "Q\tq2\tlinear algebra matrices\n"
            << "R\tq2\tnotes.pdf\t2\n";
    }
    const auto eval_res = run_cli(
        {ALETHIA_BIN_PATH, "eval", qrels_path.string(), "-k", "2", "-d", index_dir.string()});
    EXPECT_EQ(eval_res.exit_code, 0) << eval_res.stderr_str;
    EXPECT_NE(eval_res.stdout_str.find("TF-IDF (lambda=1)"), std::string::npos);
    EXPECT_NE(eval_res.stdout_str.find("BM25"), std::string::npos);
    EXPECT_NE(eval_res.stdout_str.find("Global PageRank"), std::string::npos);
    EXPECT_NE(eval_res.stdout_str.find("Alethia Personalized"), std::string::npos);
    EXPECT_NE(eval_res.stdout_str.find("P@2"), std::string::npos);
    EXPECT_NE(eval_res.stdout_str.find("MAP"), std::string::npos);
    EXPECT_NE(eval_res.stdout_str.find("nDCG@2"), std::string::npos);

    // 7. Eval JSON output & missing qrels error code 1
    const auto eval_json = run_cli(
        {ALETHIA_BIN_PATH, "eval", qrels_path.string(), "-k", "2", "-d", index_dir.string(), "--json"});
    EXPECT_EQ(eval_json.exit_code, 0) << eval_json.stderr_str;
    EXPECT_NE(eval_json.stdout_str.find("\"models\""), std::string::npos);

    const auto eval_missing = run_cli(
        {ALETHIA_BIN_PATH, "eval", (tmp.path() / "missing.tsv").string(), "-d", index_dir.string()});
    EXPECT_EQ(eval_missing.exit_code, 1);
    EXPECT_FALSE(eval_missing.stderr_str.empty());
}

} // namespace
