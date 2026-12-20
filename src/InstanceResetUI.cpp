// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Chat.h"
#include "ChatCommand.h"
#include "Creature.h"
#include "FeatureAccessMgr.h"
#include "Group.h"
#include "InstanceSaveMgr.h"
#include "Player.h"
#include "ResetService.h"
#include "ScriptMgr.h"
#include "ScriptedGossip.h"
#include "StringFormat.h"
#include "WorldBossReset.h"
#include "WorldSession.h"
#include <algorithm>
#include <atomic>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace InstanceTools
{
namespace
{
using namespace Reset;
using namespace Acore::ChatCommands;
enum Action : uint32
{
    Root = 100,
    Refresh = 101,
    Status = 102,
    Dungeons = 103,
    Raids = 104,
    Previous = 105,
    Next = 106,
    Back = 107,
    Info = 108,
    Close = 109,
    ItemBase = 1000
};

struct Menu
{
    std::recursive_mutex Mutex;
    ObjectGuid Npc;
    uint64 SessionEpoch = 0;
    std::atomic<std::int64_t> Expires{0};
    View Snapshot;
    std::optional<Quote> Pending;
    uint32 ConfirmAction = 0;
    uint32 LastAction = 0;
    std::string Receipt;
    std::vector<std::size_t> Visible;
    std::size_t Page = 0;
    bool Raid = false;
};
std::mutex MenusMutex;
std::map<uint32, std::shared_ptr<Menu>> Menus;
std::atomic<uint32> Confirmation{100000};

std::shared_ptr<Menu> GetMenu(Player* player)
{
    std::lock_guard lock(MenusMutex);
    auto& menu = Menus[player->GetGUID().GetCounter()];
    auto const epoch = player->GetSession()->GetSessionEpoch();
    if (!menu || menu->SessionEpoch != epoch)
    {
        menu = std::make_shared<Menu>();
        menu->SessionEpoch = epoch;
    }
    menu->Expires.store(static_cast<std::int64_t>(std::time(nullptr)) + 120);
    return menu;
}

void Line(Player* player, std::string const& text, uint32 action = Info, uint32 icon = GOSSIP_ICON_CHAT)
{
    AddGossipItemFor(player, icon, text, GOSSIP_SENDER_MAIN, action);
}

std::string Gold(uint32 copper)
{
    return Acore::StringFormat("{} {}", copper / CopperPerGold, Text("zlata", "gold"));
}

std::string Label(Offer const& offer)
{
    std::string mode;
    if (offer.Shared)
        mode = Text("společné normal/heroic", "shared normal/heroic");
    else if (!offer.Raid || offer.Mode >= 2)
        mode = "Heroic";
    else
        mode = "Normal";

    return Acore::StringFormat("{} - {} {} - {}", offer.Name, offer.Size, Text("hráčů", "players"), mode);
}

std::string Allowance(Offer const& offer, Configuration const& config)
{
    if (!config.WeeklyLimit)
        return Text("Týdenní limit: neomezeno", "Weekly allowance: unlimited");

    return Acore::StringFormat("{}: {} / {}", Text("Týdenní využití", "Used this week"), offer.Used,
                               config.WeeklyLimit);
}

std::string Date(std::int64_t value)
{
    auto timestamp = static_cast<std::time_t>(value);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &timestamp);
#else
    gmtime_r(&timestamp, &utc);
#endif
    char buffer[40]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M UTC", &utc);
    return buffer;
}

void Finish(Player* player, Creature* creature)
{
    SendGossipMenuFor(player, 1, creature->GetGUID());
}

void ShowList(Player* player, Creature* creature, Menu& menu)
{
    ClearGossipMenuFor(player);
    Line(player, menu.Raid ? Text("Moje raidové zámky", "My raid lockouts")
                           : Text("Moje dungeonové zámky", "My dungeon lockouts"));
    menu.Visible.clear();
    for (std::size_t index = 0; index < menu.Snapshot.Offers.size(); ++index)
        if (menu.Snapshot.Offers[index].Raid == menu.Raid)
            menu.Visible.push_back(index);

    if (menu.Visible.empty())
        Line(player, Message(menu.Snapshot.State == Error::None ? Error::NoLock : menu.Snapshot.State));

    auto const pages = std::max<std::size_t>(1, (menu.Visible.size() + PageSize - 1) / PageSize);
    menu.Page = std::min(menu.Page, pages - 1);
    for (auto position = menu.Page * PageSize; position < std::min(menu.Visible.size(), (menu.Page + 1) * PageSize);
         ++position)
    {
        auto const index = menu.Visible[position];
        auto const& offer = menu.Snapshot.Offers[index];
        auto label = Label(offer) + " - " + Gold(offer.Price);
        if (!Available(offer.Used, menu.Snapshot.Config->WeeklyLimit))
            label += Text(" [týdenní limit]", " [weekly limit reached]");

        Line(player, label, ItemBase + static_cast<uint32>(index), GOSSIP_ICON_MONEY_BAG);
    }
    Line(player, Acore::StringFormat("{} {} / {}", Text("Strana", "Page"), menu.Page + 1, pages));
    if (menu.Page)
        Line(player, Text("Předchozí", "Previous"), Previous);

    if (menu.Page + 1 < pages)
        Line(player, Text("Další", "Next"), Next);

    Line(player, Text("Obnovit", "Refresh"), Refresh);
    Line(player, Text("Zpět", "Back"), Root);
    Finish(player, creature);
}

void ShowDetails(Player* player, Creature* creature, Menu& menu, std::size_t index)
{
    if (index >= menu.Snapshot.Offers.size())
        return;

    auto requested = menu.Snapshot.Offers[index];
    auto fresh = Inspect(player);
    auto found = std::find_if(fresh.Offers.begin(), fresh.Offers.end(), [&](Offer const& offer)
                              { return offer.Map == requested.Map && offer.Bindings == requested.Bindings; });
    if (fresh.State != Error::None || found == fresh.Offers.end())
    {
        ChatHandler(player->GetSession())
            .SendSysMessage(Message(fresh.State == Error::None ? Error::Changed : fresh.State));
        ShowResetRoot(player, creature);
        return;
    }
    auto offer = *found;
    menu.Snapshot = std::move(fresh);
    menu.Pending = MakeQuote(player, menu.Snapshot, offer);
    menu.ConfirmAction = Confirmation.fetch_add(1);
    if (menu.ConfirmAction < 100000)
        menu.ConfirmAction = Confirmation.fetch_add(100000) + 100000;

    ClearGossipMenuFor(player);
    Line(player, Label(offer));
    Line(player, std::string(Text("Postava: ", "Character: ")) + player->GetName());
    Line(player, std::string(Text("Cena: ", "Price: ")) + Gold(offer.Price));
    Line(player, std::string(Text("Tvoje zlato: ", "Your gold: ")) + Gold(player->GetMoney()));
    Line(player, Allowance(offer, *menu.Snapshot.Config));
    if (menu.Snapshot.Config->WeeklyLimit)
        Line(player, std::string(Text("Obnovení limitu: ", "Allowance resets: ")) + Date(menu.Snapshot.Week.End));

    Line(player, Text("Bude odstraněn pouze zámek této postavy.", "Only this character's lockout will be removed."));
    Line(player, Text("Ostatní členové musí koupit svůj vlastní reset.",
                      "Other party and raid members must purchase their own reset."));
    if (auto* group = player->GetGroup())
        if (auto* bind =
                sInstanceSaveMgr->PlayerGetBoundInstance(group->GetLeaderGUID(), offer.Map, Difficulty(offer.Mode));
            bind && bind->save)
            Line(player, Text("Leader může vrátit skupinu do původní instance.",
                              "Your leader may take the group back to the old instance."));

    if (!Available(offer.Used, menu.Snapshot.Config->WeeklyLimit))
        Line(player, Message(Error::WeeklyLimit));
    else if (player->GetMoney() < offer.Price)
        Line(player, Message(Error::InsufficientGold));
    else
        Line(player, std::string(Text("Koupit reset za ", "Buy reset for ")) + Gold(offer.Price), menu.ConfirmAction,
             GOSSIP_ICON_MONEY_BAG);

    Line(player, Text("Zpět", "Back"), Back);
    Finish(player, creature);
}

void ShowReceipt(Player* player, Creature* creature, Menu const& menu)
{
    ClearGossipMenuFor(player);
    Line(player, menu.Receipt);
    Line(player, Text("Moje zbývající zámky", "My remaining lockouts"), Root);
    Line(player, Text("Zavřít", "Close"), Close);
    Finish(player, creature);
}

class ResetNpc final : public CreatureScript
{
public:
    ResetNpc() : CreatureScript("npc_instance_reset") {}
    bool OnGossipHello(Player* player, Creature* creature) override
    {
        ShowResetRoot(player, creature);
        return true;
    }
    bool OnGossipSelect(Player* player, Creature* creature, uint32 sender, uint32 action) override
    {
        if (sender != GOSSIP_SENDER_MAIN)
            return false;

        auto menu = GetMenu(player);
        std::lock_guard lock(menu->Mutex);
        if (menu->Npc != creature->GetGUID())
        {
            ShowResetRoot(player, creature);
            return true;
        }
        if (action == Root || action == 9000 || action == 0)
            ShowResetRoot(player, creature);
        else if (action == Close)
            CloseGossipMenuFor(player);
        else if (action == Info || action == 9199)
            Finish(player, creature);
        else if (HandleWorldBossSelect(player, creature, action))
            return true;
        else if (action == menu->LastAction && !menu->Receipt.empty())
            ShowReceipt(player, creature, *menu);
        else if (menu->Pending && action == menu->ConfirmAction)
        {
            auto const quote = *menu->Pending;
            menu->Pending.reset();
            menu->ConfirmAction = 0;
            ClearGossipMenuFor(player);
            Line(player, Text("Zpracovává se nákup...", "Processing your purchase..."));
            Finish(player, creature);
            auto result = Purchase(player, quote);
            if (result == Error::None)
            {
                menu->LastAction = action;
                menu->Receipt = Acore::StringFormat("{}: {} - {}", Text("Reset zakoupen", "Reset purchased"),
                                                    quote.Item.Name, Gold(quote.Item.Price));
                ChatHandler(player->GetSession()).SendSysMessage(menu->Receipt.c_str());
                ShowReceipt(player, creature, *menu);
            }
            else if (result != Error::UnknownOutcome)
            {
                ChatHandler(player->GetSession()).SendSysMessage(Message(result));
                ShowResetRoot(player, creature);
            }
        }
        else if (action == Status)
        {
            ClearGossipMenuFor(player);
            auto const permission = PermissionStatus(player);
            Line(player, std::string(Text("Přístup účtu: ", "Account access: ")) +
                             (permission == Error::None ? Text("povolen", "allowed") : Message(permission)));
            Line(player, std::string(Text("Služba: ", "Service: ")) +
                             (Settings()->Enabled ? Text("zapnuta", "enabled") : Text("vypnuta", "disabled")));
            Line(player, Text("Právo účtu a platba postavy jsou oddělené.",
                              "Account access and each character's payment are separate."));
            Line(player,
                 Settings()->WeeklyLimit
                     ? Acore::StringFormat("{}: {}", Text("Týdenní limit pro každý zámek", "Weekly limit per lockout"),
                                           Settings()->WeeklyLimit)
                     : Text("Týdenní limit: neomezeno", "Weekly allowance: unlimited"));
            Line(player, Text("Zpět", "Back"), Root);
            Finish(player, creature);
        }
        else if (action == Dungeons || action == Raids || action == Refresh)
        {
            menu->Raid = action == Refresh ? menu->Raid : action == Raids;
            menu->Page = 0;
            menu->Snapshot = Inspect(player);
            menu->Pending.reset();
            ShowList(player, creature, *menu);
        }
        else if (action == Previous || action == Next || action == Back)
        {
            if (action == Previous && menu->Page)
                --menu->Page;
            else if (action == Next)
                ++menu->Page;

            menu->Pending.reset();
            ShowList(player, creature, *menu);
        }
        else if (action >= ItemBase && action < ItemBase + menu->Snapshot.Offers.size())
            ShowDetails(player, creature, *menu, action - ItemBase);
        else
            ShowResetRoot(player, creature);

        return true;
    }
};

class ResetCommands final : public CommandScript
{
public:
    ResetCommands() : CommandScript("InstanceTools_CommandScript") {}
    static bool HandleAccess(ChatHandler* handler, char const* args)
    {
        return FeatureAccessMgr::Instance().HandleCommand(handler, Permission, args);
    }
    static bool HandleLimit(ChatHandler* handler)
    {
        auto* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
        if (!player)
            return false;

        auto const view = Inspect(player);
        if (view.State != Error::None)
            handler->SendSysMessage(Message(view.State));
        else
        {
            handler->SendSysMessage(view.Offers.empty() && view.UsageRecords.empty()
                                        ? Message(Error::NoLock)
                                        : Text("Týdenní limity jednotlivých zámků:", "Weekly allowance per lockout:"));
            for (auto const& offer : view.Offers)
                handler->SendSysMessage((Label(offer) + " - " + Allowance(offer, *view.Config)).c_str());

            if (!view.UsageRecords.empty())
                handler->SendSysMessage(Text("Zakoupené resety v tomto týdnu:", "Purchased resets this week:"));

            for (auto const& row : view.UsageRecords)
            {
                Offer historical;
                historical.Name = InstanceName(row.Map);
                historical.Size = row.Size;
                historical.Mode = row.Mode;
                historical.Raid = row.Size != 5;
                historical.Shared = row.Shared;
                handler->SendSysMessage((Label(historical) + " - " + std::to_string(row.Count)).c_str());
            }

            handler->SendSysMessage(
                (std::string(Text("Obnovení limitu: ", "Allowance resets: ")) + Date(view.Week.End)).c_str());
        }
        ShowWorldBossLimits(handler);
        return true;
    }
    ChatCommandTable GetCommands() const override
    {
        static ChatCommandTable commands{{"access", HandleAccess, SEC_PLAYER, Console::Yes},
                                         {"limit", HandleLimit, SEC_PLAYER, Console::No},
                                         {"l", HandleLimit, SEC_PLAYER, Console::No}};
        static ChatCommandTable root{{"instance", commands}, {"i", commands}};
        return root;
    }
};

class ResetWorld final : public WorldScript
{
public:
    ResetWorld()
        : WorldScript("ITools_WorldScript", {WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_STARTUP, WORLDHOOK_ON_UPDATE})
    {
    }
    void OnAfterConfigLoad(bool reload) override
    {
        ConfigureWorldBoss();
        Configure(reload);
    }
    void OnStartup() override { Initialize(); }
    void OnUpdate(uint32 diff) override
    {
        _elapsed += diff;
        if (_elapsed < 30000)
            return;

        _elapsed = 0;
        auto const now = static_cast<std::int64_t>(std::time(nullptr));
        std::lock_guard lock(MenusMutex);
        std::erase_if(Menus, [now](auto const& entry) { return entry.second->Expires.load() < now; });
    }

private:
    uint32 _elapsed = 0;
};

class ResetPlayer final : public PlayerScript
{
public:
    ResetPlayer() : PlayerScript("InstanceTools_ResetPlayer", {PLAYERHOOK_ON_LOGOUT}) {}
    void OnPlayerLogout(Player* player) override
    {
        {
            std::lock_guard lock(MenusMutex);
            Menus.erase(player->GetGUID().GetCounter());
        }
        ForgetWorldBoss(player->GetGUID().GetCounter());
    }
};
} // namespace

