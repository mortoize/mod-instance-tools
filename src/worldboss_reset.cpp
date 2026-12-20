// SPDX-License-Identifier: AGPL-3.0-only
// World boss implementation extracted from BeardBear33's original Instance Tools module.
#include "Chat.h"
#include "Config.h"
#include "Creature.h"
#include "CreatureData.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "InstanceSaveMgr.h"
#include "InstanceToolsDatabase.h"
#include "MapInstanced.h"
#include "MapMgr.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "ScriptedGossip.h"
#include "SharedDefines.h"
#include "World.h"
#include "WorldBossReset.h"
#include "WorldSession.h"
#include "itools_names.h"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <mutex>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace itools
{

// ---------------- Lokalizace ----------------
enum class Lang
{
    CS,
    EN
};

static inline Lang LangOpt()
{
    std::string loc = sConfigMgr->GetOption<std::string>("InstanceTools.Locale", "en");
    std::transform(loc.begin(), loc.end(), loc.begin(), ::tolower);
    return (loc == "en" || loc == "english") ? Lang::EN : Lang::CS;
}
static inline char const* T(char const* cs, char const* en)
{
    return (LangOpt() == Lang::EN) ? en : cs;
}
static inline char const* Sep()
{
    return "|cff808080---------------------------|r";
}

// --- Guard: jen solo nebo leader může resetovat ---
static inline bool IsSoloOrLeader(Player* p)
{
    if (Group* g = p->GetGroup())
        return g->IsLeader(p->GetGUID());
    return true;
}

static void ShowOnlyLeaderInfo(Player* player, Creature* creature)
{
    ClearGossipMenuFor(player);
    AddGossipItemFor(player, GOSSIP_ICON_CHAT,
                     T("Resetovat můžeš pouze mimo partu/raid, nebo pokud jsi leader groupy.",
                       "You can reset only when not in a group/raid, or if you're the group leader."),
                     GOSSIP_SENDER_MAIN, 0u);
    SendGossipMenuFor(player, 1, creature->GetGUID());
}

static bool CanSeeMenu(Player* p);

// ---------------- Konfigurace ----------------
struct Price
{
    uint32 goldG = 0;
    uint32 emblemId = 0;
    uint32 emblemCount = 0;
    bool configured = false;
    bool disabled = false;
    std::string displayName;
};

struct Cfg
{
    bool resetEnable = true;
    bool worldBossEnable = false;
    bool checkNotInInstance = true;
    bool checkNotInCombat = true;
    bool resetGroup = true;
    uint32 heroicPerDay = 0;
    uint32 raidPerWeek = 0;
    uint32 worldBossPerWeek = 0;
    bool gmBypassLimits = true;
    bool limitsApplyToMember = true;
    uint8 dailyHour = 5;
    uint8 dailyMin = 15;
    uint8 weeklyWday = 0;
    uint8 weeklyHour = 5;
    uint8 weeklyMin = 15;
};

static Cfg s;

static bool CanSeeMenu(Player* p)
{
    if (!s.resetGroup)
        return true;

    return IsSoloOrLeader(p);
}

// ---------------- Config helpers ----------------
static uint32 CUInt(char const* k, uint32 d)
{
    return sConfigMgr->GetOption<uint32>(k, d);
}
static bool CBool(char const* k, bool d)
{
    return sConfigMgr->GetOption<bool>(k, d);
}
static std::string CStr(char const* k, char const* d)
{
    return sConfigMgr->GetOption<std::string>(k, d);
}

static void LoadCfg()
{
    s.resetEnable = CBool("ResetNPC.Enable", true);
    s.worldBossEnable = CBool("ResetNPC.WorldBoss.Enable", false);
    s.checkNotInInstance = CBool("ResetNPC.Checks.RequireNotInInstance", true);
    s.checkNotInCombat = CBool("ResetNPC.Checks.RequireNotInCombat", true);
    s.resetGroup = CBool("ResetNPC.Reset.Group", true);

    s.heroicPerDay = CUInt("ResetNPC.Limits.HeroicPerDay", 0);
    s.raidPerWeek = CUInt("ResetNPC.Limits.RaidPerWeek", 0);
    s.worldBossPerWeek = CUInt("ResetNPC.Limits.WorldBossPerWeek", 0);
    s.gmBypassLimits = CBool("ResetNPC.Limits.GMBypass", true);
    s.limitsApplyToMember = CBool("ResetNPC.Limits.ApplyToMember", true);

    // ---- konfigurovatelné hranice období ----
    auto parseHHMM = [](std::string s, uint8 defH, uint8 defM) -> std::pair<uint8, uint8>
    {
        if (s.empty())
            return {defH, defM};
        s.erase(0, s.find_first_not_of(" \t\r\n"));
        s.erase(s.find_last_not_of(" \t\r\n") + 1);
        size_t colon = s.find(':');
        if (colon == std::string::npos)
            return {defH, defM};
        std::string hs = s.substr(0, colon);
        std::string ms = s.substr(colon + 1);
        int h = std::atoi(hs.c_str());
        int m = std::atoi(ms.c_str());
        if (h < 0 || h > 23)
            h = defH;
        if (m < 0 || m > 59)
            m = defM;
        return {(uint8)h, (uint8)m};
    };

    auto parseWday = [](std::string s, uint8 def) -> uint8
    {
        auto low = [](std::string x)
        {
            std::transform(x.begin(), x.end(), x.begin(), ::tolower);
            return x;
        };
        s = low(s);

        if (!s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9'); }))
        {
            int n = std::atoi(s.c_str());
            if (n == 7)
                n = 0;
            if (n >= 0 && n <= 6)
                return (uint8)n;
            return def;
        }

        // EN
        if (s == "sun" || s == "sunday")
            return 0;
        if (s == "mon" || s == "monday")
            return 1;
        if (s == "tue" || s == "tuesday")
            return 2;
        if (s == "wed" || s == "wednesday")
            return 3;
        if (s == "thu" || s == "thursday")
            return 4;
        if (s == "fri" || s == "friday")
            return 5;
        if (s == "sat" || s == "saturday")
            return 6;

        // CS
        if (s == "nedele" || s == "neděle" || s == "ne")
            return 0;
        if (s == "pondeli" || s == "pondělí" || s == "po")
            return 1;
        if (s == "utery" || s == "úterý" || s == "ut" || s == "út")
            return 2;
        if (s == "streda" || s == "středa" || s == "st")
            return 3;
        if (s == "ctvrtek" || s == "čtvrtek" || s == "ct" || s == "čt")
            return 4;
        if (s == "patek" || s == "pátek" || s == "pa" || s == "pá")
            return 5;
        if (s == "sobota" || s == "so")
            return 6;

        return def;
    };

    {
        auto hhmm = parseHHMM(CStr("ResetNPC.Limits.Daily.ResetTime", "05:15"), 5, 15);
        s.dailyHour = hhmm.first;
        s.dailyMin = hhmm.second;
    }

    {
        s.weeklyWday = parseWday(CStr("ResetNPC.Limits.Weekly.ResetDay", "Sunday"), 0);
        auto hhmm = parseHHMM(CStr("ResetNPC.Limits.Weekly.ResetTime", "05:15"), 5, 15);
        s.weeklyHour = hhmm.first;
        s.weeklyMin = hhmm.second;
    }
}

static time_t WeeklyBoundary()
{
    time_t now = std::time(nullptr);
    std::tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &now);
#else
    localtime_r(&now, &tmv);
#endif

    int w = tmv.tm_wday; // 0=Sunday..6=Saturday
    int backDays = (w - int(s.weeklyWday) + 7) % 7;

    std::tm border = tmv;
    border.tm_hour = s.weeklyHour;
    border.tm_min = s.weeklyMin;
    border.tm_sec = 0;

    time_t thisDayBoundary = std::mktime(&border);

    if (backDays == 0)
    {
        if (now < thisDayBoundary)
            backDays = 7;
    }

    border = tmv;
    border.tm_mday -= backDays;
    border.tm_hour = s.weeklyHour;
    border.tm_min = s.weeklyMin;
    border.tm_sec = 0;

    return std::mktime(&border);
}

static std::string PriceLine(Price const& p)
{
    std::ostringstream o;
    o << T("Cena: ", "Cost: ");
    bool any = false;

    if (p.goldG)
    {
        o << p.goldG << " " << Names::CountGoldName(p.goldG);
        any = true;
    }

    if (p.emblemId && p.emblemCount)
    {
        if (any)
            o << T(" a ", " and ");
        o << p.emblemCount << " " << Names::CountTokenName(p.emblemCount);
        any = true;
    }

    if (!any)
        o << T("zdarma", "free");

    return o.str();
}

// ===== Sdílené N/H helper pro ICC (631) a RS (724) =====
enum class LimitKind : uint8
{
    DungeonDay = 0,
    RaidWeek = 1,
    WorldBossWeek = 2
};

static bool CheckAndConsumeWorldBossLimit(Player* player, uint32 creatureId, bool consume, bool sendError)
{
    uint32 maxCount = s.worldBossPerWeek;
    if (maxCount == 0)
        return true;
    if (s.gmBypassLimits && player->IsGameMaster())
        return true;

    uint32 guidLow = player->GetGUID().GetCounter();
    uint32 boundary = uint32(WeeklyBoundary());

    uint32 windowStart = 0;
    uint32 used = 0;

    {
        std::ostringstream q;
        q << InstanceToolsDatabase::Sql("SELECT window_start, used FROM customs.instance_reset_limit ")
          << "WHERE guid=" << guidLow << " AND kind=" << uint32(LimitKind::WorldBossWeek)
          << " AND map_id=" << creatureId << " AND difficulty=0";
        if (QueryResult res = CharacterDatabase.Query(q.str().c_str()))
        {
            Field* f = res->Fetch();
            windowStart = f[0].Get<uint32>();
            used = f[1].Get<uint32>();
        }
    }

    if (windowStart < boundary)
    {
        windowStart = boundary;
        used = 0;
    }

    if (used >= maxCount)
    {
        if (sendError)
            ChatHandler(player->GetSession())
                .SendSysMessage(T("[Reset] Týdenní limit resetů pro tento world boss je vyčerpán.",
                                  "[Reset] Weekly reset limit for this world boss has been reached."));
        return false;
    }

    if (!consume)
        return true;

    ++used;

    std::ostringstream up;
    up << InstanceToolsDatabase::Sql(
              "REPLACE INTO customs.instance_reset_limit (guid,kind,map_id,difficulty,window_start,used) VALUES (")
       << guidLow << "," << uint32(LimitKind::WorldBossWeek) << "," << creatureId << ","
       << "0," << windowStart << "," << used << ")";
    CharacterDatabase.DirectExecute(up.str().c_str());

    return true;
}

struct WorldBossRow
{
    uint32 catalogId = 0;
    uint32 creatureId = 0;
    std::vector<uint32> deadSpawnGuids;
    Price price;
    std::string name;
};

struct MenuState
{
    std::vector<WorldBossRow> worldBosses;
};
static std::unordered_map<ObjectGuid::LowType, MenuState> s_menu;
static std::string CatalogGossipName(std::string const&, std::string);
static std::string GetCreatureTemplateName(uint32 entry)
{
    if (CreatureTemplate const* ct = sObjectMgr->GetCreatureTemplate(entry))
        if (!ct->Name.empty())
            return ct->Name;
    return T("Neznámý world boss", "Unknown world boss");
}

static std::vector<uint32> GetWorldSpawnGuidsForEntry(uint32 creatureId)
{
    std::vector<uint32> guids;
    if (QueryResult res = WorldDatabase.Query("SELECT guid FROM creature WHERE id = {}", creatureId))
    {
        do
            guids.push_back(res->Fetch()[0].Get<uint32>());
        while (res->NextRow());
    }
    return guids;
}

static bool IsSpawnGuidAwaitingRespawn(uint32 spawnGuid, time_t now)
{
    if (QueryResult res = CharacterDatabase.Query(
            "SELECT respawnTime FROM creature_respawn WHERE guid = {} AND instanceId = 0 LIMIT 1", spawnGuid))
    {
        uint32 respawnTime = res->Fetch()[0].Get<uint32>();
        return respawnTime > uint32(now);
    }
    return false;
}

static std::vector<WorldBossRow> BuildWorldBossRows()
{
    std::vector<WorldBossRow> out;
    if (!s.worldBossEnable)
        return out;

    time_t now = std::time(nullptr);

    if (QueryResult cat = WorldDatabase.Query(InstanceToolsDatabase::Sql(
            "SELECT id, creature_id, enabled, price_gold, emblem_item, emblem_count, IFNULL(display_name,'') "
            "FROM customs.worldboss_reset_catalog")))
    {
        do
        {
            Field* f = cat->Fetch();
            uint32 catalogId = f[0].Get<uint32>();
            uint32 creatureId = f[1].Get<uint32>();
            Price p;
            uint8 enabled = f[2].Get<uint8>();
            p.configured = true;
            p.disabled = (enabled == 0);
            p.displayName = f[6].Get<std::string>();
            if (!p.disabled)
            {
                p.goldG = f[3].Get<uint32>();
                p.emblemId = f[4].Get<uint32>();
                p.emblemCount = f[5].Get<uint32>();
            }
            if (p.disabled)
                continue;

            std::vector<uint32> spawnGuids = GetWorldSpawnGuidsForEntry(creatureId);
            if (spawnGuids.empty())
                continue;

            std::vector<uint32> deadGuids;
            deadGuids.reserve(spawnGuids.size());
            for (uint32 guid : spawnGuids)
            {
                if (IsSpawnGuidAwaitingRespawn(guid, now))
                    deadGuids.push_back(guid);
            }

            if (deadGuids.empty())
                continue;

            WorldBossRow row;
            row.catalogId = catalogId;
            row.creatureId = creatureId;
            row.deadSpawnGuids = std::move(deadGuids);
            row.price = p;
            row.name = CatalogGossipName(p.displayName, GetCreatureTemplateName(creatureId));
            out.push_back(std::move(row));
        } while (cat->NextRow());
    }

    return out;
}

static bool CanAffordPrice(Player* player, Price const& price)
{
    if (price.goldG && player->GetMoney() < int64(uint64(price.goldG) * GOLD))
        return false;
    if (price.emblemId && price.emblemCount && player->GetItemCount(price.emblemId) < price.emblemCount)
        return false;
    return true;
}

static void ClearWorldBossRespawnState(Map* map, uint32 spawnGuid)
{
    map->RemoveCreatureRespawnTime(spawnGuid);

    CharacterDatabase.DirectExecute("DELETE FROM creature_respawn WHERE guid = {} AND instanceId = 0", spawnGuid);
}

static bool ForceRespawnWorldSpawn(uint32 spawnGuid)
{
    CreatureData const* data = sObjectMgr->GetCreatureData(spawnGuid);
    if (!data)
        return false;

    Map* map = sMapMgr->FindMap(data->mapid, 0);
    if (!map)
        map = sMapMgr->CreateBaseMap(data->mapid);
    if (!map)
        return false;

    map->LoadGrid(data->posX, data->posY);

    // Must clear in-memory respawn before LoadFromDB, otherwise creature loads as dead.
    ClearWorldBossRespawnState(map, spawnGuid);

    ObjectGuid guid = ObjectGuid::Create<HighGuid::Unit>(data->id, spawnGuid);

    if (Creature* existing = map->GetCreature(guid))
    {
        if (existing->IsAlive())
            return true;

        existing->RemoveCorpse(false);
        existing->Respawn(true);

        if (Creature* after = map->GetCreature(guid))
            return after->IsAlive();

        return false;
    }

    Creature* creature = new Creature();
    if (!creature->LoadCreatureFromDB(spawnGuid, map, true, true))
    {
        delete creature;
        return false;
    }

    return creature->IsAlive();
}

static bool DoWorldBossReset(Player* player, std::vector<WorldBossRow> const& list, Price const& price)
{
    if (list.empty())
    {
        ChatHandler(player->GetSession())
            .SendSysMessage(
                T("[Reset] Není žádný world boss k obnovení.", "[Reset] There is no world boss to restore."));
        return false;
    }

    if (s.checkNotInCombat && player->IsInCombat())
    {
        ChatHandler(player->GetSession()).SendSysMessage(T("[Reset] Jsi v boji.", "[Reset] You are in combat."));
        return false;
    }

    if (s.checkNotInInstance && player->GetMap()->IsDungeon())
    {
        ChatHandler(player->GetSession())
            .SendSysMessage(
                T("[Reset] Nelze provést uvnitř instance.", "[Reset] Cannot be performed inside an instance."));
        return false;
    }

    if (s.resetGroup)
    {
        if (Group* g = player->GetGroup())
        {
            if (!g->IsLeader(player->GetGUID()))
            {
                ChatHandler(player->GetSession())
                    .SendSysMessage(
                        T("[Reset] Resetovat můžeš pouze mimo partu/raid, nebo pokud jsi leader groupy.",
                          "[Reset] You can reset only when not in a group/raid, or if you're the group leader."));
                return false;
            }
        }
    }

    if (!CanAffordPrice(player, price))
    {
        ChatHandler(player->GetSession())
            .SendSysMessage(
                T("[Reset] Nemáš dostatek zlata nebo tokenů.", "[Reset] You do not have enough gold or tokens."));
        return false;
    }

    uint32 respawned = 0;
    time_t now = std::time(nullptr);

    for (WorldBossRow const& row : list)
    {
        if (!CheckAndConsumeWorldBossLimit(player, row.creatureId, false, false))
            continue;

        bool rowRespawned = false;
        for (uint32 spawnGuid : row.deadSpawnGuids)
        {
            if (!IsSpawnGuidAwaitingRespawn(spawnGuid, now))
                continue;

            if (ForceRespawnWorldSpawn(spawnGuid))
                rowRespawned = true;
        }

        if (!rowRespawned)
            continue;

        if (!CheckAndConsumeWorldBossLimit(player, row.creatureId, true, false))
            continue;

        ++respawned;
    }

    if (respawned == 0)
    {
        ChatHandler(player->GetSession())
            .SendSysMessage(
                T("[Reset] World boss už není mrtvý, není v creature_respawn, nebo je vyčerpán limit.",
                  "[Reset] The world boss is no longer dead, not in creature_respawn, or the limit was reached."));
        return false;
    }

    if (price.goldG)
        player->ModifyMoney(-int64(uint64(price.goldG) * GOLD));
    if (price.emblemId && price.emblemCount)
        player->DestroyItemCount(price.emblemId, price.emblemCount, true);

    ChatHandler(player->GetSession()).SendSysMessage(T("[Reset] World boss obnoven.", "[Reset] World boss respawned."));
    return true;
}

static std::vector<WorldBossRow> FilterWorldBossesByLimit(Player* player, std::vector<WorldBossRow> const& rows)
{
    std::vector<WorldBossRow> allowed;
    allowed.reserve(rows.size());
    for (auto const& row : rows)
    {
        if (CheckAndConsumeWorldBossLimit(player, row.creatureId, false, false))
            allowed.push_back(row);
    }
    return allowed;
}

static std::string TrimCatalogDisplay(std::string s)
{
    auto notspace = [](int ch) { return !std::isspace(ch); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notspace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notspace).base(), s.end());
    return s;
}

