#pragma once

#include "CoreMinimal.h"

/**
 * A pull on some of the liquid toward a set of rods, as magnets have on a magnetic liquid: a force on every part of it, as its weight is. The
 * liquid gathers round the rods and goes where they go. One ball for a rod makes it an orb, the bones of an animal the animal, the limbs of
 * somebody a coat that closes over them, and a slack pull a puddle that stays together. All else it does because it is the liquid it is: it
 * bounces, flattens as it lands, throws drops, draws strings, and pours through bars and closes again behind them.
 *
 * What it pulls with grows evenly from nothing on a rod's axis, so that all of the rods are covered alike, thick ones thickly and thin ones
 * thinly, however much liquid there is of it.
 */
struct SOMALIQUID_API FSomaFluidPull
{
	struct FRod
	{
		/** Its two ends (one place: a ball), where they are at the end of the frame, and how each goes (cm/s: over the frame it goes there evenly). */
		FVector3f A = FVector3f::ZeroVector, B = FVector3f::ZeroVector;
		FVector3f GoesA = FVector3f::ZeroVector, GoesB = FVector3f::ZeroVector;
		/** How thick the liquid is to lie round it at either end (cm from its axis). */
		float WideA = 10.f, WideB = 10.f;
	};
	TArray<FRod> Rods;
	/** Which liquids it pulls on, by their numbers: a bit for each (all, as it comes). */
	uint32 Kinds[8] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };
	/** How hard: what it is worth to the liquid to come from the surface of a rod to its axis (cm2/s2: 980 times so many cm of falling). */
	float Worth = 88000.f;
	/** Never harder than this (cm/s2). */
	float Most = 12000.f;
	/** How the liquid's going is brought to that of the rods (per second). */
	float Drag = 12.f;
	/** How much of its weight is carried (0 to 1). */
	float Carries = 0.f;
	/** What lies further from every rod than so many times how wide that is, is let go of. (Over the last third of the way there it pulls less and less.) */
	float Loses = 4.f;
	/**
	 * Experimental. It has no place of its own, and draws what it holds toward the middle of all of that, which is reckoned afresh in each step: so it moves none of it anywhere, and holds it together as
	 * a skin would that is round it. It is a blob then, which lies there as a ball that has sunk in a little, wobbles, rolls, flies and bounces whole (USomaBlobComponent is one). One rod, a ball as large as
	 * the blob is (WideA), put where its middle is at first; from then on it goes along by itself, and need not be set again. Drag and Carries count for nothing then, and Most says only from how far off
	 * what is solid is looked for. What it pulls on is a liquid that nothing else pulls on: two blobs of one number would be one.
	 */
	bool bToItsMiddle = false;
	/**
	 * Experimental. Whether the liquid that it pulls on is held by it, as the liquid of a creature's body is: then that doesn't dry up, goes into no pool and down no drain, and no TakeWhere, ClearWhere or Dry of USomaFluidComponent
	 * takes it. Off: a force and nothing else, like a gravity that points to the rods. What it pulls on is loose liquid all the same, and GetPulled and TakePulled find nothing in it.
	 */
	bool bHolds = true;

	bool IsOn(int32 Kind) const { return (Kinds[(Kind >> 5) & 7] >> (Kind & 31) & 1u) != 0; }
	/** Pulls on this liquid too, or no more. */
	void SetOn(int32 Kind, bool bOn = true) { uint32& Of = Kinds[(Kind >> 5) & 7]; Of = bOn ? Of | 1u << (Kind & 31) : Of & ~(1u << (Kind & 31)); }
	/** Pulls on none, until SetOn. */
	void SetOnNone() { for (uint32& Of : Kinds) { Of = 0; } }
	/** How far off a place is from the rod it is nearest to, as a share of how wide that is there (past Loses: it is let go of); and which way it is off that, how wide it is, and how it goes. So long (s) before the frame's end. */
	float ShareAt(const FVector3f& P, float Before, FVector3f& OutOff, float& OutWide, FVector3f& OutGoes) const;
	/** Whether liquid at a place is in its reach, as the rods are so long (s) before the frame's end. */
	bool Reaches(const FVector3f& P, float Before = 0.f) const;
	/** What a step of Dt that begins so long (s) before the frame's end makes of the speed of liquid that is at P. (Reckoned for where it is at the step's end, so that a hard pull does not throw it past.) */
	FVector3f On(const FVector3f& P, const FVector3f& Speed, const FVector3f& Gravity, float Dt, float Before) const;
};
