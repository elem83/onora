#pragma once

namespace onora {
class ScriptRegistry;
}

namespace onora::gameplay {

void registerSandboxScripts(ScriptRegistry& registry);
void unregisterSandboxScripts(ScriptRegistry& registry);
void registerWalkingSimScripts(ScriptRegistry& registry);
void unregisterWalkingSimScripts(ScriptRegistry& registry);

#if defined(ONORA_STATIC_GAME_MODULE)
void registerSandboxScripts();
#endif

}  // namespace onora::gameplay
