// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InstanceToolsDatabase.h"

#include "Config.h"
#include "CryptoHash.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "ScriptMgr.h"
#include "StringFormat.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <unordered_map>

namespace
{
namespace Db = InstanceToolsDatabase;
namespace fs = std::filesystem;
constexpr char ModuleName[] = "mod-instance-tools";

std::string ReadFile(fs::path const& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open migration: " + path.string());

    std::ostringstream contents;
    contents << input.rdbuf();
    if (input.bad())
        throw std::runtime_error("Cannot read migration: " + path.string());

    return contents.str();
}

std::string Sha1Hex(std::string const& data)
{
    auto digest = Acore::Crypto::SHA1::GetDigestOf(data);
    constexpr char Hex[] = "0123456789abcdef";
    std::string output;
    for (uint8 byte : digest)
    {
        output += Hex[byte >> 4];
        output += Hex[byte & 0xF];
    }
    return output;
}

void ExecuteChecked(WorldDatabaseConnection& connection, std::string const& sql)
{
    if (!connection.Execute(sql))
        throw std::runtime_error("Custom SQL failed; migration was not recorded as applied");
}

void RunMigrations()
{
    if (!fs::is_directory(Db::Settings.SqlDirectory / "base"))
        throw std::runtime_error("Missing custom SQL base directory: " + Db::Settings.SqlDirectory.string());

    // A separate startup-only connection exposes statement success without borrowing a locked pool connection.
    MySQLConnectionInfo info = *WorldDatabase.GetConnectionInfo();
    WorldDatabaseConnection connection(info);
    if (connection.Open() != 0)
        throw std::runtime_error("Cannot open the custom SQL migration connection");

    auto schema = Db::QuoteIdentifier(Db::Settings.Database);
    ExecuteChecked(connection, "CREATE DATABASE IF NOT EXISTS " + schema +
        " DEFAULT CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci");
    ExecuteChecked(connection, "CREATE TABLE IF NOT EXISTS " + schema + ".`gv_updates` ("
        "`id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT, `module` VARCHAR(64) NOT NULL,"
        "`filename` VARCHAR(255) NOT NULL, `sha1` CHAR(40) NOT NULL DEFAULT '',"
        "`applied_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP, PRIMARY KEY (`id`),"
        "UNIQUE KEY `uq_module_file` (`module`,`filename`)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4");

    // The sentinel guarantees a result row even for a fresh schema, so query errors cannot look like empty history.
    std::unique_ptr<ResultSet> history(connection.Query(Acore::StringFormat(
        "SELECT `filename`,`sha1` FROM {}.`gv_updates` WHERE `module`='{}' UNION ALL SELECT '', ''",
        schema, ModuleName)));
    if (!history)
        throw std::runtime_error("Cannot read custom SQL migration history");

    std::unordered_map<std::string, std::string> applied;
    while (history->NextRow())
    {
        auto fields = history->Fetch();
        auto filename = fields[0].Get<std::string>();
        if (!filename.empty())
            applied.emplace(filename, fields[1].Get<std::string>());
    }
    history.reset();

    for (auto const& [label, directory] : std::vector<std::pair<std::string, std::string>>{
        {"base", "base"}, {"include", "updates_include"}, {"updates", "updates"}})
    {
        fs::path phase = Db::Settings.SqlDirectory / directory;
        if (!fs::exists(phase))
            continue;

        std::vector<fs::path> files;
        for (auto const& entry : fs::directory_iterator(phase))
            if (entry.is_regular_file() && entry.path().extension() == ".sql")
                files.push_back(entry.path());

        std::sort(files.begin(), files.end());
        for (auto const& path : files)
        {
            // Preserve keys written by the original updater (for example base/base/instance_reset.sql).
            std::string key = label + "/" + directory + "/" + path.filename().string();
            std::string raw = ReadFile(path);
            std::string digest = Sha1Hex(raw);
            if (auto existing = applied.find(key); existing != applied.end())
            {
                if (existing->second != digest)
                    throw std::runtime_error("Previously applied migration changed: " + key);

                continue;
            }
            // Escape external filenames before placing them in the tracking statement.
            std::string escapedKey = key;
            WorldDatabase.EscapeString(escapedKey);
            if (raw.starts_with("\xEF\xBB\xBF"))
                raw.erase(0, 3);

            Db::ApplyMigration(raw, Db::Settings.Database,
                [&](std::string const& statement) { return connection.Execute(statement); },
                [&]
                {
                    ExecuteChecked(connection, Acore::StringFormat(
                        "INSERT INTO {}.`gv_updates` (`module`,`filename`,`sha1`) VALUES ('{}','{}','{}')",
                        schema, ModuleName, escapedKey, digest));
                });
            LOG_INFO("module", "{} applied {} to {}", ModuleName, key, Db::Settings.Database);
        }
    }
}

class IT_Customs_UpdaterWS : public WorldScript
{
public:
    IT_Customs_UpdaterWS() : WorldScript("IT_Customs_UpdaterWS", std::vector<uint16>{
        WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_STARTUP }) { }

    void OnAfterConfigLoad(bool reload) override
    {
        // Changing schema while requests are running would mix realm state. Apply changes on restart.
        if (reload)
            return;

        Db::Settings.Database = sConfigMgr->GetOption<std::string>("InstanceTools.CustomDatabase", "customs");
        Db::Settings.AutomaticUpdates = sConfigMgr->GetOption<bool>("InstanceTools.AutoUpdate", true);
        auto source = sConfigMgr->GetOption<std::string>("SourceDirectory", ".");
        auto defaultPath = (fs::path(source) / "modules" / ModuleName / "data/sql/customs").string();
        Db::Settings.SqlDirectory = sConfigMgr->GetOption<std::string>("InstanceTools.SqlDirectory", defaultPath);
        if (!Db::IsValidIdentifier(Db::Settings.Database))
        {
            std::cerr << ModuleName << ": invalid InstanceTools.CustomDatabase\n";
            std::exit(EXIT_FAILURE);
        }
    }

    void OnStartup() override
    {
        if (!Db::Settings.AutomaticUpdates)
            return;

        try
        {
            RunMigrations();
        }
        catch (std::exception const& error)
        {
            LOG_ERROR("module", "{} custom SQL startup failed: {}", ModuleName, error.what());
            std::cerr << ModuleName << " custom SQL startup failed: " << error.what() << '\n';
            std::exit(EXIT_FAILURE);
        }
    }
};
}

void RegisterInstanceToolsCustomsUpdater()
{
    new IT_Customs_UpdaterWS();
}
