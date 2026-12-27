#pragma once

#include "CoreMinimal.h"
#include "SomaFluidHolds.h"
#include "SomaFluidPatch.h"
#include "SomaFluidSolver.h"

/**
 * Loose liquid that dries up: what whoever looks after it has picked (USomaFluidComponent::Dry), what makes room for more (MakeRoom), and what has been out for
 * long enough (DriesIn). And what there is to pick from, cube by cube of the world (USomaFluidComponent::GetPatches).
 *
 * Of what dries there is less and less to be seen (FSomaFluidSolver::Shows), and it is taken out when there is nothing left of that. So a film sinks into
 * what it lies on, first where it is barest, at its edge; a drop grows small; and a heap goes from the top down, three particles deep of it at a time. Until
 * it is taken out it is liquid like any other, which runs, sticks, and closes up where some has gone.
 *
 * Nothing of it waits for the graphics chip. Goes is called in the liquid's tick, when the last steps are there; the others at any time.
 */
class FSomaFluidDrying
{
public:
	/** Which particles, by their numbers. */
	using FWhich = TFunctionRef<bool(int32 Particle)>;
	/** What there is of it, by cubes so far across. Origin: where the solver's space is in the world. Lay: what was solid to the last steps. Stays: what is there to stay. */
	void Patches(const FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, const FVector& Origin, float Across, FWhich Stays, TArray<FSomaFluidPatch>& Out);
	/** From now on IsPicked says whether a place in the solver's space is in one of those that are put away, or (not bAway) in one of the others. Whether there are any. */
	bool Picks(const TArray<FSomaFluidPatch>& Of, bool bAway, const FVector& Origin);
	bool IsPicked(const FVector3f& At) const { return Table.Find(Cubes.At(At)) != INDEX_NONE; }
	/**
	 * What IsToGo says begins to dry, and is gone after so many seconds: but for what something has hold of, and what lies on a body. Most, if it isn't 0: no
	 * more than so many particles, the barest of them. Gives how many that is.
	 */
	int32 Dry(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich IsToGo, float Seconds, int32 Most);
	/** Those begin to dry that have been out the longest, but for the same, and for what Stays says. How many of them. */
	int32 DryOldest(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich Stays, float Seconds, int32 Many);
	/**
	 * So many are taken out at once: what has dried up the furthest, then what has lain still for longer than LiesFor, the longest first, then (bAny) what has
	 * been out the longest, on a body last of all. Never what something has hold of, what has only just come, or what Stays says. How many went.
	 */
	int32 AtOnce(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich Stays, float LiesFor, bool bAny, int32 Many);
	/** How many would, if there were no end to it. */
	int32 MayGoAtOnce(const FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich Stays, float LiesFor, bool bAny) const;
	/**
	 * Once a frame: takes out what has dried up in it, and gives how many particles that was. What has come onto a body since it began to dry, or into
	 * something's hold, grows whole again. After (s; 0: nothing does): what has been out for so long dries by itself, wherever it lies, on a body too, and
	 * is gone half as long again after that (USomaFluidComponent::DriesIn).
	 */
	int32 Goes(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, float Dt, float After);
	/** How many are drying. */
	int32 GetNum() const { return Num; }
	/** Liquid that was put away is back, and some of it may have been drying: Goes looks for that. */
	void Comes() { bLooks = true; }

private:
	/** The world laid out in cubes. */
	struct FCubes
	{
		void Begins(const FVector& Origin, double Across);
		/** Which one a place in the solver's space is in. */
		FIntVector At(const FVector3f& P) const;
		FIntVector First = FIntVector::ZeroValue;
		FVector3f From = FVector3f::ZeroVector;
		float Per = 1.f;
	};
	/** Which of a list of cubes is which, by a table of their numbers (as many places as a power of two, at least twice as many as there are cubes). */
	struct FTable
	{
		void Begins(int32 Expect);
		/** The number of a cube in the list; INDEX_NONE: it isn't in it. */
		int32 Find(const FIntVector& Cube) const;
		/** The same, and put at the end of the list if it isn't in it. */
		int32 FindOrAdd(const FIntVector& Cube);
		TArray<FIntVector> Cubes;
		TArray<int32> Places;
		uint32 Mask = 0;

	private:
		void Widens();
	};
	/** What is found of a cube as its particles are gone through. */
	struct FSum
	{
		FVector3f Low = FVector3f(1.e9f, 1.e9f, 1.e9f);
		FVector3f High = FVector3f(-1.e9f, -1.e9f, -1.e9f);
		FVector3f Middle = FVector3f::ZeroVector;
		int32 Num = 0;
		int32 Held = 0;
		int32 OnBodies = 0;
		int32 Stays = 0;
		int32 Drying = 0;
		float Youngest = 1.e9f;
		/** How many touch something, how long those have lain still in all, and how thick they lie. */
		int32 Touch = 0;
		float Still = 0.f;
		float Thick = 0.f;
		/** Which liquid is ahead, by how many. */
		int32 Liquid = 0;
		int32 Ahead = 0;
	};
	FCubes Cubes;
	FTable Table;
	TArray<FSum> Sums;
	/** What is picked to dry: which column of it it is in, two particles across; how high; and how bare it lies, the less the barer. */
	struct FPick
	{
		uint64 Column = 0;
		float High = 0.f;
		float Bare = 0.f;
		int32 Index = 0;
	};
	TArray<FPick> Picked;
	/** What goes at once, the first first: how soon, and which. */
	struct FGoer
	{
		float Turn = 0.f;
		int32 Index = 0;
	};
	TArray<FGoer> Goers;
	/** When it is this one's turn (AtOnce); not before all others: MAX_flt. */
	static float TurnOf(const FSomaFluidSolver& Sim, FSomaFluidHolds& Holds, const FSomaFluidSolids& Lay, int32 i, float LiesFor, bool bAny);
	/** Brings the first so many to the front of those. */
	void Firsts(int32 Many);
	int32 Num = 0;
	bool bLooks = false;
	/** Where the lots come from: the same ones each time the game is run. */
	uint32 Lot = 1;
	/** A number from 0 up to 1 (not 1 itself). */
	float Draws()
	{
		Lot = Lot * 1664525u + 1013904223u;
		return float(Lot >> 8) * (1.f / 16777216.f);
	}
	/** How much of its time a particle takes to dry up, by how many lie round it: 0.6 where it is on its own, nearly all of it in the midst of a film, and none quite as long as the next. */
	float TimeOf(const FSomaFluidSolver& Sim, int32 i) { return 0.6f + 0.4f * FMath::Clamp((float(Sim.Neighbours[i]) - 4.f * Draws()) * (1.f / 10.f), 0.f, 1.f); }
	/** Something has hold of it: it is still in the pipe it comes out of, part of an orb that flies, or held by a pull. */
	static bool IsHeld(const FSomaFluidSolver& Sim, FSomaFluidHolds& Holds, int32 i) { return Sim.InPipe(i) || Sim.Thrown[i] != 0 || Holds.By(i) != INDEX_NONE; }
	/** It lies on a body, or on liquid that does. */
	static bool IsOnBody(const FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, int32 i) { return Lay.IsCloud(Sim.Touches[i].Solid) || (Sim.Rides[i] > 0.05f && Lay.IsCloud(Sim.RideSolid[i])); }
};
