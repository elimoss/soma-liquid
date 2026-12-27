#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "SomaLiquids.h"
#include "SomaLiquidAsset.generated.h"

/**
 * Experimental. A liquid saved as a file in the editor, so that another one is a choice from a list. In the content browser: Add,
 * Miscellaneous, Data Asset, Soma Liquid Asset. A pool and a spout are told of it by their LiquidAsset; whatever else takes a liquid
 * (USomaFluidComponent::AddLiquidOf) is given GetLiquid().
 */
UCLASS(BlueprintType)
class SOMALIQUID_API USomaLiquidAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	/** The liquid: how it moves and how it looks. As it comes, clear water. It needs no name: without one it goes by the file's. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Soma")
	FSomaLiquid Liquid;

	/** The liquid, by the file's name if it has none of its own: so every spout and pool with this file has one and the same. */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	FSomaLiquid GetLiquid() const;

#if WITH_EDITORONLY_DATA
	/** One of the plugin's own to start from: choose it here, then press Take Its Numbers. */
	UPROPERTY(EditAnywhere, Category = "Soma")
	ESomaLiquidPreset StartFrom = ESomaLiquidPreset::Honey;
#endif

#if WITH_EDITOR
	/** Fills in every number of the liquid from StartFrom. What was set there goes. */
	UFUNCTION(CallInEditor, Category = "Soma")
	void TakeItsNumbers();
#endif
};
