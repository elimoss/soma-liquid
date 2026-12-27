#include "SomaLiquidPipelines.h"

#include "Components/MeshComponent.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/World.h"
#include "LocalVertexFactory.h"
#include "Materials/MaterialInterface.h"
#include "PSOPrecache.h"
#include "PSOPrecacheComponent.h"
#include "RHIGlobals.h"
#include "SomaFluidGpu.h"

void SomaLiquidPipelines::Says(const UMeshComponent& Mesh, const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into)
{
	// (where a chip's programs can't fetch a mesh's corners by themselves, a phone's, a pipeline hangs on how the corners lie in memory as well: there it is made as it is first drawn)
	if (!RHISupportsManualVertexFetch(GMaxRHIShaderPlatform))
	{
		return;
	}
	FMaterialInterfacePSOPrecacheParams One;
	One.PSOPrecacheParams = How;
	One.PSOPrecacheParams.bReverseCulling = Mesh.GetRenderMatrix().Determinant() < 0.0;
	One.VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));
	for (UMaterialInterface* Material : Mesh.OverrideMaterials)
	{
		if (Material)
		{
			One.MaterialInterface = Material;
			AddMaterialInterfacePSOPrecacheParamsToList(One, Into);
		}
	}
}

void SomaLiquidPipelines::Readies(const UActorComponent& Who)
{
	if (const UWorld* World = Who.GetWorld(); World && World->IsGameWorld())
	{
		FSomaFluidGpu::MakesReady();
	}
}

bool SomaLiquidPipelines::Waits(UMeshComponent& Mesh)
{
	return Mesh.GetPSOPrecacheComponentData().IsPSOPrecacheCalled() && Mesh.CheckPSOPrecachingAndBoostPriority()
		&& GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::DelayUntilPSOPrecached;
}
