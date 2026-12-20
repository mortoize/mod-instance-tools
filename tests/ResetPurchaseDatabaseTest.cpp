// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DatabaseEnv.h"
#include "MySQLConnection.h"
#include "QueryResult.h"
#include "ResetPurchaseSql.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <gtest/gtest.h>
#include <memory>
#include <string>

using namespace InstanceTools::Reset;

namespace
{
class FixtureConnection final : public MySQLConnection
{
public:
    explicit FixtureConnection(MySQLConnectionInfo& info) : MySQLConnection(info) {}
    void DoPrepareStatements() override {}
};
} // namespace

class InstanceResetDatabase : public ::testing::Test
{
protected:
    std::unique_ptr<MySQLConnectionInfo> Info;
    std::unique_ptr<FixtureConnection> Connection;
    Quote Offer;
    void SetUp() override
    {
        auto* environment = std::getenv("INSTANCE_TOOLS_TEST_DB");
        if (!environment)
            GTEST_SKIP() << "Isolated Instance Tools database fixture is not configured";

        Info = std::make_unique<MySQLConnectionInfo>(environment);
        ASSERT_EQ(Info->database, "instance_tools_test");
        Connection = std::make_unique<FixtureConnection>(*Info);
        ASSERT_EQ(Connection->Open(), 0u);
        for (auto const* table : {"instance_reset_purchases", "character_instance", "instance", "characters"})
            ASSERT_TRUE(Connection->Execute(std::string("DROP TABLE IF EXISTS ") + table));

        ASSERT_TRUE(Connection->Execute(
            "CREATE TABLE IF NOT EXISTS characters (guid INT UNSIGNED PRIMARY KEY,"
            "account INT UNSIGNED NOT NULL, online TINYINT NOT NULL,money INT UNSIGNED NOT NULL) ENGINE=InnoDB"));
        ASSERT_TRUE(Connection->Execute(
            "CREATE TABLE IF NOT EXISTS instance (id INT UNSIGNED PRIMARY KEY,"
            "map SMALLINT UNSIGNED NOT NULL,difficulty TINYINT UNSIGNED NOT NULL DEFAULT 0) ENGINE=InnoDB"));
        ASSERT_TRUE(Connection->Execute(
            "CREATE TABLE IF NOT EXISTS character_instance (guid INT UNSIGNED NOT NULL,"
            "instance INT UNSIGNED NOT NULL,permanent TINYINT NOT NULL,PRIMARY KEY(guid,instance)) ENGINE=InnoDB"));
        ASSERT_TRUE(Connection->Execute(
            "CREATE TABLE IF NOT EXISTS instance_reset_purchases ("
            "operation_id CHAR(32) PRIMARY KEY,guid INT UNSIGNED,account_id INT UNSIGNED,map_id SMALLINT UNSIGNED,"
            "instance_id INT UNSIGNED,difficulty TINYINT UNSIGNED,lock_size TINYINT UNSIGNED,shared_mode TINYINT,"
            "purchased_at BIGINT UNSIGNED,price_copper INT UNSIGNED,money_before INT UNSIGNED,"
            "money_after INT UNSIGNED) ENGINE=InnoDB"));
        ASSERT_TRUE(Connection->Execute("INSERT INTO characters VALUES(1,7,1,10000000),(2,8,0,5000000)"));
        ASSERT_TRUE(Connection->Execute("INSERT INTO instance (id,map) VALUES(100,631),(200,724)"));
        ASSERT_TRUE(Connection->Execute("INSERT INTO character_instance VALUES(1,100,1),(2,100,1),(1,200,1)"));
        Offer.Character = 1;
        Offer.Account = 7;
        Offer.Operation = "0123456789abcdef0123456789abcdef";
        Offer.Week = {1000, 605800};
        Offer.Item.Map = 631;
        Offer.Item.Size = 10;
        Offer.Item.Mode = 0;
        Offer.Item.Price = 1000000;
        Offer.Item.Bindings = {{100, 0}};
    }
    std::uint64_t Value(std::string const& sql)
    {
        std::unique_ptr<ResultSet> result(Connection->Query(sql));
        EXPECT_TRUE(result && result->NextRow());
        return result ? result->Fetch()[0].Get<std::uint64_t>() : 0;
    }
    std::shared_ptr<TransactionBase> Build(std::uint32_t before = 10000000, std::uint32_t limit = 0)
    {
        auto transaction = std::make_shared<TransactionBase>();
        EXPECT_EQ(AppendPurchase(*transaction, "instance_tools_test", Offer, before, 2000, limit), Error::None);
        return transaction;
    }
};

