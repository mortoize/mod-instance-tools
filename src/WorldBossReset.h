// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "Define.h"

class Creature;
class Player;
class ChatHandler;

namespace InstanceTools
{
void ConfigureWorldBoss();
void ForgetWorldBoss(uint32 guid);
void AddWorldBossMenu(Player* player);
void ShowWorldBossLimits(ChatHandler* handler);
bool HandleWorldBossSelect(Player* player, Creature* creature, uint32 action);
void ShowResetRoot(Player* player, Creature* creature);
} // namespace InstanceTools
