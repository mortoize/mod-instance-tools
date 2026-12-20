// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace InstanceTools::Reset
{
constexpr std::uint32_t Permission = 100003;
constexpr std::uint64_t CopperPerGold = 10000;
constexpr std::uint64_t MoneyCap = 0x7fffffff;
constexpr std::size_t PageSize = 8;

enum class PriceCategory : std::uint8_t
{
    Classic20,
    Classic40,
    TbcParty,
    Tbc10,
    Tbc25,
    WrathParty,
    Wrath10,
    Wrath25,
    Count
};

inline std::uint32_t ContentExpansion(std::uint32_t map, std::uint32_t metadataExpansion)
{
    // The 3.3.5a Onyxia map still says expansion=0/maxPlayers=40, despite its 10/25-player modes.
    return map == 249 || map == 533 ? 2 : metadataExpansion;
}

inline std::optional<PriceCategory> Classify(std::uint32_t expansion, std::uint32_t size, bool raid, bool heroic,
                                             std::uint32_t map = 0)
{
    expansion = ContentExpansion(map, expansion);
    if (!raid)
    {
        if (!heroic || size != 5)
            return {};

        if (expansion == 1)
            return PriceCategory::TbcParty;

        if (expansion == 2)
            return PriceCategory::WrathParty;

        return {};
    }
    if (expansion == 0 && size == 20)
        return PriceCategory::Classic20;

    if (expansion == 0 && size == 40)
        return PriceCategory::Classic40;

    if (expansion == 1 && size == 10)
        return PriceCategory::Tbc10;

    if (expansion == 1 && size == 25)
        return PriceCategory::Tbc25;

    if (expansion == 2 && size == 10)
        return PriceCategory::Wrath10;

    if (expansion == 2 && size == 25)
        return PriceCategory::Wrath25;

    return {};
}

inline std::optional<std::uint32_t> ToCopper(std::uint64_t gold)
{
    if (gold > MoneyCap / CopperPerGold)
        return {};

    return static_cast<std::uint32_t>(gold * CopperPerGold);
}

struct Window
{
    std::int64_t Start = 0;
    std::int64_t End = 0;
};

// UTC is explicit: neither the container's TZ nor DST can silently change a player's allowance.
inline Window WeeklyWindow(std::int64_t now, unsigned day, unsigned hour, unsigned minute)
{
    using namespace std::chrono;
    auto const instant = sys_seconds{seconds{now}};
    auto const today = floor<days>(instant);
    auto const back = (weekday{today}.c_encoding() + 7 - day) % 7;
    auto start = today - days{back} + hours{hour} + minutes{minute};
    if (instant < start)
        start -= days{7};

    return {duration_cast<seconds>(start.time_since_epoch()).count(),
            duration_cast<seconds>((start + days{7}).time_since_epoch()).count()};
}

struct Usage
{
    std::uint32_t Map = 0;
    std::uint32_t Size = 0;
    std::uint8_t Mode = 0;
    bool Shared = false;
    std::uint64_t Count = 0;
};

inline std::uint64_t Used(std::vector<Usage> const& usage, std::uint32_t map, std::uint32_t size, std::uint8_t mode,
                          bool shared)
{
    std::uint64_t count = 0;
    for (auto const& row : usage)
        if (row.Map == map && row.Size == size && (shared || row.Shared || row.Mode == mode))
            count += row.Count;

    return count;
}

inline bool Available(std::uint64_t used, std::uint32_t limit)
{
    return !limit || used < limit;
}
} // namespace InstanceTools::Reset
