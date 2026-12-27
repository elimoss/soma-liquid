#pragma once

#include "CoreMinimal.h"
#include "Components/MeshComponent.h"
#include "SomaLiquidTwinGpu.h"
#include "SomaLiquidTwinComponent.generated.h"

class FSomaFluidGpuSkin;
class UMaterialInstanceDynamic;
class USomaFluidSurfaceComponent;
class UTexture;

/**
 * The skin of a liquid as mirrors have it (USomaLiquidMirrors makes one for each, and says why): met by rays and lit for them, and
 * drawn nowhere else. It is attached to what draws the liquid itself and goes where that goes.
 */
UCLASS(NotBlueprintable, NotPlaceable, ClassGroup = Soma, meta = (DisplayName = "Soma Liquid Twin"))
class USomaLiquidTwinComponent : public UMeshComponent
{
	GENERATED_BODY()

public:
	USomaLiquidTwinComponent();

	/** Whose twin it is. */
	TWeakObjectPtr<USomaFluidSurfaceComponent> Of;

	/** Takes over the liquid's look as it is now. */
	void Dress();
	/** Takes over the liquid's skin and its box as they are now: before a frame's changes are sent to the renderer. */
	void Take();
	/** Has what rays meet built from that skin: when the frame's own work on it has been sent. SeenThrough: USomaLiquidMirrors has it. */
	void Build(float SeenThrough);

	/** Whether rays can be shown a material as it is: neither water shading nor see-through. */
	static bool IsSolid(const UMaterialInterface& Look);
	/** Each number of a liquid's look, from the material that it is drawn in to a twin's. What the first has none of stays as a look comes. */
	static void LookOf(const UMaterialInterface& From, UMaterialInstanceDynamic& To);

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual int32 GetNumMaterials() const override { return 1; }

private:
	TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> Skin;
	/** The box round the skin, in this component's own space; and half the size of the one its light is kept in, which is larger, so that it need not be made anew at every ripple. */
	FBox Box = FBox(ForceInit);
	FVector CardsHalf = FVector::ZeroVector;
	/** The solid look, if the liquid's own is not solid itself. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Solid;
	/** What says how much is seen through it; and for several liquids in one skin the table of their looks. */
	FSomaLiquidTwinLook Its;
	TWeakObjectPtr<UTexture> Table;
};
