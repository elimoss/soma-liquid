using UnrealBuildTool;

/**
 * What of the plugin runs on the graphics chip. A module of its own because the engine takes shaders only from
 * modules that are loaded before it puts its shaders together (LoadingPhase PostConfigInit), and nothing of a game
 * can be there yet then: it knows nothing of the module SomaLiquid, which uses it.
 */
public class SomaLiquidShaders : ModuleRules
{
	public SomaLiquidShaders(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Projects", "RenderCore", "RHI" });
	}
}
