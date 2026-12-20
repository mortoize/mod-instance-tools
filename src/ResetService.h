// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "ResetPolicy.h"
#include <array>
#include <memory>
#include <string>
#include <vector>

class Player;

namespace InstanceTools::Reset
{
enum class Error
{
    None,
    Disabled,
    AccessPending,
    AccessDenied,
    Storage,
    Busy,
    Combat,
    Inside,
    NoLock,
    Expired,
    Changed,
    InsufficientGold,
    WeeklyLimit,
    UnknownOutcome
};

struct Configuration
{
    bool Enabled = true;
    bool English = true;
    bool Valid = true;
    std::uint64_t Generation = 0;
    std::uint32_t WeeklyLimit = 0;
    unsigned Day = 0;
    unsigned Hour = 5;
    unsigned Minute = 0;
    std::array<std::optional<std::uint32_t>, static_cast<std::size_t>(PriceCategory::Count)> Prices;
};

struct Binding
{
    std::uint32_t Instance = 0;
    std::uint8_t Mode = 0;
    bool operator==(Binding const&) const = default;
};

struct Offer
{
    std::uint32_t Map = 0;
    std::uint32_t Size = 0;
    std::uint32_t Expansion = 0;
    std::uint8_t Mode = 0;
    bool Shared = false;
    bool Raid = false;
    std::uint32_t Price = 0;
    std::uint64_t Used = 0;
    std::string Name;
    std::vector<Binding> Bindings;
};

struct View
{
    Error State = Error::None;
    Window Week;
    std::shared_ptr<Configuration const> Config;
    std::vector<Offer> Offers;
    std::vector<Usage> UsageRecords;
};

struct Quote
{
    Offer Item;
    std::uint32_t Character = 0;
    std::uint32_t Account = 0;
    std::uint64_t SessionEpoch = 0;
    std::uint64_t Generation = 0;
    std::int64_t Expires = 0;
    Window Week;
    std::string Operation;
};

std::shared_ptr<Configuration const> Settings();
void Configure(bool reload);
void Initialize();
Error Access(Player* player);
Error PermissionStatus(Player* player);
char const* Text(char const* czech, char const* english);
char const* Message(Error error);
std::string InstanceName(std::uint32_t map);
View Inspect(Player* player);
Quote MakeQuote(Player* player, View const& view, Offer const& offer);
Error Purchase(Player* player, Quote const& quote);
} // namespace InstanceTools::Reset
