#include "playchat_domain_dictionary.h"

#include "engine/contracts/dictionary/format.h"
#include <sqlite3.h>
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <memory>
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace playchat
{
namespace
{
struct Row
{
    std::string key;
    std::string jp;
    std::string value;
    bool top = false;
    std::int64_t weight = 0;
};

struct DbCloser
{
    void operator()(sqlite3 *db) const { sqlite3_close_v2(db); }
};
struct StmtCloser
{
    void operator()(sqlite3_stmt *stmt) const { sqlite3_finalize(stmt); }
};
using Db = std::unique_ptr<sqlite3, DbCloser>;
using Stmt = std::unique_ptr<sqlite3_stmt, StmtCloser>;

constexpr std::int64_t kWeightCeiling = 100000000LL;

Stmt Prepare(sqlite3 *db, const std::string &sql)
{
    sqlite3_stmt *raw = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &raw, nullptr) != SQLITE_OK)
        return Stmt{};
    return Stmt{raw};
}

bool Exec(sqlite3 *db, const char *sql)
{
    return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

bool Bind(sqlite3_stmt *stmt, int index, const std::string &text)
{
    return sqlite3_bind_text(stmt, index, text.c_str(), static_cast<int>(text.size()), SQLITE_TRANSIENT) == SQLITE_OK;
}

bool ValidKey(const std::string &key, std::size_t &syllables)
{
    if (key.empty() || key.size() > 200)
        return false;
    syllables = 1;
    for (const char ch : key)
    {
        if (ch == '\'')
            ++syllables;
        else if (ch < 'a' || ch > 'z')
            return false;
    }
    return key.front() != '\'' && key.back() != '\'';
}

// File format (UTF-8): "# version <id>" header, then key \t jp \t value \t top|add \t weight
bool ReadPatch(const std::filesystem::path &file, std::string &version, std::vector<Row> &rows)
{
    std::ifstream input(file, std::ios::binary);
    if (!input)
        return false;
    std::string line;
    while (std::getline(input, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        if (line.rfind("# version ", 0) == 0)
        {
            version = line.substr(10);
            continue;
        }
        if (line.front() == '#')
            continue;
        std::vector<std::string> fields;
        std::stringstream stream(line);
        std::string field;
        while (std::getline(stream, field, '\t'))
            fields.push_back(field);
        if (fields.size() != 5 || (fields[3] != "top" && fields[3] != "add"))
            return false;
        Row row{fields[0], fields[1], fields[2], fields[3] == "top", 0};
        try
        {
            row.weight = std::clamp<std::int64_t>(std::stoll(fields[4]), 1, kWeightCeiling);
        }
        catch (...)
        {
            return false;
        }
        rows.push_back(std::move(row));
    }
    return !version.empty() && version.size() <= 128 && !rows.empty() && rows.size() <= 20000;
}

bool TableExists(sqlite3 *db, const std::string &table)
{
    auto stmt = Prepare(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1");
    return stmt && Bind(stmt.get(), 1, table) && sqlite3_step(stmt.get()) == SQLITE_ROW;
}
} // namespace

std::filesystem::path BundledDomainDictionaryPath()
{
#ifdef _WIN32
    std::vector<wchar_t> module(32768);
    const DWORD length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!length || length >= module.size())
        return {};
    return std::filesystem::path(std::wstring(module.data(), length)).parent_path() / L"dota_dictionary.tsv";
#else
    return std::filesystem::path("dota_dictionary.tsv");
#endif
}

DomainDictionaryResult ApplyDomainDictionary(const std::string &main_db_utf8, const std::filesystem::path &patch_file)
{
    DomainDictionaryResult result;
    std::string version;
    std::vector<Row> rows;
    std::error_code ignored;
    if (patch_file.empty() || !std::filesystem::is_regular_file(patch_file, ignored))
    {
        result.error = "no bundled patch";
        return result;
    }
    if (!ReadPatch(patch_file, version, rows))
    {
        result.error = "invalid patch file";
        return result;
    }
    sqlite3 *raw = nullptr;
    if (sqlite3_open_v2(main_db_utf8.c_str(), &raw, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
    {
        if (raw)
            sqlite3_close_v2(raw);
        result.error = "cannot open dictionary";
        return result;
    }
    Db db{raw};
    sqlite3_busy_timeout(db.get(), 3000);
    if (!Exec(db.get(), "CREATE TABLE IF NOT EXISTS playchat_domain_patch(name TEXT PRIMARY KEY, version TEXT NOT NULL)"))
    {
        result.error = "cannot create patch table";
        return result;
    }
    {
        auto check = Prepare(db.get(), "SELECT version FROM playchat_domain_patch WHERE name='dota2'");
        if (check && sqlite3_step(check.get()) == SQLITE_ROW)
        {
            const auto *text = reinterpret_cast<const char *>(sqlite3_column_text(check.get(), 0));
            if (text && version == text)
            {
                result.current = true;
                return result;
            }
        }
    }
    if (!Exec(db.get(), "BEGIN IMMEDIATE"))
    {
        result.error = "dictionary busy";
        return result;
    }
    bool ok = true;
    for (const auto &row : rows)
    {
        std::size_t syllables = 0;
        if (!ValidKey(row.key, syllables))
            continue;
        const auto table = metasequoia::dictionary_format::quanpin_table(syllables, row.key.front());
        if (table.empty() || !TableExists(db.get(), table))
            continue;
        std::int64_t target = row.weight;
        if (row.top)
        {
            auto strongest = Prepare(db.get(), "SELECT MAX(weight) FROM \"" + table + "\" WHERE key=?1 AND value<>?2");
            if (strongest && Bind(strongest.get(), 1, row.key) && Bind(strongest.get(), 2, row.value) &&
                sqlite3_step(strongest.get()) == SQLITE_ROW && sqlite3_column_type(strongest.get(), 0) != SQLITE_NULL)
                target = std::max(target, std::min(kWeightCeiling, sqlite3_column_int64(strongest.get(), 0) + 1));
        }
        auto update = Prepare(db.get(), "UPDATE \"" + table + "\" SET weight=MAX(weight,?3) WHERE key=?1 AND value=?2");
        if (!update || !Bind(update.get(), 1, row.key) || !Bind(update.get(), 2, row.value) ||
            sqlite3_bind_int64(update.get(), 3, row.top ? target : 0) != SQLITE_OK ||
            sqlite3_step(update.get()) != SQLITE_DONE)
        {
            ok = false;
            break;
        }
        if (sqlite3_changes(db.get()) > 0)
        {
            result.rows += row.top ? 1 : 0;
            continue;
        }
        auto insert = Prepare(db.get(), "INSERT INTO \"" + table + "\"(key,jp,value,weight) VALUES(?1,?2,?3,?4)");
        if (!insert || !Bind(insert.get(), 1, row.key) || !Bind(insert.get(), 2, row.jp) ||
            !Bind(insert.get(), 3, row.value) || sqlite3_bind_int64(insert.get(), 4, target) != SQLITE_OK ||
            sqlite3_step(insert.get()) != SQLITE_DONE)
        {
            ok = false;
            break;
        }
        ++result.rows;
    }
    if (ok)
    {
        auto mark = Prepare(db.get(), "INSERT OR REPLACE INTO playchat_domain_patch(name,version) VALUES('dota2',?1)");
        ok = mark && Bind(mark.get(), 1, version) && sqlite3_step(mark.get()) == SQLITE_DONE;
    }
    if (!ok || !Exec(db.get(), "COMMIT"))
    {
        Exec(db.get(), "ROLLBACK");
        result.rows = 0;
        result.error = "write failed";
        return result;
    }
    result.applied = true;
    return result;
}
} // namespace playchat
