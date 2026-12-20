# Instance Tools - Mortoize

Paid personal dungeon and raid lockout resets for the paired Mortoize AzerothCore fork (WotLK 3.3.5a).
The NPC is `987457` (`npc_instance_reset`). The existing VoA teleporter is `987456`.

## Access

`InstanceTools.Reset.Use` is account/realm RBAC permission **100003**. Normal accounts receive no automatic grant.
The existing FeatureAccessMgr handles live refresh, target security, request deduplication and durable access receipts.
Realm security 2+ has the same access exception as the DM/PB modules, including with GM mode off.
Access does not make a purchase free and does not bypass the weekly allowance.

```text
.instance access status
.instance access status ACCOUNT
.instance access grant ACCOUNT --request-id support-1
.instance access revoke ACCOUNT --request-id support-2
.instance access operation OPERATION_ID
.instance limit
```

The `.i` alias is retained. Own access status works without the usage permission. Explicit account queries and
mutations require GM authority; offline names and `id:NUMBER` work. SOAP retains its native security-3 gate;
remote writes require a request ID. Revoke removes only the current realm's explicit grant. Global/inherited
rights or the GM exception can remain effective and are reported by status. No group member sponsors another buyer.

## Prices and weekly allowance

Prices are now GOLD-only configuration values for personal lockout purchases:

| Content | Party heroic | Raid10 | Raid25 | Raid20 | Raid40 |
|---|---:|---:|---:|---:|---:|
| WotLK | 100 | 1000 | 2500 | - | - |
| TBC | 50 | 250 | 625 | - | - |
| Classic | - | - | - | 100 | 200 |

See `ResetNPC.Price.*.Gold` in [the configuration](conf/instance-tools.conf.dist).
An explicit zero price is free; negative, malformed and overflowing prices make that category unavailable.
The SQL instance catalog still controls eligibility and optional labels. Its old gold/token columns no longer
add charges to this service. Catalog changes require restart; configured prices and limits reload normally.

`ResetNPC.Limits.PerWeek = 0` means unlimited. Any positive value is a separate maximum for each
character, instance and logical lock mode. Dungeons use this weekly rule too; old daily dungeon limits do not apply.
Every successful purchase is recorded, including with an unlimited allowance. Enabling a finite limit counts
purchases already made within the current week. A mode-sharing change cannot create a fresh allowance.

The week is a fixed **UTC** window, default Sunday 05:00 UTC. Configure numeric `Weekly.ResetDay` (0..6),
`Weekly.ResetTime` and `Weekly.TimeZone = UTC`; other timezones are rejected. There is no dependency on container TZ/DST.
Normal and heroic are one offer only where the core shares the lock, otherwise separate. Raid10 and raid25
always remain separate. Legacy raid size comes from actual map/difficulty data, not the name of the difficulty enum.
Ordinary normal dungeon resets and the core hourly entrance cap are outside this paid service.

## Player menu

English is the default (`InstanceTools.Locale = en`); Czech remains supported, with English fallback.
The NPC lists only the character's eligible permanent locks. Each paged row shows the actual size/mode and price.
Details show the character, full price, balance and weekly allowance before an explicit purchase confirmation.
Completed purchases show a receipt. No-access, loading, insufficient-gold, exhausted-limit and changed-offer states
have distinct messages. One purchase clears one logical lock; there is no discounted cross-mode or group reset.

Only the buyer's bind is removed. Every other locked character must buy its own reset.
A still-bound group leader can take the buyer back to the old instance; the menu explains this.
There is no automatic kick, group restructuring or reset of other characters, including bots.

## Installation and migration

Use the paired core changes shipped with this feature: dynamic-schema transaction guards, ordered personal bind
writes, and recovery disconnects that cannot overwrite an unresolved durable purchase with stale character saves.
Apply the new pending auth migration for permission 100003. A conflicting name/ID is not overwritten; access fails closed.
Keep the existing license and migration history. Published SQL migrations are immutable.

The module's existing custom updater appends `IR_20261220_paid_reset.sql` to the configured per-realm custom schema.
It preserves the legacy catalog/counters and creates `instance_reset_purchases`. Both CharacterDatabase and
WorldDatabase users need the appropriate access to the realm custom schema. Purchases require InnoDB for
`characters`, `character_instance`, `instance` and the purchase table, all reachable in the same character connection.
Automatic updates can be disabled only after an external migrator has prepared the schema.

When upgrading an old config, add the new GOLD prices, `Limits.PerWeek`, `Weekly.TimeZone`, numeric reset day
and English locale. `HeroicPerDay`, `RaidPerWeek`, `ApplyToMember` and group-reset settings do not govern paid resets.
The old combat/instance/group switches remain relevant only to the separate world boss feature.

The VoA teleport and optional world boss respawn keep their own price/token/limit rules and do not require the new
personal reset permission. World boss remains disabled by default. Their SQL catalogs and VoA destination settings remain.

## Transaction behavior

Money, the buyer's exact bind deletion and the immutable receipt are one ordered CharacterDatabase transaction.
A duplicate confirmation cannot charge twice. An absent/changed lock, exhausted quota or transaction failure
cannot partially consume a purchase. Shared instance/respawn data is not deleted by the module; native core cleanup
handles an actually unreferenced instance.

The purchase handler waits for the ordered worker result inside its existing world-session request so no later
player action/save can overwrite an in-flight debit. Database latency therefore delays that request and world update;
this is an infrequent NPC operation, not a per-tick background query. On uncertain COMMIT, the unique receipt is
read back. If it cannot be read, the session disconnects without further character/gold saves; login reloads durable
state. The economic transaction is never blindly repeated after an uncertain result.

## Validation

Native policy tests cover pricing, real legacy sizes, UTC week boundaries and mode sharing.
Native MySQL tests use only the explicitly configured `INSTANCE_TOOLS_TEST_DB` database `instance_tools_test`;
without it they are skipped. They execute the same purchase SQL builder used by the NPC, including rollback,
exact-character isolation, duplicate receipts and unlimited-to-finite allowance changes.
Core tests cover guard cloning and stale-save quarantine. Client UI acceptance is a separate check.

## Credits and license

Original module and VoA/world-boss features: [BeardBear33/mod-instance-tools](https://github.com/BeardBear33/mod-instance-tools).
Mortoize maintains this fork and its personal reset integration. Existing author credits are preserved.
Licensed under the [GNU Affero General Public License v3.0](LICENSE).
