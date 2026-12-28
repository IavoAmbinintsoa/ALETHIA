#include "alethia/adapters/sqlite_catalog.hpp"

#include <sqlite3.h>

#include <filesystem>
#include <stdexcept>
#include <string>

namespace alethia::adapters {
namespace {

class SqliteDb {
public:
    SqliteDb(const std::filesystem::path& path, int flags) {
        if (sqlite3_open_v2(path.c_str(), &db_, flags, nullptr) != SQLITE_OK) {
            const std::string err = db_ ? sqlite3_errmsg(db_) : "sqlite3_open_v2 failed";
            if (db_) {
                sqlite3_close(db_);
                db_ = nullptr;
            }
            throw std::runtime_error("SQLite open error (" + path.string() + "): " + err);
        }
    }

    ~SqliteDb() {
        if (db_ != nullptr) {
            sqlite3_close(db_);
        }
    }

    SqliteDb(const SqliteDb&) = delete;
    SqliteDb& operator=(const SqliteDb&) = delete;

    void exec(const char* sql) const {
        char* errmsg = nullptr;
        if (sqlite3_exec(db_, sql, nullptr, nullptr, &errmsg) != SQLITE_OK) {
            const std::string msg = errmsg ? errmsg : "sqlite3_exec error";
            sqlite3_free(errmsg);
            throw std::runtime_error("SQLite exec error: " + msg);
        }
    }

    [[nodiscard]] sqlite3* get() const noexcept { return db_; }

private:
    sqlite3* db_ = nullptr;
};

class SqliteStmt {
public:
    SqliteStmt(sqlite3* db, const char* sql) : db_(db) {
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            throw std::runtime_error(std::string("SQLite prepare error: ") + sqlite3_errmsg(db_));
        }
    }

    ~SqliteStmt() {
        if (stmt_ != nullptr) {
            sqlite3_finalize(stmt_);
        }
    }

    SqliteStmt(const SqliteStmt&) = delete;
    SqliteStmt& operator=(const SqliteStmt&) = delete;

    void bind_text(int idx, const std::string& val) const {
        if (sqlite3_bind_text(stmt_, idx, val.data(), static_cast<int>(val.size()), SQLITE_TRANSIENT) !=
            SQLITE_OK) {
            throw std::runtime_error(std::string("SQLite bind_text error: ") + sqlite3_errmsg(db_));
        }
    }

    void bind_int64(int idx, std::int64_t val) const {
        if (sqlite3_bind_int64(stmt_, idx, val) != SQLITE_OK) {
            throw std::runtime_error(std::string("SQLite bind_int64 error: ") + sqlite3_errmsg(db_));
        }
    }

    void reset() const {
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
    }

    bool step_row() const {
        const int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW) {
            return true;
        }
        if (rc == SQLITE_DONE) {
            return false;
        }
        throw std::runtime_error(std::string("SQLite step error: ") + sqlite3_errmsg(db_));
    }

    void step_done() const {
        if (step_row()) {
            throw std::runtime_error("Unexpected row returned from non-query SQLite statement");
        }
    }

    [[nodiscard]] std::int64_t col_int64(int col) const noexcept {
        return sqlite3_column_int64(stmt_, col);
    }

    [[nodiscard]] std::string col_text(int col) const {
        const auto* ptr = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, col));
        const int bytes = sqlite3_column_bytes(stmt_, col);
        if (ptr == nullptr || bytes <= 0) {
            return {};
        }
        return std::string(ptr, static_cast<std::size_t>(bytes));
    }

private:
    sqlite3* db_ = nullptr;
    sqlite3_stmt* stmt_ = nullptr;
};

} // namespace

