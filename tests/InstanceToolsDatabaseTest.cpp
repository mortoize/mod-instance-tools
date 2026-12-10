// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InstanceToolsDatabase.h"

#include <gtest/gtest.h>

namespace Db = InstanceToolsDatabase;

TEST(InstanceToolsDatabaseTest, ValidatesDatabaseNameBoundaries)
{
    EXPECT_FALSE(Db::IsValidIdentifier(""));
    EXPECT_TRUE(Db::IsValidIdentifier("realm_0"));
    EXPECT_TRUE(Db::IsValidIdentifier(std::string(64, 'a')));
    EXPECT_FALSE(Db::IsValidIdentifier(std::string(65, 'a')));
    EXPECT_FALSE(Db::IsValidIdentifier("realm`0"));
    EXPECT_FALSE(Db::IsValidIdentifier("realm-0"));
    EXPECT_THROW(Db::QuoteIdentifier("x; DROP DATABASE y"), std::invalid_argument);
}

TEST(InstanceToolsDatabaseTest, RoutesQuotedAndUnquotedTablesToTheSelectedRealm)
{
    EXPECT_EQ(Db::RenderSql("SELECT * FROM customs.a JOIN `customs`.`b`", "realm_0"),
        "SELECT * FROM `realm_0`.a JOIN `realm_0`.`b`");
    EXPECT_EQ(Db::RenderSql("SELECT * FROM customs.a", "realm_1"), "SELECT * FROM `realm_1`.a");
}

TEST(InstanceToolsDatabaseTest, PreservesSqlLiteralsCommentsAndOtherSchemas)
{
    std::string sql = "SELECT 'customs.a', \"customs.b\", othercustoms.c; -- customs.d\n/* customs.e */";
    EXPECT_EQ(Db::RenderSql(sql, "realm_0"), sql);
    EXPECT_EQ(Db::RenderSql("SELECT 'it\\'s customs.a', 'customs.b''customs.c'", "realm_0"),
        "SELECT 'it\\'s customs.a', 'customs.b''customs.c'");
}

TEST(InstanceToolsDatabaseTest, SplitsEscapedNamesAndQuotedSemicolons)
{
    auto statements = Db::SplitStatements("INSERT INTO t VALUES ('Zul\\'Gurub;'); SELECT 'a'';b'; # end\nSELECT 3");
    ASSERT_EQ(statements.size(), 3u);
    EXPECT_EQ(statements[0], "INSERT INTO t VALUES ('Zul\\'Gurub;')");
    EXPECT_EQ(statements[1], "SELECT 'a'';b'");
    EXPECT_EQ(statements[2], "SELECT 3");
}

TEST(InstanceToolsDatabaseTest, RejectsMalformedOrExternalOnlyScriptsBeforeExecution)
{
    int executions = 0;
    int markers = 0;
    auto execute = [&](std::string const&) { ++executions; return true; };
    auto mark = [&] { ++markers; };
    EXPECT_THROW(Db::ApplyMigration("SELECT 1; SELECT 'broken", "realm_0", execute, mark), std::invalid_argument);
    EXPECT_THROW(Db::ApplyMigration("SELECT 1; USE other", "realm_0", execute, mark), std::invalid_argument);
    EXPECT_THROW(Db::ApplyMigration("DELIMITER $$", "realm_0", execute, mark), std::invalid_argument);
    EXPECT_THROW(Db::ApplyMigration("/* missing", "realm_0", execute, mark), std::invalid_argument);
    EXPECT_THROW(Db::ApplyMigration(" -- empty\n", "realm_0", execute, mark), std::invalid_argument);
    EXPECT_EQ(executions, 0);
    EXPECT_EQ(markers, 0);
}

TEST(InstanceToolsDatabaseTest, StopsAtTheFirstFailureWithoutRecordingSuccess)
{
    std::vector<std::string> executed;
    int markers = 0;
    auto execute = [&](std::string const& statement)
    {
        executed.push_back(statement);
        return executed.size() != 2;
    };
    EXPECT_THROW(Db::ApplyMigration("SELECT 1; SELECT 2; SELECT 3", "realm_0", execute,
        [&] { ++markers; }), std::runtime_error);
    ASSERT_EQ(executed.size(), 2u);
    EXPECT_EQ(executed[0], "SELECT 1");
    EXPECT_EQ(executed[1], "SELECT 2");
    EXPECT_EQ(markers, 0);
}

TEST(InstanceToolsDatabaseTest, RecordsOneSuccessAfterAllRealmScopedStatements)
{
    std::vector<std::string> executed;
    int markers = 0;
    Db::ApplyMigration("SELECT * FROM customs.a; SELECT * FROM `customs`.`b`", "realm_2",
        [&](std::string const& statement) { executed.push_back(statement); return true; },
        [&] { EXPECT_EQ(executed.size(), 2u); ++markers; });
    EXPECT_EQ(executed, (std::vector<std::string>{"SELECT * FROM `realm_2`.a", "SELECT * FROM `realm_2`.`b`"}));
    EXPECT_EQ(markers, 1);
}
