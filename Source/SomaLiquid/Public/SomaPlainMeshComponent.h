#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "SomaPlainMeshComponent.generated.h"

/**
 * The engine's procedural mesh, drawn as the engine draws it, for what the liquid has no way of its own to draw (a pool's surface, the film on something wet). It only tells Unreal
 * ahead what it will be drawn with, which the engine's doesn't (SomaLiquidPipelines.h).
 */
UCLASS(NotBlueprintable, NotPlaceable, ClassGroup = Soma, meta = (DisplayName = "Soma Plain Mesh"))
class SOMALIQUID_API USomaPlainMeshComponent : public UProceduralMeshComponent
{
	GENERATED_BODY()

public:
	virtual void OnRegister() override;
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into) override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
};
