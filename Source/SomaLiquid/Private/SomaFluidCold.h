#pragma once

#include "CoreMinimal.h"
#include "SomaCold.h"
#include "SomaFluidSolver.h"

struct FSomaLiquid;

/**
 * What cold does to loose liquid (USomaFluidComponent, which is an ISomaChills). The solver goes by how cold each particle is, and by which of them are set (FSomaFluidSolver::Cold and Stays), and changes neither: that is
 * done here, once a frame, between its steps.
 *
 * - Cold makes liquid harder to shear, as far as that one Hardens. As long as it blows over liquid that flies, it holds that back as well: a stream or a jet slows to a crawl in it.
 * - What is as cold as can be, hardly moves, and rests on something that stands still, or on what has set there already, sets: it is solid, and stays where it is. So a puddle sets where it lies, and what runs down onto it
 *   builds up on it. In the air nothing sets that hangs together with nothing: that falls, as a lump.
 * - What has set and rests on nothing any more, for that has given way or gone off, is let go of within a tenth of a second.
 * - Next to somebody's skin nothing sets, and what somebody or something pushes into breaks: nobody is walled in by it, and nobody walks through it as if it weren't there without leaving a mark. What is drawn by itself
 *   and stands just as it is, a basin or a cloth that hangs still, is no skin (FSomaFluidSolids::IsSkin): on that it sets as on a floor.
 * - What the game has set for good (USomaFluidComponent::SetAll) cold only comes to and goes from, as frost on it: it holds what sets against it, and nothing here lets go of it.
 * - It stays so for as long as the cold said (FSomaCold::StaysFor), some lumps of it longer than others, and its outside less long than its inside. Then it is liquid, thick at first.
 * - Warmth is the same the other way round.
 *
 * A liquid that only gets thicker (FSomaLiquidBehaviour::Hardens below 1) never sets.
 */
class FSomaFluidCold
{
public:
	/** Some comes: it goes in with the next Keep. */
	void Comes(const FSomaCold& Cold);
	/** What is frozen next to a place, as far off as Round, holds on to it until the next Keep as if something still stood there: a spout that has frozen up, a wire mesh. */
	void HoldsAt(const FVector& At, float Round) { Holders.Emplace(At, Round); }
	/** Whether there is anything to do. */
	bool IsAny() const { return Waits.Num() > 0 || bAny; }
	/** Some was put in cold (Keep finds out by itself when none is any more). */
	void HasSome() { bAny = true; }
	/** There is no liquid: what waited comes to nothing. */
	void Forgets();

	/** What it goes by: the solver, between its steps; what was solid to the last of those; the liquids by their number; where the solver's space begins; and whether a part of what is solid lies loose, and whether something holds a particle (FSomaFluidPull). */
	struct FBy
	{
		FSomaFluidSolver& Sim;
		const FSomaFluidSolids& Solids;
		TConstArrayView<FSomaLiquid> Liquids;
		FVector Origin = FVector::ZeroVector;
		TFunctionRef<bool(int32 Part)> IsLoose;
		TFunctionRef<bool(int32 Particle)> IsHeld;
	};
	void Keep(const FBy& By, float Dt);

	/** What has set and what has given way since it was last asked: how many particles, and about where (the world's space). Whether that is due to be told: a few times a second. */
	struct FNews
	{
		int32 Num = 0;
		FVector Sum = FVector::ZeroVector;
		void Adds(const FVector& At) { ++Num; Sum += At; }
	};
	bool TakesNews(double Now, FNews& OutSets, FNews& OutGives);

	/** How many are cold at all, and how many of them are set. */
	int32 NumCold = 0;
	int32 NumSet = 0;
	/** What the last Keep took (ms). */
	double TookMs = 0.0;

	/** So long after what is set was warm again, or somebody broke it, it is no colder than this (as a share of the way): what is less cold does not set. */
	static constexpr float Enough = 0.97f;
	static constexpr float Broken = 0.7f;

private:
	TArray<FSomaCold> Waits;
	TArray<TPair<FVector, float>> Holders;
	bool bAny = false;
	/** How long what has thawed takes to be as it was (s), as the last cold said. */
	float ThawsIn = 2.5f;
	/** Since when it was last found out what rests on what (s). */
	float Since = 1.e9f;
	FNews Sets;
	FNews Gives;
	double ToldAt = -1.e9;

	/** Finds what rests on something still, sets that, and lets go of what has set and doesn't. */
	void Rests(const FBy& By, TConstArrayView<float> Hardens);
	/** For that: what might, by the cells they lie in; whether each does; and those whose neighbours are still to be looked at. */
	TArray<int32> Might;
	TArray<int32> First;
	TArray<int32> Next;
	TBitArray<> Does;
	TArray<int32> Looks;
};