static std::string CatalogGossipName(std::string const& fromCatalog, std::string fallback)
{
    std::string const t = TrimCatalogDisplay(fromCatalog);
    return t.empty() ? std::move(fallback) : std::string(t);
}

static Price SumWorldBossPrices(std::vector<WorldBossRow> const& rows)
{
    Price result;
    bool sameItem = true;
    for (auto const& row : rows)
    {
        result.goldG += row.price.goldG;
        if (row.price.emblemId && row.price.emblemCount)
        {
            if (result.emblemId && result.emblemId != row.price.emblemId)
                sameItem = false;
            result.emblemId = row.price.emblemId;
            result.emblemCount += row.price.emblemCount;
        }
    }
    if (!sameItem)
    {
        result.emblemId = 0;
        result.emblemCount = 0;
    }
    return result;
}
enum ResetGossipAction : uint32
{
    ACT_CAT_WORLDBOSS = 12,
    ACT_WORLDBOSS_RESET_ALL = 22,
    ACT_WORLDBOSS_CONFIRM_ALL = 32,
    ACT_WORLDBOSS_ITEM_BASE = 5000,
    ACT_WORLDBOSS_CONFIRM_BASE = 6000,
    ACT_BACK_ROOT = 9000,
    ACT_SEPARATOR = 9199
};
static void ShowRoot(Player* player, Creature* creature)
{
    InstanceTools::ShowResetRoot(player, creature);
}
static void ShowWorldBossCategory(Player*, Creature*, bool refresh = false);
static void ShowWorldBossConfirmSingle(Player*, Creature*, uint32);
static void ShowWorldBossConfirmAll(Player*, Creature*);
static void ShowWorldBossCategory(Player* player, Creature* creature, bool refresh /*=false*/)
{
    if (!s.resetEnable || !s.worldBossEnable)
        return;

    ObjectGuid::LowType key = player->GetGUID().GetCounter();
    if (refresh || s_menu.find(key) == s_menu.end())
        s_menu[key].worldBosses = BuildWorldBossRows();

    MenuState& st = s_menu[key];
    st.worldBosses = BuildWorldBossRows();

    if (st.worldBosses.empty())
    {
        ShowRoot(player, creature);
        return;
    }

    ClearGossipMenuFor(player);

    std::vector<uint32> menuToRow;
    menuToRow.reserve(st.worldBosses.size());

    for (uint32 i = 0; i < st.worldBosses.size(); ++i)
    {
        if (!CheckAndConsumeWorldBossLimit(player, st.worldBosses[i].creatureId, false, false))
            continue;
        menuToRow.push_back(i);
    }

    if (menuToRow.empty())
    {
        ShowRoot(player, creature);
        return;
    }

    if (menuToRow.size() >= 2)
        AddGossipItemFor(player, GOSSIP_ICON_INTERACT_1, T("Resetovat vše", "Reset all"), GOSSIP_SENDER_MAIN,
                         ACT_WORLDBOSS_RESET_ALL);

    for (uint32 idx = 0; idx < menuToRow.size(); ++idx)
        AddGossipItemFor(player, GOSSIP_ICON_INTERACT_1, st.worldBosses[menuToRow[idx]].name.c_str(),
                         GOSSIP_SENDER_MAIN, ACT_WORLDBOSS_ITEM_BASE + menuToRow[idx]);

    AddGossipItemFor(player, 0, Sep(), GOSSIP_SENDER_MAIN, ACT_SEPARATOR);
    AddGossipItemFor(player, GOSSIP_ICON_TAXI, T("Zpátky", "Back"), GOSSIP_SENDER_MAIN, ACT_BACK_ROOT);

    SendGossipMenuFor(player, 1, creature->GetGUID());
}