void ShowResetRoot(Player* player, Creature* creature)
{
    auto menu = GetMenu(player);
    std::lock_guard lock(menu->Mutex);
    menu->Npc = creature->GetGUID();
    menu->Pending.reset();
    menu->ConfirmAction = 0;
    menu->Snapshot = Inspect(player);
    ClearGossipMenuFor(player);
    Line(player, Text("Instance Tools - moje zámky", "Instance Tools - my lockouts"));
    if (menu->Snapshot.State != Error::None)
        Line(player, Message(menu->Snapshot.State));
    else if (menu->Snapshot.Offers.empty())
        Line(player, Message(Error::NoLock));
    else
    {
        auto const dungeons = std::count_if(menu->Snapshot.Offers.begin(), menu->Snapshot.Offers.end(),
                                            [](Offer const& offer) { return !offer.Raid; });
        if (dungeons)
            Line(player, Text("Dungeony (5 hráčů)", "Dungeons (5 players)"), Dungeons);

        if (menu->Snapshot.Offers.size() > static_cast<std::size_t>(dungeons))
            Line(player, Text("Raidové zámky", "Raid lockouts"), Raids);
    }
    Line(player, Text("Můj přístup a týdenní limit", "My access and weekly allowance"), Status);
    AddWorldBossMenu(player);
    Line(player, Text("Zavřít", "Close"), Close);
    Finish(player, creature);
}

void RegisterPaidInstanceReset()
{
    new ResetNpc();
    new ResetCommands();
    new ResetWorld();
    new ResetPlayer();
}
} // namespace InstanceTools
