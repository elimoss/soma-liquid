#include "SomaPlainMeshComponent.h"

#include "SomaLiquidPipelines.h"

void USomaPlainMeshComponent::OnRegister()
{
	Super::OnRegister();
	PrecachePSOs();
}

void USomaPlainMeshComponent::CollectPSOPrecacheData(const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into)
{
	SomaLiquidPipelines::Says(*this, How, Into);
}

FPrimitiveSceneProxy* USomaPlainMeshComponent::CreateSceneProxy()
{
	return SomaLiquidPipelines::Waits(*this) ? nullptr : Super::CreateSceneProxy();
}
