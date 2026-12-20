// SPDX-License-Identifier: AGPL-3.0-or-later
namespace InstanceTools
{
void RegisterPaidInstanceReset();
}
void RegisterInstanceToolsCustomsUpdater();
void RegisterVoATeleporter();

void Addmod_instance_toolsScripts()
{
    RegisterInstanceToolsCustomsUpdater();
    InstanceTools::RegisterPaidInstanceReset();
    RegisterVoATeleporter();
}
