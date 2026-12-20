// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "InstanceToolsDatabase.h"
#include "ResetService.h"
#include "StringFormat.h"
#include "Transaction.h"
#include <set>
#include <string>

namespace InstanceTools::Reset
{
// All external values are numeric or validated identifiers. The schema cannot be bound as a SQL value.
inline Error AppendPurchase(TransactionBase& transaction, std::string const& schema, Quote const& quote,
                            std::uint32_t before, std::int64_t now, std::uint32_t limit)
{
    auto const& item = quote.Item;
    if (!quote.Character || !quote.Account || item.Bindings.empty() || !item.Map || !item.Size ||
        quote.Operation.size() != 32 || quote.Operation.find_first_not_of("0123456789abcdef") != std::string::npos ||
        !InstanceToolsDatabase::IsValidIdentifier(schema) || before > MoneyCap || item.Price > MoneyCap ||
        now < quote.Week.Start || now >= quote.Week.End)
        return Error::Changed;

    if (before < item.Price)
        return Error::InsufficientGold;

    auto const table = InstanceToolsDatabase::QuoteIdentifier(schema) + ".`instance_reset_purchases`";
    transaction.AddOrderingKey(quote.Character);
    transaction.AppendGuard(
        Acore::StringFormat("SELECT guid FROM characters WHERE guid={} AND account={} AND online=1 FOR UPDATE",
                            quote.Character, quote.Account));
    std::set<std::uint32_t> instances;
    for (auto const& binding : item.Bindings)
        if (instances.insert(binding.Instance).second)
            transaction.AppendGuard(Acore::StringFormat(
                "SELECT ci.guid FROM character_instance ci JOIN instance i ON i.id=ci.instance "
                "WHERE ci.guid={} AND ci.instance={} AND ci.permanent=1 AND i.map={} AND i.difficulty={} FOR UPDATE",
                quote.Character, binding.Instance, item.Map, item.Mode));

    if (limit)
        transaction.AppendGuard(
            Acore::StringFormat("SELECT guid FROM characters WHERE guid={} AND (SELECT COUNT(*) FROM {} WHERE guid={} "
                                "AND purchased_at>={} AND purchased_at<{} AND map_id={} AND lock_size={} "
                                "AND ({} OR shared_mode=1 OR difficulty={}))<{} FOR UPDATE",
                                quote.Character, table, quote.Character, quote.Week.Start, quote.Week.End, item.Map,
                                item.Size, item.Shared ? 1 : 0, item.Mode, limit));

    for (auto instance : instances)
        transaction.Append(Acore::StringFormat("DELETE FROM character_instance WHERE guid={} AND instance={}",
                                               quote.Character, instance));

    transaction.Append(
        Acore::StringFormat("UPDATE characters SET money={} WHERE guid={}", before - item.Price, quote.Character));
    transaction.Append(Acore::StringFormat(
        "INSERT INTO {} (operation_id,guid,account_id,map_id,instance_id,difficulty,lock_size,shared_mode,"
        "purchased_at,price_copper,money_before,money_after) VALUES ('{}',{},{},{},{},{},{},{},{},{},{},{})",
        table, quote.Operation, quote.Character, quote.Account, item.Map, item.Bindings.front().Instance, item.Mode,
        item.Size, item.Shared ? 1 : 0, now, item.Price, before, before - item.Price));
    return Error::None;
}
} // namespace InstanceTools::Reset
