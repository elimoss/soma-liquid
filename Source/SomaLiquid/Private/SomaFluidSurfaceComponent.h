#pragma once

#include "CoreMinimal.h"
#include <atomic>
#include "Components/MeshComponent.h"
#include "DynamicMeshBuilder.h"
#include "SomaFluidSurfaceComponent.generated.h"

class FSomaFluidGpuSkin;

/** What a liquid's skin is drawn from: handed whole from the game to the renderer each frame. */
struct FSomaFluidSurfaceMesh
{
	TArray<FDynamicMeshVertex> Vertices;
	TArray<uint32> Indices;
	/** How many pairs of texture coordinates its material reads: one; five for a skin over several liquids (the last four: how much of each of eight looks there is). */
	int32 Coordinates = 1;
};

/**
 * Draws the skin of a liquid (FSomaFluidSurface): a mesh that is all new each frame. USomaFluidComponent makes one
 * for each liquid it holds; it is not for placing in a level, and has nothing to set but its material.
 */
UCLASS(NotBlueprintable, NotPlaceable, ClassGroup = Soma, meta = (DisplayName = "Soma Fluid Surface"))
class SOMALIQUID_API USomaFluidSurfaceComponent : public UMeshComponent
{
	GENERATED_BODY()

public:
	USomaFluidSurfaceComponent();

	/** The skin to draw from now on, in this component's own space, and a box round it. */
	void SetSurface(TSharedPtr<const FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> InMesh, const FBox& InBox);

	/** Or: a skin that the graphics chip makes and keeps, drawn from where it is, in this component's own space, and a box round it. (None: there is nothing to draw.) */
	void SetChipSkin(const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe>& InSkin, const FBox& InBox);

	/** Whether it casts shadows and takes decals, as something solid does (FSomaLiquid::bLooksSolid). As it comes: no. */
	void SetLooksSolid(bool bSolid);

	/** The skin that the graphics chip keeps, if this draws one, and the box round what is drawn, in this component's own space: for what mirrors show of it (USomaLiquidMirrors). */
	const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe>& GetChipSkin() const { return ChipSkin; }
	const FBox& GetBox() const { return Box; }
	/** The number of the frame in which anybody last had it before them (a player, a mirror, a picture in the picture): by the drawing thread's word, so it is one or two frames behind. */
	uint32 LastDrawnIn() const { return DrawnIn->load(std::memory_order_relaxed); }
	/** Rays meet it, as its solid twin for them (USomaLiquidMirrors): so it is before somebody, and its skin is wanted anew, with nobody looking at it itself. */
	void MetByRays() const { DrawnIn->store(uint32(GFrameCounter), std::memory_order_relaxed); }

	virtual void OnRegister() override;
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into) override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual int32 GetNumMaterials() const override { return 1; }

private:
	TSharedPtr<const FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> Mesh;
	TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> ChipSkin;
	TSharedRef<std::atomic<uint32>, ESPMode::ThreadSafe> DrawnIn = MakeShared<std::atomic<uint32>, ESPMode::ThreadSafe>(0u);
	FBox Box = FBox(ForceInit);
};