TEST_F(InstanceResetDatabase, PurchaseChangesOnlyTheBuyersExactLockAndGold)
{
    ASSERT_EQ(Connection->ExecuteTransaction(Build()), 0);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 9000000u);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=2"), 5000000u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=1 AND instance=100"), 0u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=2 AND instance=100"), 1u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=1 AND instance=200"), 1u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance"), 2u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance_reset_purchases"), 1u);
    EXPECT_EQ(Value("SELECT price_copper FROM instance_reset_purchases"), 1000000u);
    EXPECT_EQ(Value("SELECT money_before FROM instance_reset_purchases"), 10000000u);
    EXPECT_EQ(Value("SELECT money_after FROM instance_reset_purchases"), 9000000u);
}

TEST_F(InstanceResetDatabase, DisappearedOrChangedLockRollsBackWithoutCharging)
{
    ASSERT_TRUE(Connection->Execute("UPDATE instance SET map=724 WHERE id=100"));
    EXPECT_NE(Connection->ExecuteTransaction(Build()), 0);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 10000000u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance"), 3u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance_reset_purchases"), 0u);
}

TEST_F(InstanceResetDatabase, DuplicateReceiptRollsBackEveryEarlierWrite)
{
    ASSERT_EQ(Connection->ExecuteTransaction(Build()), 0);
    ASSERT_TRUE(Connection->Execute("INSERT INTO character_instance VALUES(1,100,1)"));
    EXPECT_NE(Connection->ExecuteTransaction(Build(9000000)), 0);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 9000000u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=1 AND instance=100"), 1u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance_reset_purchases"), 1u);
}

TEST_F(InstanceResetDatabase, UnlimitedPurchasesRemainCountedAfterEnablingALimit)
{
    ASSERT_EQ(Connection->ExecuteTransaction(Build()), 0);
    ASSERT_TRUE(Connection->Execute("INSERT INTO character_instance VALUES(1,100,1)"));
    Offer.Operation = "1123456789abcdef0123456789abcdef";
    EXPECT_NE(Connection->ExecuteTransaction(Build(9000000, 1)), 0);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 9000000u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=1 AND instance=100"), 1u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance_reset_purchases"), 1u);
}

TEST_F(InstanceResetDatabase, SharedPurchaseAlsoConsumesLaterSeparateHeroicAllowance)
{
    Offer.Item.Shared = true;
    ASSERT_EQ(Connection->ExecuteTransaction(Build()), 0);
    ASSERT_TRUE(Connection->Execute("INSERT INTO character_instance VALUES(1,100,1)"));
    Offer.Operation = "2123456789abcdef0123456789abcdef";
    Offer.Item.Shared = false;
    Offer.Item.Mode = 2;
    ASSERT_TRUE(Connection->Execute("UPDATE instance SET difficulty=2 WHERE id=100"));
    EXPECT_NE(Connection->ExecuteTransaction(Build(9000000, 1)), 0);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 9000000u);
}

TEST_F(InstanceResetDatabase, LastStatementFailureRestoresGoldAndEveryBinding)
{
    auto transaction = Build();
    transaction->Append("INSERT INTO characters (guid,account,online,money) VALUES(1,7,1,1)");
    EXPECT_NE(Connection->ExecuteTransaction(transaction), 0);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 10000000u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance"), 3u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance_reset_purchases"), 0u);
}

TEST_F(InstanceResetDatabase, DifferentOwnerAndOfflineBuyerCannotCommit)
{
    Offer.Account = 8;
    EXPECT_NE(Connection->ExecuteTransaction(Build()), 0);
    Offer.Account = 7;
    ASSERT_TRUE(Connection->Execute("UPDATE characters SET online=0 WHERE guid=1"));
    EXPECT_NE(Connection->ExecuteTransaction(Build()), 0);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 10000000u);
}

