#pragma once

#include <cstdint>
#include <ctime>
#include <map>
#include <string>

struct sqlite3;

// What was deleted, for cloud sync: a key and the time, never the URL. The key is a letter (b bookmark,
// f folder, h history) and the FNV-1a 64 of the URL or name; "all" is the history cleared up to then.
// The tablet's OrbFox (geliyorumOS os/apps/orbfox/orbfox.c) has the same keys and rules.
namespace sync_deletes {

using Map = std::map<std::string, int64_t>;

std::string Key(char letter, const std::string& text);

// The "deleted" table, and triggers of this connection that fill it on every DELETE and
// take a key out when its row is inserted again.
bool Open(sqlite3* db, bool history);

// Was it deleted at or after this time?
bool IsDeleted(sqlite3* db, char letter, const std::string& text, std::time_t time);

Map Load(sqlite3* db);

// The account's deletions: a row made or visited since stays, the others go. All or nothing.
bool Apply(sqlite3* db, bool history, const Map& remote);

// Deletes all history and leaves one mark for it (the rows' own keys would be a list of what was visited).
bool ClearHistory(sqlite3* db);

// The account's node: {"key":time,...}. Parse leaves out anything that is no key.
std::string ToJson(const Map& map);
Map Parse(const std::string& json);

}  // namespace sync_deletes