static void ShowWorldBossConfirmSingle(Player* player, Creature* creature, uint32 index)
{
    ObjectGuid::LowType key = player->GetGUID().GetCounter();
    auto it = s_menu.find(key);
    if (it == s_menu.end())
    {
        ShowRoot(player, creature);
        return;
    }

    MenuState& st = it->second;
    st.worldBosses = BuildWorldBossRows();
    if (index >= st.worldBosses.size())
    {
        ShowRoot(player, creature);
        return;
    }

    WorldBossRow const& row = st.worldBosses[index];

    ClearGossipMenuFor(player);
    AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, PriceLine(row.price), GOSSIP_SENDER_MAIN, ACT_SEPARATOR);
    AddGossipItemFor(player, 0, Sep(), GOSSIP_SENDER_MAIN, ACT_SEPARATOR);
    AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, T("Ano, potvrdit", "Yes, confirm"), GOSSIP_SENDER_MAIN,
                     ACT_WORLDBOSS_CONFIRM_BASE + index);
    AddGossipItemFor(player, GOSSIP_ICON_TAXI, T("Zpátky", "Back"), GOSSIP_SENDER_MAIN, ACT_CAT_WORLDBOSS);
    SendGossipMenuFor(player, 1, creature->GetGUID());
}

static void ShowWorldBossConfirmAll(Player* player, Creature* creature)
{
    ObjectGuid::LowType key = player->GetGUID().GetCounter();
    auto it = s_menu.find(key);
    if (it == s_menu.end())
    {
        ShowRoot(player, creature);
        return;
    }

    MenuState& st = it->second;
    st.worldBosses = BuildWorldBossRows();
    std::vector<WorldBossRow> allowed = FilterWorldBossesByLimit(player, st.worldBosses);

    if (allowed.size() < 2)
    {
        ShowWorldBossCategory(player, creature, true);
        return;
    }

    Price allPrice = SumWorldBossPrices(allowed);

    ClearGossipMenuFor(player);
    AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, PriceLine(allPrice), GOSSIP_SENDER_MAIN, ACT_SEPARATOR);
    AddGossipItemFor(player, 0, Sep(), GOSSIP_SENDER_MAIN, ACT_SEPARATOR);
    AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, T("Ano, potvrdit", "Yes, confirm"), GOSSIP_SENDER_MAIN,
                     ACT_WORLDBOSS_CONFIRM_ALL);
    AddGossipItemFor(player, GOSSIP_ICON_TAXI, T("Zpátky", "Back"), GOSSIP_SENDER_MAIN, ACT_CAT_WORLDBOSS);
    SendGossipMenuFor(player, 1, creature->GetGUID());
}

} // namespace itools

