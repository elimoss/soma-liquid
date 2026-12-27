#pragma once

#include "CoreMinimal.h"

struct FSomaFluidSkinRest;

/**
 * About where each part of a skinned mesh is, told by its bones alone: for whoever wants to know what of it is near something without
 * having it worked out (which takes milliseconds where much is worn over a body), and then to look at no more of it than may be.
 *
 * Its places (its vertices, and others that lie between those) are put in runs of at most Long that lie close together, whatever
 * order the mesh has them in. Where a run is, is told as a box: what goes with each of its movers has a box as the mesh is made, each of
 * those is taken to where its mover is now, and the run is somewhere in all of them together. (A vertex that several movers
 * have a share in is between the places that each alone would take it to.) What else is done to a skin, flesh that swings, something
 * that presses on it, the room of what is worn under it, may take it out of there: how far is for the caller to find out.
 */
class FSomaSkinRuns
{
public:
	static constexpr int32 Long = 128;
	/** A run ends sooner where it would become wider than this as the mesh is made (cm). */
	static constexpr float Widest = 10.f;

	/**
	 * Puts the places of a mesh in runs: its vertices, and after them those of Between, each of which lies between the three vertices
	 * given. Without movers (Rest.NumInfluences is nothing) there are runs, but nothing tells where they are.
	 */
	void Make(const FSomaFluidSkinRest& Rest, TConstArrayView<FIntVector> Between);

	int32 Num() const { return FMath::Max(Starts.Num() - 1, 0); }
	/** The places in one of them: the number of a vertex, or how many vertices there are and which of Between. */
	TConstArrayView<int32> Of(int32 Run) const { return MakeArrayView(Places.GetData() + Starts[Run], Starts[Run + 1] - Starts[Run]); }

	/**
	 * A box round each run, with each mover where Moves has it (what takes a vertex as made to where that mover has it now) and all of
	 * that taken on by To. Nothing, if it cannot be told; and a box that is not valid for a run whose vertices go with nothing.
	 */
	void Where(TConstArrayView<FMatrix44f> Moves, const FMatrix44f& To, TArray<FBox3f>& Out) const;

private:
	/** What of a run goes with one mover: the box round it as the mesh is made. */
	struct FPart
	{
		FVector3f Middle;
		int32 Mover;
		FVector3f Half;
		float Unused;
	};
	TArray<int32> Places;
	/** Where each run begins among the places, and among the parts, and where the last ends. */
	TArray<int32> Starts;
	TArray<int32> PartStarts;
	TArray<FPart> Parts;
	/** The movers that any of it goes with. */
	TArray<int32> Movers;
	int32 MostMover = INDEX_NONE;
};