void SqliteCatalogRepository::write_catalog(
    const std::filesystem::path& catalog_path,
    const std::string& snapshot_id,
    const std::vector<services::DocumentRecord>& documents,
    const std::vector<services::PageRecord>& pages) const {
    std::filesystem::create_directories(catalog_path.parent_path());
    std::error_code ec;
    std::filesystem::remove(catalog_path, ec);

    SqliteDb db(catalog_path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
    db.exec("PRAGMA foreign_keys = ON;");
    db.exec("PRAGMA synchronous = NORMAL;");
    db.exec(
        "CREATE TABLE metadata ("
        "  key TEXT PRIMARY KEY,"
        "  value TEXT NOT NULL"
        ");"
        "CREATE TABLE documents ("
        "  doc_id INTEGER PRIMARY KEY,"
        "  path TEXT NOT NULL UNIQUE,"
        "  title TEXT NOT NULL,"
        "  page_count INTEGER NOT NULL,"
        "  file_size INTEGER NOT NULL,"
        "  mtime_ns INTEGER NOT NULL"
        ");"
        "CREATE TABLE pages ("
        "  doc_id INTEGER NOT NULL,"
        "  page_number INTEGER NOT NULL,"
        "  text TEXT NOT NULL,"
        "  PRIMARY KEY (doc_id, page_number),"
        "  FOREIGN KEY (doc_id) REFERENCES documents(doc_id) ON DELETE CASCADE"
        ");");

    db.exec("BEGIN IMMEDIATE;");
    try {
        {
            SqliteStmt meta_stmt(db.get(), "INSERT INTO metadata (key, value) VALUES (?1, ?2);");
            meta_stmt.bind_text(1, "snapshot_id");
            meta_stmt.bind_text(2, snapshot_id);
            meta_stmt.step_done();
        }
        {
            SqliteStmt doc_stmt(
                db.get(),
                "INSERT INTO documents (doc_id, path, title, page_count, file_size, mtime_ns) "
                "VALUES (?1, ?2, ?3, ?4, ?5, ?6);");
            for (const auto& doc : documents) {
                doc_stmt.reset();
                doc_stmt.bind_int64(1, static_cast<std::int64_t>(doc.doc_id));
                doc_stmt.bind_text(2, doc.path);
                doc_stmt.bind_text(3, doc.title);
                doc_stmt.bind_int64(4, static_cast<std::int64_t>(doc.page_count));
                doc_stmt.bind_int64(5, doc.file_size);
                doc_stmt.bind_int64(6, doc.mtime_ns);
                doc_stmt.step_done();
            }
        }
        {
            SqliteStmt page_stmt(
                db.get(),
                "INSERT INTO pages (doc_id, page_number, text) VALUES (?1, ?2, ?3);");
            for (const auto& page : pages) {
                page_stmt.reset();
                page_stmt.bind_int64(1, static_cast<std::int64_t>(page.doc_id));
                page_stmt.bind_int64(2, static_cast<std::int64_t>(page.page_number));
                page_stmt.bind_text(3, page.text);
                page_stmt.step_done();
            }
        }
        db.exec("COMMIT;");
    } catch (...) {
        try {
            db.exec("ROLLBACK;");
        } catch (...) {
        }
        throw;
    }
}

std::optional<services::DocumentRecord> SqliteCatalogRepository::get_document(
    const std::filesystem::path& catalog_path,
    core::DocumentId doc_id) const {
    SqliteDb db(catalog_path, SQLITE_OPEN_READONLY);
    SqliteStmt stmt(
        db.get(),
        "SELECT doc_id, path, title, page_count, file_size, mtime_ns "
        "FROM documents WHERE doc_id = ?1;");
    stmt.bind_int64(1, static_cast<std::int64_t>(doc_id));
    if (!stmt.step_row()) {
        return std::nullopt;
    }
    return services::DocumentRecord{
        static_cast<core::DocumentId>(stmt.col_int64(0)),
        stmt.col_text(1),
        stmt.col_text(2),
        static_cast<std::uint32_t>(stmt.col_int64(3)),
        stmt.col_int64(4),
        stmt.col_int64(5),
    };
}

std::vector<services::DocumentRecord> SqliteCatalogRepository::list_documents(
    const std::filesystem::path& catalog_path) const {
    SqliteDb db(catalog_path, SQLITE_OPEN_READONLY);
    SqliteStmt stmt(
        db.get(),
        "SELECT doc_id, path, title, page_count, file_size, mtime_ns "
        "FROM documents ORDER BY doc_id ASC;");
    std::vector<services::DocumentRecord> out;
    while (stmt.step_row()) {
        out.push_back(services::DocumentRecord{
            static_cast<core::DocumentId>(stmt.col_int64(0)),
            stmt.col_text(1),
            stmt.col_text(2),
            static_cast<std::uint32_t>(stmt.col_int64(3)),
            stmt.col_int64(4),
            stmt.col_int64(5),
        });
    }
    return out;
}

std::vector<services::PageRecord> SqliteCatalogRepository::get_document_pages(
    const std::filesystem::path& catalog_path,
    core::DocumentId doc_id) const {
    SqliteDb db(catalog_path, SQLITE_OPEN_READONLY);
    SqliteStmt stmt(
        db.get(),
        "SELECT doc_id, page_number, text FROM pages "
        "WHERE doc_id = ?1 ORDER BY page_number ASC;");
    stmt.bind_int64(1, static_cast<std::int64_t>(doc_id));
    std::vector<services::PageRecord> out;
    while (stmt.step_row()) {
        out.push_back(services::PageRecord{
            static_cast<core::DocumentId>(stmt.col_int64(0)),
            static_cast<std::uint32_t>(stmt.col_int64(1)),
            stmt.col_text(2),
        });
    }
    return out;
}

} // namespace alethia::adapters
