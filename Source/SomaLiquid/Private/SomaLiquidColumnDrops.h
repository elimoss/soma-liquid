#pragma once

#include "CoreMinimal.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquids.h"
#include "Subsystems/WorldSubsystem.h"
#include "SomaLiquidColumnDrops.generated.h"

class UActorComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USomaFluidComponent;

/** The plugin's material for a column's surface (ESomaLiquidSurface::Column) or its drops (Loose) in this look, with a light of its own (USomaLiquidColumnComponent::Glow). */
UMaterialInstanceDynamic* SomaColumnLooks(UObject* Outer, ESomaLiquidSurface Surface, const FSomaLiquidLook& Look, const FLinearColor& Glow, float GlowDeep);
/** Sets that light on a material that was made so. */
void SomaColumnLit(UMaterialInstanceDynamic& Is, const FLinearColor& Glow, float GlowDeep);
/** How lively the surface of a column of this liquid is: 1 for water, next to nothing for honey. Short waves and foam die away in a thick liquid as fast as they come. */
float SomaColumnLively(const FSomaLiquidBehaviour& Is);
/** The same liquid for a column's drops, which leave no film on anybody, drawn in this material. */
FSomaLiquid SomaColumnLeavesNothing(FSomaLiquid Is, UMaterialInterface* DrawnIn);

/**
 * The loose liquid that the columns of a world throw their drops into (USomaLiquidColumnComponent, USomaLiquidPillarComponent). Those with drops of one size share one: each such component has buffers, a pass for its skin and a draw of its own. Within it every column has a liquid number of
 * its own, by which its gravity and nobody else's acts on its drops, and by which they find back to it.
 */
UCLASS()
class USomaLiquidColumnDrops : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** The one of the world that this is in. None outside of play. */
	static USomaLiquidColumnDrops* Of(const UObject* In);

	/** Whether a drop at a place with a velocity (the world, cm and cm/s) falls into a column within so many seconds: the column has taken it in then. */
	using FCatches = TFunction<bool(const FVector& At, const FVector& Going, double Seconds)>;

	/** The loose liquid for a column with drops of this size (cm), made if there is none yet. It ticks after that column. */
	USomaFluidComponent* Joins(UActorComponent& Column, float DropSize);
	/** The material of the drops of all columns that are of this liquid and glow so. A column's earlier one is used again once no other column wears it. */
	UMaterialInterface* Wears(UActorComponent& Column, const FSomaLiquid& Liquid, const FLinearColor& Glow, float GlowDeep);
	/** The number that a column's drops have in it, from now on (INDEX_NONE: it has none any more), and what takes them in. */
	void Tells(UActorComponent& Column, USomaFluidComponent& Drops, int32 Kind, FCatches Catches = nullptr);

	virtual void Deinitialize() override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FOwn
	{
		TWeakObjectPtr<UActorComponent> Column;
		FCatches Catches;
	};
	struct FShared
	{
		float DropSize = 0.f;
		TWeakObjectPtr<USomaFluidComponent> Drops;
		/** By the number of a liquid: whose drops those are. */
		TArray<FOwn> Of;
	};
	struct FWorn
	{
		FSomaLiquid Is;
		FLinearColor Glow;
		float GlowDeep = 0.f;
		TArray<TWeakObjectPtr<UActorComponent>> By;
	};
	void TakesBack(int32 Which, float Dt);

	TArray<FShared> Shared;
	/** The materials that Wears has made, and what each of them is of. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Skins;
	TArray<FWorn> SkinsOf;
};
