#pragma once

#include "CoreMinimal.h"
#include "SomaLiquidWash.generated.h"

/**
 * Experimental. Something clean that runs down over a body and takes off what sticks to it, place by place: a shower, a waterfall, a
 * bucket of water. It says where it runs and how much of what is there goes this time. Every liquid that has left
 * something on a body takes that much of it off (USomaLiquids::WashBody), and something of a game's own does on USomaLiquids::OnBodyWashed.
 *
 * It comes down along a line, from From to To. A place on the body that is higher than To has it running over it, one that is lower
 * not yet: a shower lets To sink while the body stands in it, so that it is clean from the top down.
 *
 * It need not be clean: what is left where it has run is the liquid With. With glue there, and bLeavesSticky, a body is covered with that
 * from the top down, and whatever else was on it is gone.
 */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaLiquidWash
{
	GENERATED_BODY()

	/** Where it comes from: the upper end of the line that it comes down along (in the world). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FVector From = FVector::ZeroVector;

	/** How far down it has come: the lower end of that line (in the world). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FVector To = FVector::ZeroVector;

	/** How far off that line it runs (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Radius = 40.f;

	/** Over how many cm beyond that it thins out to nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Fades = 12.f;

	/** It runs down in streaks: in some places it has come so much further, and in others so much less far (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Streaks = 12.f;

	/**
	 * How much of what is on a place that it runs over goes this time: 0, none of it; 1, all. For one that goes on, each frame
	 * 1 - exp(-Rate * DeltaSeconds): with a Rate of 5 a second, nine tenths are gone after half a second (OfRate).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Takes = 1.f;

	/** The name of the liquid that washes (FSomaLiquid::Name), which is what is left where it has run. None: the body is dry there. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FName With;

	/**
	 * Of a liquid With that sticks: it lies there as if it had been poured over them, and a place is as sticky as that. Off: only its film is left there, as of glue
	 * that spreads over somebody by itself, and how sticky a place is stays as it was. One that does not stick takes that off either way.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bLeavesSticky = false;

	/** The names of the liquids that it takes off. Empty: every liquid but the one that it washes with, and but those that stick more than that one if it doesn't rinse (FSomaLiquidBehaviour::bRinses): water takes glue off, oil doesn't. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TArray<FName> Off;

	/** How much of what is at a place goes this time (0 to 1): Takes where it runs, nothing where it does not reach or has not come yet. */
	float At(const FVector& Place) const;

	/** What is left of what was at a place (0 to 1: 1 is all of it), once all of these have run over it. */
	static float Leaves(TConstArrayView<FSomaLiquidWash> Washes, const FVector& Place);

	/** Whether it takes off a liquid of that name, be it out of a pool or not. */
	bool TakesOff(FName Liquid) const;

	/**
	 * What comes up out of a pool, and drips off whoever was in it, is a liquid of its own to the world's loose liquid (the pool shows what film it leaves): under the pool's name for it with
	 * _Pool after it. InPool gives that name, and OutOfPool the one without it: which liquid it is, wherever it comes from.
	 */
	static FName InPool(FName Liquid);
	static FName OutOfPool(FName Liquid);

	/** What Takes is for one that goes on: so much a second (Rate), over so long (s). */
	static float OfRate(float Rate, float DeltaSeconds) { return 1.f - FMath::Exp(-FMath::Max(Rate, 0.f) * FMath::Max(DeltaSeconds, 0.f)); }
};
