#include "db/upload_status_manager.h"

#include <sqlite3.h>
#include <stdexcept>

namespace data_upload {

void UploadStatusManager::CloseDb::operator()(sqlite3* db) const {
    sqlite3_close(db);
}

UploadStatusManager::UploadStatusManager(const std::filesystem::path& path) {
    if (path.empty()) return;
    sqlite3* db = nullptr;
    const auto result = sqlite3_open_v2(path.c_str(), &db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    db_.reset(db);
    if (result != SQLITE_OK || !db) {
        throw std::runtime_error("Cannot open SQLite upload status database: " + path.string());
    }
    sqlite3_busy_timeout(db, 5000);
    const auto created = sqlite3_exec(db, R"(
        CREATE TABLE IF NOT EXISTS uploads (
            destination_id TEXT NOT NULL,
            source TEXT NOT NULL,
            relative_path TEXT NOT NULL,
            size_bytes INTEGER NOT NULL,
            mtime_ns INTEGER NOT NULL,
            status TEXT NOT NULL,
            updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            PRIMARY KEY (destination_id, source, relative_path)
        )
    )", nullptr, nullptr, nullptr);
    if (created != SQLITE_OK) throw std::runtime_error("Cannot initialize upload status database");
}

UploadStatusManager::~UploadStatusManager() = default;

void UploadStatusManager::update(const std::string& destination_id, const File& file,
                                 FileSnapshot snapshot, const std::string& status) const {
    if (!db_) return;
    sqlite3_stmt* raw = nullptr;
    const auto prepared = sqlite3_prepare_v2(db_.get(), R"(
        INSERT INTO uploads(destination_id, source, relative_path, size_bytes, mtime_ns, status)
        VALUES (?, ?, ?, ?, ?, ?)
        ON CONFLICT(destination_id, source, relative_path) DO UPDATE SET
            status = excluded.status, size_bytes = excluded.size_bytes, mtime_ns = excluded.mtime_ns,
            updated_at = CURRENT_TIMESTAMP
    )", -1, &raw, nullptr);
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(raw, sqlite3_finalize);
    if (prepared != SQLITE_OK ||
        sqlite3_bind_text(raw, 1, destination_id.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(raw, 2, file.path.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(raw, 3, file.relative.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_int64(raw, 4, static_cast<sqlite3_int64>(snapshot.size)) != SQLITE_OK ||
        sqlite3_bind_int64(raw, 5, snapshot.mtime_ns) != SQLITE_OK ||
        sqlite3_bind_text(raw, 6, status.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_step(raw) != SQLITE_DONE) {
        throw std::runtime_error("Cannot write upload status database");
    }
}
}
