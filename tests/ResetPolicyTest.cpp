// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ResetPolicy.h"
#include <gtest/gtest.h>

using namespace InstanceTools::Reset;

TEST(InstanceResetPolicy, LegacySizesAreIndependentOfTheDifficultyEnum)
{
    EXPECT_EQ(Classify(0, 40, true, false), PriceCategory::Classic40);
    EXPECT_EQ(Classify(0, 20, true, false), PriceCategory::Classic20);
    EXPECT_EQ(Classify(1, 25, true, false), PriceCategory::Tbc25);
    EXPECT_EQ(Classify(1, 10, true, false), PriceCategory::Tbc10);
    EXPECT_EQ(Classify(2, 10, true, false), PriceCategory::Wrath10);
    EXPECT_FALSE(Classify(0, 10, true, false));
    EXPECT_FALSE(Classify(3, 25, true, false));
}

TEST(InstanceResetPolicy, DoesNotSellOrdinaryNormalDungeonResets)
{
    EXPECT_FALSE(Classify(0, 5, false, false));
    EXPECT_FALSE(Classify(1, 5, false, false));
    EXPECT_FALSE(Classify(2, 5, false, false));
    EXPECT_EQ(Classify(1, 5, false, true), PriceCategory::TbcParty);
    EXPECT_EQ(Classify(2, 5, false, true), PriceCategory::WrathParty);
    EXPECT_FALSE(Classify(2, 10, false, true));
}

TEST(InstanceResetPolicy, GoldIsCheckedBeforeNarrowingToNativeMoney)
{
    EXPECT_EQ(ToCopper(2500), 25000000u);
    EXPECT_EQ(ToCopper(0), 0u);
    EXPECT_TRUE(ToCopper(214748));
    EXPECT_FALSE(ToCopper(214749));
    EXPECT_FALSE(ToCopper(UINT64_MAX));
}

TEST(InstanceResetPolicy, WeeklyWindowIsHalfOpenAndIndependentOfLocalTimezone)
{
    // Sunday 2026-12-20 05:00 UTC.
    constexpr std::int64_t boundary = 1797742800;
    auto const before = WeeklyWindow(boundary - 1, 0, 5, 0);
    auto const at = WeeklyWindow(boundary, 0, 5, 0);
    EXPECT_EQ(before.End, boundary);
    EXPECT_EQ(at.Start, boundary);
    EXPECT_EQ(at.End, boundary + 604800);
    EXPECT_EQ(WeeklyWindow(boundary + 604799, 0, 5, 0).Start, boundary);
    EXPECT_EQ(WeeklyWindow(boundary + 604800, 0, 5, 0).Start, at.End);
}

TEST(InstanceResetPolicy, SeparateMapsAndRaidSizesDoNotShareAllowance)
{
    std::vector<Usage> rows{{631, 10, 0, false, 2}, {631, 25, 1, false, 7}, {724, 10, 0, false, 3}};
    EXPECT_EQ(Used(rows, 631, 10, 0, false), 2u);
    EXPECT_EQ(Used(rows, 631, 10, 2, false), 0u);
    EXPECT_TRUE(Available(200000, 0));
    EXPECT_FALSE(Available(2, 2));
}

TEST(InstanceResetPolicy, SharingPolicyChangesCannotCreateAFreshWeeklyAllowance)
{
    std::vector<Usage> split{{631, 10, 0, false, 1}, {631, 10, 2, false, 2}};
    EXPECT_EQ(Used(split, 631, 10, 0, true), 3u);
    std::vector<Usage> shared{{631, 10, 0, true, 2}};
    EXPECT_EQ(Used(shared, 631, 10, 0, false), 2u);
    EXPECT_EQ(Used(shared, 631, 10, 2, false), 2u);
    EXPECT_EQ(Used(shared, 631, 25, 1, false), 0u);
}

TEST(InstanceResetPolicy, WrathReissuesDoNotUseTheHistoricClassicMapMetadata)
{
    EXPECT_EQ(Classify(0, 10, true, false, 249), PriceCategory::Wrath10);
    EXPECT_EQ(Classify(0, 25, true, false, 249), PriceCategory::Wrath25);
    EXPECT_FALSE(Classify(0, 40, true, false, 249));
    EXPECT_EQ(Classify(2, 10, true, false, 533), PriceCategory::Wrath10);
    EXPECT_EQ(Classify(0, 40, true, false, 409), PriceCategory::Classic40);
}
