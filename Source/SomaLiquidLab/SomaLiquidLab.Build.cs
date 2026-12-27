using UnrealBuildTool;

// A bare room to look at the plugin's liquids in, and to film them for the README. It uses the plugin as a game does, by its public headers alone, and is in no finished game (UncookedOnly).
public class SomaLiquidLab : ModuleRules
{
	public SomaLiquidLab(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "RenderCore", "SomaLiquid" });
	}
}
