#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "SomaLiquidCardMeshComponent.generated.h"

/**
 * The engine's procedural mesh, made and changed the same way (CreateMeshSection, UpdateMeshSection), but drawn by a proxy of its own, which gives Lumen how its outside is lit ("cards", in a
 * box round it that goes along with it): the engine's own offers none, and is black in every mirror with hardware ray tracing.
 *
 * Call UpdateMeshSection and SetMeshSectionVisible through this type: the engine's own functions of those names take the proxy to be the engine's.
 */
UCLASS(NotBlueprintable, NotPlaceable, HideFunctions = (UpdateMeshSection, UpdateMeshSection_LinearColor, SetMeshSectionVisible))
class USomaLiquidCardMeshComponent : public UProceduralMeshComponent
{
	GENERATED_BODY()

public:
	USomaLiquidCardMeshComponent(const FObjectInitializer& ObjectInitializer);

	/** As the engine's, for a section that has as many points as before: what is given empty stays as it is. */
	void UpdateMeshSection(int32 SectionIndex, const TArray<FVector>& Vertices, const TArray<FVector>& Normals, const TArray<FVector2D>& UV0,
		const TArray<FColor>& VertexColors, const TArray<FProcMeshTangent>& Tangents);
	void SetMeshSectionVisible(int32 SectionIndex, bool bNewVisibility);

	virtual void OnRegister() override;
	/** (a finished game has its pipelines made before it is first drawn, and shows it once they are ready) */
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into) override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

private:
	/** The box round all its sections, in its own space. */
	FBox Box() const;
	/** Whether it has outgrown the box its light is kept in, or is lost in it. */
	bool HasOutgrownCards(const FBox& All) const;

	/** Half the size of the box its cards are in (its middle goes along with the mesh's): larger than the mesh, so that they stay as they are while it bends and stretches. */
	FVector CardsHalf = FVector::ZeroVector;
};
