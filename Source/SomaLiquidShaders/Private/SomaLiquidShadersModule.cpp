#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

/** Tells the engine where the plugin's shaders are: /Plugin/SomaLiquid is Plugins/SomaLiquid/Shaders. */
class FSomaLiquidShadersModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("SomaLiquid")); Plugin.IsValid() && !AllShaderSourceDirectoryMappings().Contains(TEXT("/Plugin/SomaLiquid")))
		{
			AddShaderSourceDirectoryMapping(TEXT("/Plugin/SomaLiquid"), FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders")));
		}
	}
};

IMPLEMENT_MODULE(FSomaLiquidShadersModule, SomaLiquidShaders)