TEST_F(InstanceResetDatabase, UnaffordableAndUntrustedPlansDoNotAppendAnyWrites)
{
    TransactionBase transaction;
    EXPECT_EQ(AppendPurchase(transaction, "instance_tools_test", Offer, 1, 2000, 0), Error::InsufficientGold);
    EXPECT_EQ(transaction.GetSize(), 0u);
    Offer.Operation = "injected'operation";
    EXPECT_EQ(AppendPurchase(transaction, "instance_tools_test", Offer, 10000000, 2000, 0), Error::Changed);
    EXPECT_EQ(transaction.GetSize(), 0u);
}

TEST_F(InstanceResetDatabase, RepeatedPaidPurchasesKeepExactAccountingAndReportCommitLatency)
{
    ASSERT_TRUE(Connection->Execute("UPDATE characters SET money=30000000 WHERE guid=1"));
    std::uint32_t balance = 30000000;
    std::vector<double> samples;
    for (unsigned index = 1; index <= 20; ++index)
    {
        Offer.Operation = Acore::StringFormat("{:032x}", index);
        if (index > 1)
            ASSERT_TRUE(Connection->Execute("INSERT INTO character_instance VALUES(1,100,1)"));

        auto transaction = Build(balance);
        auto const started = std::chrono::steady_clock::now();
        ASSERT_EQ(Connection->ExecuteTransaction(transaction), 0);
        samples.push_back(
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
        balance -= Offer.Item.Price;
    }
    std::sort(samples.begin(), samples.end());
    RecordProperty("purchase_median_ms", std::to_string(samples[samples.size() / 2]));
    RecordProperty("purchase_max_ms", std::to_string(samples.back()));
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), balance);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance_reset_purchases"), 20u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=2 AND instance=100"), 1u);
}

TEST_F(InstanceResetDatabase, FiniteAllowanceStartsEmptyAndSeparatesMapsSizesAndModes)
{
    ASSERT_TRUE(Connection->Execute("INSERT INTO instance VALUES(101,631,1),(102,631,2),(103,631,0)"));
    ASSERT_TRUE(Connection->Execute("INSERT INTO character_instance VALUES(1,101,1),(1,102,1)"));
    ASSERT_EQ(Connection->ExecuteTransaction(Build(10000000, 1)), 0);
    Offer.Operation = std::string(32, '1');
    Offer.Item.Map = 724;
    Offer.Item.Bindings = {{200, 0}};
    ASSERT_EQ(Connection->ExecuteTransaction(Build(9000000, 1)), 0);
    Offer.Operation = std::string(32, '2');
    Offer.Item.Map = 631;
    Offer.Item.Size = 25;
    Offer.Item.Mode = 1;
    Offer.Item.Bindings = {{101, 1}};
    ASSERT_EQ(Connection->ExecuteTransaction(Build(8000000, 1)), 0);
    Offer.Operation = std::string(32, '3');
    Offer.Item.Size = 10;
    Offer.Item.Mode = 2;
    Offer.Item.Bindings = {{102, 2}};
    ASSERT_EQ(Connection->ExecuteTransaction(Build(7000000, 1)), 0);

    ASSERT_TRUE(Connection->Execute("INSERT INTO character_instance VALUES(1,103,1)"));
    Offer.Operation = std::string(32, '4');
    Offer.Item.Mode = 0;
    Offer.Item.Shared = true;
    Offer.Item.Bindings = {{103, 0}};
    EXPECT_EQ(Connection->ExecuteTransaction(Build(6000000, 1)), -2);
    Offer.Operation = std::string(32, '5');
    Offer.Item.Shared = false;
    EXPECT_EQ(Connection->ExecuteTransaction(Build(6000000, 1)), -2);
    EXPECT_EQ(Value("SELECT money FROM characters WHERE guid=1"), 6000000u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM instance_reset_purchases"), 4u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=1 AND instance=103"), 1u);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM character_instance WHERE guid=2 AND instance=100"), 1u);
}
