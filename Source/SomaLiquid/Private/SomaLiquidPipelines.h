#pragma once

#include "CoreMinimal.h"
#include "PSOPrecacheFwd.h"

class UActorComponent;
class UMeshComponent;

/**
 * The pipelines of a mesh that the liquid makes in play: what the graphics chip needs to have ready before it can draw a thing, 5 to 50 ms for each. A finished game makes
 * them as soon as the thing is there, and shows it once they are ready, for every mesh that says how it will be drawn. One that doesn't has them made as it is first
 * drawn, and the picture waits. (The editor's program makes none ahead, also when it plays a game.)
 */
namespace SomaLiquidPipelines
{
	/** For its CollectPSOPrecacheData: it is drawn with the materials that it was given, its corners as Unreal's plain meshes have them (FLocalVertexFactory). */
	void Says(const UMeshComponent& Mesh, const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into);

	/** For its CreateSceneProxy: they are being made still, and it is not to be drawn until then (r.PSOPrecache.ProxyCreationStrategy 1, as the engine comes). Unreal asks for the proxy again when they are ready. */
	bool Waits(UMeshComponent& Mesh);

	/** For the OnRegister of whatever brings liquid into a level: if that is one that is played, the programs that its drops need are made ready now, and not as the first of them falls (FSomaFluidGpu::MakesReady). */
	void Readies(const UActorComponent& Who);
}
