#pragma once

#include "CoreMinimal.h"
#include "SomaFluidPatch.generated.h"

/**
 * Experimental. Some of a world's loose liquid: what of it lies, runs or hangs in one cube of the world (USomaFluidComponent::GetPatches). For
 * whoever looks after all of it: has some of it dry up (USomaFluidBudgetComponent does), counts it, or leads somebody round it.
 */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaFluidPatch
{
	GENERATED_BODY()

	/**
	 * Which cube it is, and how far across those are (cm). The world is laid out in them, so it is the same one the next time. Their sides are
	 * waves and not planes: where a patch has dried up, what is left beside it does not end in a straight line.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FIntVector Cube = FIntVector::ZeroValue;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Across = 50.f;

	/** The middle of what there is of it, and the box that takes up (the world). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector Middle = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FBox Box = FBox(ForceInit);

	/** Whether any of that box may be in the picture of a player (as USomaFluidComponent::bRestsUnseen goes by it). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	bool bSeen = true;

	/** For how long it has been put away, unseen or lying still in sight, and has cost nothing (s; 0: it isn't: USomaFluidComponent::bRestsUnseen, bRestsSeen). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float AwayFor = 0.f;

	/** And if it isn't, for how long it has been back since it, or what hangs together with it, last was (s): next to nothing where somebody has just come to a puddle. Very long: it never was. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float AwakeFor = 1.e9f;

	/** How many particles it is. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Num = 0;

	/** Of those, how many something has hold of: a pull (what a creature of liquid is made of), a pipe that they have yet to come out of, an orb that they are part of and that flies. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Held = 0;

	/** How many lie on a body, on what it wears, or on a sheet that is drawn over it. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 OnBodies = 0;

	/** How many lie in a basin (USomaFluidComponent::AddBasin): those are there to stay. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Stays = 0;

	/** How many are drying up already (USomaFluidComponent::Dry). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Drying = 0;

	/** Whether something has hold of any, or any lies on a body, here or in a cube beside this one: what somebody stands in, and what a creature is about to gather up again. And a stream that is put away together with its mouth. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	bool bInUse = false;

	/** How long ago the last of them came out (s): next to nothing where a stream goes by, or falls in. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Youngest = 0.f;

	/** How long it has lain still (s): what of it touches something, on average. 0: it runs, or hangs in the air. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float LiesStill = 0.f;

	/** How thick it lies on what it lies on, on average (cm; 0: none of it lies on anything). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Thick = 0.f;

	/** The number of the liquid that most of it is (USomaFluidComponent::GetLiquid). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Liquid = 0;

	/** How much of it is loose: held by nothing, on nobody, in no basin, and not on its way out already. */
	int32 Loose() const { return FMath::Max(Num - Held - OnBodies - Stays - Drying, 0); }
};