namespace InstanceTools
{
namespace
{
std::recursive_mutex WorldBossMutex;
}
void ConfigureWorldBoss()
{
    std::lock_guard lock(WorldBossMutex);
    itools::LoadCfg();
}
void ForgetWorldBoss(uint32 guid)
{
    std::lock_guard lock(WorldBossMutex);
    itools::s_menu.erase(guid);
}
void AddWorldBossMenu(Player* player)
{
    std::lock_guard lock(WorldBossMutex);
    if (itools::s.resetEnable && itools::s.worldBossEnable && !itools::BuildWorldBossRows().empty())
        AddGossipItemFor(player, GOSSIP_ICON_CHAT, itools::T("World Bossové", "World bosses"), GOSSIP_SENDER_MAIN,
                         itools::ACT_CAT_WORLDBOSS);
}
void ShowWorldBossLimits(ChatHandler* handler)
{
    std::lock_guard lock(WorldBossMutex);
    auto* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
    if (!player || !itools::s.worldBossEnable)
        return;

    handler->SendSysMessage(itools::T("Týdenní využití world bossů:", "World boss weekly usage:"));
    auto result = CharacterDatabase.Query(
        InstanceToolsDatabase::Sql(
            "SELECT l.map_id,l.used,IFNULL(c.display_name,'') FROM customs.instance_reset_limit l "
            "LEFT JOIN customs.worldboss_reset_catalog c ON c.creature_id=l.map_id "
            "WHERE l.guid={} AND l.kind=2 AND l.window_start>={}"),
        player->GetGUID().GetCounter(), static_cast<uint32>(itools::WeeklyBoundary()));
    if (!result)
    {
        handler->SendSysMessage(itools::T("Žádné využití v tomto týdnu.", "No recorded usage this week."));
        return;
    }
    do
    {
        auto* row = result->Fetch();
        auto name =
            itools::CatalogGossipName(row[2].Get<std::string>(), itools::GetCreatureTemplateName(row[0].Get<uint32>()));
        auto line = name + " - " + std::to_string(row[1].Get<uint32>()) + "/" +
                    (itools::s.worldBossPerWeek ? std::to_string(itools::s.worldBossPerWeek) : "unlimited");
        handler->SendSysMessage(line.c_str());
    } while (result->NextRow());
}

bool HandleWorldBossSelect(Player* player, Creature* creature, uint32 action)
{
    std::lock_guard lock(WorldBossMutex);
    using namespace itools;
    bool const isBoss = action == ACT_CAT_WORLDBOSS || action == ACT_WORLDBOSS_RESET_ALL ||
                        action == ACT_WORLDBOSS_CONFIRM_ALL || (action >= 5000 && action < 5500) ||
                        (action >= 6000 && action < 6500);
    if (!isBoss)
        return false;

    if (!s.resetEnable || !s.worldBossEnable)
        return true;

    if (!CanSeeMenu(player))
    {
        ShowOnlyLeaderInfo(player, creature);
        return true;
    }
    if (action == ACT_CAT_WORLDBOSS)
        ShowWorldBossCategory(player, creature, true);
    else if (action == ACT_WORLDBOSS_RESET_ALL)
        ShowWorldBossConfirmAll(player, creature);
    else if (action >= 5000 && action < 5500)
        ShowWorldBossConfirmSingle(player, creature, action - 5000);
    else
    {
        auto found = s_menu.find(player->GetGUID().GetCounter());
        if (found == s_menu.end())
        {
            ShowRoot(player, creature);
            return true;
        }
        auto& menu = found->second;
        menu.worldBosses = BuildWorldBossRows();
        if (action == ACT_WORLDBOSS_CONFIRM_ALL)
        {
            auto allowed = FilterWorldBossesByLimit(player, menu.worldBosses);
            if (allowed.size() < 2)
                ShowWorldBossCategory(player, creature, true);
            else if (DoWorldBossReset(player, allowed, SumWorldBossPrices(allowed)))
                CloseGossipMenuFor(player);
            else
                ShowWorldBossConfirmAll(player, creature);
        }
        else
        {
            auto index = action - 6000;
            if (index >= menu.worldBosses.size())
                ShowRoot(player, creature);
            else if (DoWorldBossReset(player, {menu.worldBosses[index]}, menu.worldBosses[index].price))
                CloseGossipMenuFor(player);
            else
                ShowWorldBossConfirmSingle(player, creature, index);
        }
    }
    return true;
}
} // namespace InstanceTools
