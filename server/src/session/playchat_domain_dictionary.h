#pragma once

#include <filesystem>
#include <string>

namespace playchat
{
struct DomainDictionaryResult
{
    bool applied = false;   // rows were written in this call
    bool current = false;   // the database already carries this patch version
    int rows = 0;           // rows inserted or raised
    std::string error;
};

// Merges the bundled Dota 2 pinyin entries into the user's msime.db once per patch version.
// "top" rows are raised just above the strongest other word for the same full pinyin, "add" rows are only inserted
// when missing. Learned weights are never lowered, so later picks by the player still win.
DomainDictionaryResult ApplyDomainDictionary(const std::string &main_db_utf8, const std::filesystem::path &patch_file);

// The patch shipped next to the running Server executable.
std::filesystem::path BundledDomainDictionaryPath();
} // namespace playchat
