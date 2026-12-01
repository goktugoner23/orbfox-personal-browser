#include "sync_deletes.h"

#include <sqlite3.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace sync_deletes {
namespace {

bool Exec(sqlite3* db, const std::string& sql) {
    return sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK;
}

void SqlKey(sqlite3_context* context, int, sqlite3_value** values) {
    const unsigned char* letter = sqlite3_value_text(values[0]);
    const unsigned char* text = sqlite3_value_text(values[1]);
    std::string key = Key(letter && *letter ? static_cast<char>(*letter) : '?',
                          text ? reinterpret_cast<const char*>(text) : "");
    sqlite3_result_text(context, key.c_str(), -1, SQLITE_TRANSIENT);
}

std::string Triggers(const std::string& table, const std::string& letter, const std::string& column) {
    return "CREATE TEMP TRIGGER del_" + table + " AFTER DELETE ON main." + table +
           " WHEN NOT EXISTS (SELECT 1 FROM rdel) BEGIN INSERT OR REPLACE INTO deleted VALUES (delkey('" + letter +
           "', OLD." + column + "), CAST(strftime('%s', 'now') AS INTEGER)); END;"
           "CREATE TEMP TRIGGER ins_" + table + " AFTER INSERT ON main." + table +
           " BEGIN DELETE FROM deleted WHERE key = delkey('" + letter + "', NEW." + column + "); END;";
}

bool IsKey(const std::string& key) {
    return key == "all" || (key.size() == 17 && std::string("bfh").find(key[0]) != std::string::npos &&
                            key.find_first_not_of("0123456789abcdef", 1) == std::string::npos);
}

}  // namespace

std::string Key(char letter, const std::string& text) {
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : text) hash = (hash ^ c) * 1099511628211ULL;
    char key[24];
    std::snprintf(key, sizeof(key), "%c%016llx", letter, static_cast<unsigned long long>(hash));
    return key;
}

bool Open(sqlite3* db, bool history) {
    sqlite3_create_function(db, "delkey", 2, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, SqlKey, nullptr, nullptr);
    return Exec(db,
                "CREATE TABLE IF NOT EXISTS deleted (key TEXT PRIMARY KEY, time INTEGER NOT NULL);"
                "CREATE TEMP TABLE rdel (key TEXT PRIMARY KEY, time INTEGER NOT NULL);"
                "DELETE FROM deleted WHERE key <> 'all' AND time < strftime('%s', 'now') - 180 * 86400;" +
                    (history ? Triggers("history", "h", "url")
                             : Triggers("bookmarks", "b", "url") + Triggers("bookmark_folders", "f", "name")));
}

bool IsDeleted(sqlite3* db, char letter, const std::string& text, std::time_t time) {
    sqlite3_stmt* stmt = nullptr;
    bool deleted = false;
    if (sqlite3_prepare_v2(db, "SELECT 1 FROM deleted WHERE time >= ? AND key IN ('all', ?)", -1, &stmt, nullptr) == SQLITE_OK) {
        std::string key = Key(letter, text);
        sqlite3_bind_int64(stmt, 1, time);
        sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
        deleted = sqlite3_step(stmt) == SQLITE_ROW;
    }
    sqlite3_finalize(stmt);
    return deleted;
}

Map Load(sqlite3* db) {
    Map map;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT key, time FROM deleted", -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            map[reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0))] = sqlite3_column_int64(stmt, 1);
        }
    }
    sqlite3_finalize(stmt);
    return map;
}

bool Apply(sqlite3* db, bool history, const Map& remote) {
    if (!Exec(db, "BEGIN IMMEDIATE")) return false;
    sqlite3_stmt* stmt = nullptr;
    bool ok = sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO rdel VALUES (?, ?)", -1, &stmt, nullptr) == SQLITE_OK;
    const int64_t now = std::time(nullptr);
    for (const auto& [key, time] : remote) {
        if (!ok) break;
        if (history != (key == "all" || key[0] == 'h')) continue;
        sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 2, std::min<int64_t>(time, now));
        ok = sqlite3_step(stmt) == SQLITE_DONE;
        sqlite3_reset(stmt);
    }
    sqlite3_finalize(stmt);

    ok = ok && Exec(db, history
        ? "DELETE FROM history WHERE visit_time <= (SELECT MAX(time) FROM rdel WHERE key IN ('all', delkey('h', url)));"
          "DELETE FROM rdel WHERE key IN (SELECT delkey('h', url) FROM history);"
        : "DELETE FROM bookmarks WHERE created_time <= (SELECT time FROM rdel WHERE key = delkey('b', url));"
          "UPDATE bookmarks SET folder = '' WHERE folder IN (SELECT name FROM bookmark_folders WHERE created_time <="
          " (SELECT time FROM rdel WHERE key = delkey('f', name)));"
          "DELETE FROM bookmark_folders WHERE created_time <= (SELECT time FROM rdel WHERE key = delkey('f', name));"
          "DELETE FROM rdel WHERE key IN (SELECT delkey('b', url) FROM bookmarks"
          " UNION SELECT delkey('f', name) FROM bookmark_folders);");
    ok = ok && Exec(db,
        "INSERT INTO deleted SELECT key, time FROM rdel WHERE true"
        " ON CONFLICT(key) DO UPDATE SET time = MAX(time, excluded.time);"
        "DELETE FROM deleted WHERE key <> 'all' AND time <= (SELECT time FROM deleted WHERE key = 'all');"
        "DELETE FROM rdel;");
    if (ok && Exec(db, "COMMIT")) return true;
    Exec(db, "ROLLBACK");
    return false;
}

bool ClearHistory(sqlite3* db) {
    if (Exec(db, "BEGIN; DELETE FROM history; DELETE FROM deleted;"
                 "INSERT INTO deleted VALUES ('all', CAST(strftime('%s', 'now') AS INTEGER)); COMMIT;")) {
        return true;
    }
    if (!sqlite3_get_autocommit(db)) Exec(db, "ROLLBACK");
    return false;
}

std::string ToJson(const Map& map) {
    std::string json = "{";
    for (const auto& [key, time] : map) {
        if (json.size() > 1) json += ",";
        json += "\"" + key + "\":" + std::to_string(time);
    }
    return json + "}";
}

Map Parse(const std::string& json) {
    Map map;
    size_t pos = 0;
    while ((pos = json.find('"', pos)) != std::string::npos) {
        size_t end = json.find('"', pos + 1);
        if (end == std::string::npos) break;
        std::string key = json.substr(pos + 1, end - pos - 1);
        size_t colon = json.find_first_not_of(" \t\r\n", end + 1);
        if (colon != std::string::npos && json[colon] == ':' && IsKey(key)) {
            long long time = std::strtoll(json.c_str() + colon + 1, nullptr, 10);
            if (time > 0) map[key] = time;
        }
        pos = end + 1;
    }
    return map;
}

}  // namespace sync_deletes
