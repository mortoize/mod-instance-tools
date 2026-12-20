// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ResetService.h"
#include "Config.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "FeatureAccessMgr.h"
#include "InstanceSaveMgr.h"
#include "InstanceToolsDatabase.h"
#include "Log.h"
#include "Map.h"
#include "Player.h"
#include "Random.h"
#include "ResetPurchaseSql.h"
#include "StringFormat.h"
#include "World.h"
#include "WorldSession.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <ctime>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace InstanceTools::Reset
{
namespace
{
std::atomic<std::shared_ptr<Configuration const>> Current{std::make_shared<Configuration>()};
std::atomic<bool> StoreReady{false};
std::uint64_t Generation = 0;

struct CatalogEntry
{
    bool Enabled = false;
    std::string Name;
};
std::map<std::pair<std::uint32_t, std::uint8_t>, CatalogEntry> Catalog;

std::int64_t Now()
{
    return static_cast<std::int64_t>(std::time(nullptr));
}
std::string Table()
{
    return InstanceToolsDatabase::QuoteIdentifier(InstanceToolsDatabase::Settings.Database) +
           ".`instance_reset_purchases`";
}

std::optional<std::vector<Usage>> ReadUsage(std::uint32_t guid, Window week)
{
    auto result = CharacterDatabase.Query(
        Acore::StringFormat("SELECT map_id,lock_size,difficulty,shared_mode,COUNT(*) FROM {} "
                            "WHERE guid={} AND purchased_at>={} AND purchased_at<{} "
                            "GROUP BY map_id,lock_size,difficulty,shared_mode UNION ALL SELECT 0,0,0,0,0",
                            Table(), guid, week.Start, week.End));
    if (!result)
        return {};

    std::vector<Usage> usage;
    do
    {
        auto* fields = result->Fetch();
        if (fields[0].Get<std::uint32_t>())
            usage.push_back({fields[0].Get<std::uint32_t>(), fields[1].Get<std::uint32_t>(),
                             fields[2].Get<std::uint8_t>(), fields[3].Get<bool>(), fields[4].Get<std::uint64_t>()});
    } while (result->NextRow());
    return usage;
}

// nullopt means unavailable, false means a positively read absence, true means a durable matching receipt.
std::optional<bool> ReadReceipt(Quote const& quote, std::uint32_t after)
{
    auto result = CharacterDatabase.Query(
        Acore::StringFormat("SELECT guid,account_id,map_id,money_after FROM {} WHERE operation_id='{}' "
                            "UNION ALL SELECT 0,0,0,0",
                            Table(), quote.Operation));
    if (!result)
        return {};

    do
    {
        auto* row = result->Fetch();
        if (!row[0].Get<std::uint32_t>())
            continue;

        if (row[0].Get<std::uint32_t>() != quote.Character || row[1].Get<std::uint32_t>() != quote.Account ||
            row[2].Get<std::uint32_t>() != quote.Item.Map || row[3].Get<std::uint32_t>() != after)
            return {};

        return true;
    } while (result->NextRow());
    return false;
}

std::optional<std::int64_t> IntegerOption(std::string const& key, std::int64_t fallback)
{
    auto const text = sConfigMgr->GetOption<std::string>(key, std::to_string(fallback));
    std::int64_t value = 0;
    auto const parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        return {};

    return value;
}

std::string MapName(MapEntry const& entry)
{
    auto locale = sWorld->GetDefaultDbcLocale();
    if (locale < MAX_LOCALES && entry.name[locale] && *entry.name[locale])
        return entry.name[locale];

    return entry.name[0] ? entry.name[0] : "Unknown instance";
}

Error PlayerState(Player* player)
{
    if (!player || !player->GetSession() || player->GetSession()->GetPlayer() != player || !player->IsInWorld() ||
        player->GetSession()->IsSocketClosed() || player->GetSession()->IsLoggingOut() ||
        !player->GetSession()->CanPersistPlayer() || player->IsBeingTeleported())
        return Error::Busy;

    if (player->IsInCombat())
        return Error::Combat;

    if (player->GetMap()->IsDungeon())
        return Error::Inside;

    return Error::None;
}
} // namespace

std::shared_ptr<Configuration const> Settings()
{
    return Current.load();
}
char const* Text(char const* czech, char const* english)
{
    return Settings()->English ? english : czech;
}

char const* Message(Error error)
{
    switch (error)
    {
    case Error::None:
        return Text("Připraveno.", "Ready.");
    case Error::Disabled:
        return Text("Služba je vypnutá.", "Reset purchases are currently disabled.");
    case Error::AccessPending:
        return Text("Ověřuje se přístup. Zkus to za chvíli.", "Access is being checked. Please try again shortly.");
    case Error::AccessDenied:
        return Text("Tvůj účet nemá přístup k nákupu resetů.", "Reset purchases are not enabled for your account.");
    case Error::Storage:
        return Text("Služba je dočasně nedostupná. Nebyl potvrzen žádný nákup.",
                    "The service is temporarily unavailable. No purchase was confirmed.");
    case Error::Busy:
        return Text("Postava není připravena. Dokonči probíhající akci.",
                    "This character is busy. Finish the current action and try again.");
    case Error::Combat:
        return Text("V boji nelze koupit reset.", "You cannot purchase a reset during combat.");
    case Error::Inside:
        return Text("Nejdřív opusť instanci.", "Leave the instance before purchasing a reset.");
    case Error::NoLock:
        return Text("Nemáš žádné vhodné uložené instance.", "You have no eligible lockouts.");
    case Error::Expired:
        return Text("Nabídka vypršela. Otevři novou nabídku.", "This offer has expired. Please review a new offer.");
    case Error::Changed:
        return Text("Nabídka se změnila. Zkontroluj novou cenu a uložení.",
                    "This offer has changed. Please review the updated price and lockout.");
    case Error::InsufficientGold:
        return Text("Nemáš dostatek zlata.", "Not enough gold.");
    case Error::WeeklyLimit:
        return Text("Týdenní limit pro toto uložení je vyčerpán.",
                    "The weekly limit for this lockout has been reached.");
    case Error::UnknownOutcome:
        return Text("Výsledek nákupu se ověřuje. Přihlas se znovu.",
                    "The purchase outcome needs reconciliation. Please reconnect.");
    }
    return "Service unavailable.";
}

void Configure(bool reload)
{
    auto config = std::make_shared<Configuration>();
    config->Generation = ++Generation;
    config->Enabled = sConfigMgr->GetOption<bool>("ResetNPC.Enable", true);
    auto const locale = sConfigMgr->GetOption<std::string>("InstanceTools.Locale", "en");
    config->English = locale != "cs" && locale != "czech";
    auto const limit = IntegerOption("ResetNPC.Limits.PerWeek", 0);
    config->Valid = limit && *limit >= 0 && *limit <= UINT32_MAX;
    config->WeeklyLimit = config->Valid ? static_cast<std::uint32_t>(*limit) : 0;
    auto const day = IntegerOption("ResetNPC.Limits.Weekly.ResetDay", 0);
    auto const time = sConfigMgr->GetOption<std::string>("ResetNPC.Limits.Weekly.ResetTime", "05:00");
    unsigned hour = 0, minute = 0;
    char separator = 0;
    std::istringstream input(time);
    input >> hour >> separator >> minute;
    if (!input || input.peek() != std::char_traits<char>::eof() || separator != ':' || hour > 23 || minute > 59 ||
        !day || *day < 0 || *day > 6 ||
        sConfigMgr->GetOption<std::string>("ResetNPC.Limits.Weekly.TimeZone", "UTC") != "UTC")
        config->Valid = false;

    config->Day = day && *day >= 0 && *day <= 6 ? static_cast<unsigned>(*day) : 0;
    config->Hour = hour <= 23 ? hour : 5;
    config->Minute = minute <= 59 ? minute : 0;
    std::array<std::pair<char const*, std::int64_t>, 8> const prices{{{"Classic.Raid20", 100},
                                                                      {"Classic.Raid40", 200},
                                                                      {"TBC.Party", 50},
                                                                      {"TBC.Raid10", 250},
                                                                      {"TBC.Raid25", 625},
                                                                      {"WotLK.Party", 100},
                                                                      {"WotLK.Raid10", 1000},
                                                                      {"WotLK.Raid25", 2500}}};
    for (std::size_t index = 0; index < prices.size(); ++index)
    {
        auto const key = std::string("ResetNPC.Price.") + prices[index].first + ".Gold";
        auto const gold = IntegerOption(key, prices[index].second);
        config->Prices[index] = gold && *gold >= 0 ? ToCopper(static_cast<std::uint64_t>(*gold)) : std::nullopt;
        if (!config->Prices[index])
            LOG_ERROR("module.instance_tools", "Invalid {}: this price category is unavailable", key);
    }
    if (!config->Valid)
        LOG_ERROR("module.instance_tools", "Invalid reset weekly limit/day/time/timezone; purchases are unavailable");

    Current.store(std::shared_ptr<Configuration const>(config));
    if (reload)
        FeatureAccessMgr::Instance().SetEnabled(Permission, config->Enabled);
}

void Initialize()
{
    auto const config = Settings();
    FeatureAccessMgr::Instance().Register(Permission, "InstanceTools.Reset.Use", config->Enabled);
    auto const* info = CharacterDatabase.GetConnectionInfo();
    auto const schema = InstanceToolsDatabase::Settings.Database;
    std::string characterSchema = info ? info->database : "";
    CharacterDatabase.EscapeString(characterSchema);
    auto check = CharacterDatabase.Query(
        Acore::StringFormat("SELECT COUNT(*) FROM information_schema.tables WHERE engine='InnoDB' AND "
                            "((table_schema='{}' AND table_name IN ('characters','character_instance','instance')) OR "
                            "(table_schema='{}' AND table_name='instance_reset_purchases'))",
                            characterSchema, schema));
    auto catalog = WorldDatabase.Query(InstanceToolsDatabase::Sql(
        "SELECT map_id,difficulty,enabled,IFNULL(display_name,'') FROM customs.instance_reset_catalog "
        "UNION ALL SELECT 0,0,0,''"));
    Catalog.clear();
    if (catalog)
        do
        {
            auto* row = catalog->Fetch();
            if (auto map = row[0].Get<std::uint32_t>())
                Catalog[{map, row[1].Get<std::uint8_t>()}] = {row[2].Get<bool>(), row[3].Get<std::string>()};
        } while (catalog->NextRow());

    StoreReady.store(check && check->Fetch()[0].Get<std::uint32_t>() == 4 && catalog);
    if (!StoreReady.load())
        LOG_ERROR("module.instance_tools", "Reset purchases require reachable InnoDB tables and a valid catalog");
}

Error Access(Player* player)
{
    auto const config = Settings();
    if (!config->Enabled)
        return Error::Disabled;

    if (!config->Valid || !StoreReady.load() || !FeatureAccessMgr::Instance().IsReady(Permission))
        return Error::Storage;

    return PermissionStatus(player);
}

Error PermissionStatus(Player* player)
{
    if (!FeatureAccessMgr::Instance().IsReady(Permission))
        return Error::Storage;

    if (!player || !player->GetSession())
        return Error::Busy;

    auto snapshot = FeatureAccessMgr::Instance().Get(player->GetSession()->GetAccountId());
    if (!snapshot || !snapshot->Ready)
        return Error::AccessPending;

    return snapshot->HasAccess(Permission) ? Error::None : Error::AccessDenied;
}

View Inspect(Player* player)
{
    View view;
    view.Config = Settings();
    view.Week = WeeklyWindow(Now(), view.Config->Day, view.Config->Hour, view.Config->Minute);
    view.State = Access(player);
    if (view.State != Error::None)
        return view;

    auto usage = ReadUsage(player->GetGUID().GetCounter(), view.Week);
    if (!usage)
    {
        view.State = Error::Storage;
        return view;
    }
    view.UsageRecords = *usage;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> seen;
    for (std::uint8_t rawMode = 0; rawMode < MAX_RAID_DIFFICULTY; ++rawMode)
        for (auto const& [map, bind] :
             sInstanceSaveMgr->PlayerGetBoundInstances(player->GetGUID(), Difficulty(rawMode)))
        {
            if (!bind.save || !bind.perm)
                continue;

            auto const* entry = sMapStore.LookupEntry(map);
            if (!entry || !entry->IsDungeon() || (!entry->IsRaid() && rawMode != DUNGEON_DIFFICULTY_HEROIC))
                continue;

            auto const mode = static_cast<std::uint8_t>(bind.save->GetDifficulty());
            auto const* difficulty = GetMapDifficultyData(map, Difficulty(mode));
            auto const size = difficulty && difficulty->maxPlayers ? difficulty->maxPlayers : entry->maxPlayers;
            auto category =
                Classify(entry->Expansion(), size, entry->IsRaid(), rawMode == DUNGEON_DIFFICULTY_HEROIC, map);
            if (!category || !view.Config->Prices[static_cast<std::size_t>(*category)])
                continue;

            auto configured = Catalog.find({map, mode});
            if (configured == Catalog.end() && entry->Expansion() < 2 && entry->IsRaid())
                configured = Catalog.find({map, 4});

            if (configured == Catalog.end() || !configured->second.Enabled)
                continue;

            auto const instance = bind.save->GetInstanceId();
            auto const key = std::make_pair(map, instance);
            if (auto existing = seen.find(key); existing != seen.end())
            {
                view.Offers[existing->second].Bindings.push_back({instance, rawMode});
                continue;
            }
            Offer offer;
            offer.Map = map;
            offer.Size = size;
            offer.Expansion = ContentExpansion(map, entry->Expansion());
            offer.Mode = mode;
            offer.Shared = entry->IsRaid() && IsSharedDifficultyMap(map);
            offer.Raid = entry->IsRaid();
            offer.Price = *view.Config->Prices[static_cast<std::size_t>(*category)];
            offer.Name = configured->second.Name.empty() ? MapName(*entry) : configured->second.Name;
            offer.Bindings.push_back({instance, rawMode});
            offer.Used = Used(*usage, map, size, mode, offer.Shared);
            seen.emplace(key, view.Offers.size());
            view.Offers.push_back(std::move(offer));
        }
    std::sort(view.Offers.begin(), view.Offers.end(),
              [](Offer const& a, Offer const& b)
              {
                  return std::tie(a.Raid, a.Expansion, a.Size, a.Name, a.Mode) <
                         std::tie(b.Raid, b.Expansion, b.Size, b.Name, b.Mode);
              });
    return view;
}

std::string InstanceName(std::uint32_t map)
{
    if (auto const* entry = sMapStore.LookupEntry(map))
        return MapName(*entry);

    return "Unknown instance";
}

Quote MakeQuote(Player* player, View const& view, Offer const& offer)
{
    Quote quote;
    quote.Item = offer;
    quote.Character = player->GetGUID().GetCounter();
    quote.Account = player->GetSession()->GetAccountId();
    quote.SessionEpoch = player->GetSession()->GetSessionEpoch();
    quote.Generation = view.Config->Generation;
    quote.Expires = Now() + 60;
    quote.Week = view.Week;
    quote.Operation = Acore::StringFormat("{:08x}{:08x}{:08x}{:08x}", rand32(), rand32(), rand32(), rand32());
    return quote;
}

Error Purchase(Player* player, Quote const& quote)
{
    if (auto error = PlayerState(player); error != Error::None)
        return error;

    if (quote.Character != player->GetGUID().GetCounter() || quote.Account != player->GetSession()->GetAccountId() ||
        quote.SessionEpoch != player->GetSession()->GetSessionEpoch() || quote.Item.Bindings.empty() ||
        quote.Operation.size() != 32 || quote.Operation.find_first_not_of("0123456789abcdef") != std::string::npos)
        return Error::Changed;

    if (Now() >= quote.Expires)
        return Error::Expired;

    auto current = Inspect(player);
    if (current.State != Error::None)
        return current.State;

    if (current.Config->Generation != quote.Generation || current.Week.Start != quote.Week.Start)
        return Error::Changed;

    auto const& item = quote.Item;
    auto found = std::find_if(current.Offers.begin(), current.Offers.end(),
                              [&](Offer const& candidate)
                              {
                                  return candidate.Map == item.Map && candidate.Bindings == item.Bindings &&
                                         candidate.Mode == item.Mode && candidate.Shared == item.Shared &&
                                         candidate.Price == item.Price && candidate.Size == item.Size;
                              });
    if (found == current.Offers.end())
        return Error::Changed;

    if (!Available(found->Used, current.Config->WeeklyLimit))
        return Error::WeeklyLimit;

    auto const before = player->GetMoney();
    if (before < item.Price)
        return Error::InsufficientGold;

    auto const after = before - item.Price;
    auto transaction = CharacterDatabase.BeginTransaction();
    auto const appended = AppendPurchase(*transaction, InstanceToolsDatabase::Settings.Database, quote, before, Now(),
                                         current.Config->WeeklyLimit);
    if (appended != Error::None)
        return appended;

    auto const started = std::chrono::steady_clock::now();
    bool committed = false;
    try
    {
        // Keep this one NPC request inside its player update. Older keyed saves finish before this transaction;
        // no Player state or pointer is carried across ticks while an acknowledged debit is outstanding.
        auto completion = CharacterDatabase.AsyncCommitTransaction(transaction);
        committed = completion.m_future.get();
    }
    catch (std::future_error const&)
    {
        committed = false;
    }
    if (!committed)
    {
        auto outcome = ReadReceipt(quote, after);
        if (!outcome)
        {
            LOG_ERROR("module.instance_tools", "Purchase {} requires receipt reconciliation for character {}",
                      quote.Operation, quote.Character);
            player->GetSession()->DisconnectWithoutSaving("Unresolved durable purchase " + quote.Operation);
            return Error::UnknownOutcome;
        }
        if (!*outcome)
            return Error::Storage;
    }
    player->SetMoney(after);
    for (auto const& binding : item.Bindings)
        sInstanceSaveMgr->PlayerUnbindInstance(player->GetGUID(), item.Map, Difficulty(binding.Mode), false, player);

    player->SendRaidInfo();
    auto const elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    LOG_INFO("module.instance_tools", "Purchase {}: character {}, map {}, mode {}, {} copper, {} ms", quote.Operation,
             quote.Character, item.Map, item.Mode, item.Price, elapsed);
    return Error::None;
}
} // namespace InstanceTools::Reset
