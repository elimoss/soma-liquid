using UnrealBuildTool;

public class SomaLiquidEditor : ModuleRules
{
	public SomaLiquidEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "SomaLiquid" });
		PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "AssetRegistry", "Landscape", "PhysicsCore", "ProceduralMeshComponent", "RenderCore", "RHI", "SomaLiquidShaders" });
		PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("SomaLiquid"), "Private"));
	}
}
