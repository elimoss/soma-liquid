using UnrealBuildTool;

public class SomaLiquid : ModuleRules
{
	public SomaLiquid(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "ProceduralMeshComponent" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Chaos", "ImageCore", "PhysicsCore", "RenderCore", "Renderer", "RHI", "SomaLiquidShaders" });
	}
}
