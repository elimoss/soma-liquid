#pragma once

#include "CoreMinimal.h"
#include "SomaFluidPull.h"
#include "Tasks/Task.h"

struct FSomaFluidSurfaceMesh;

/**
 * A blob (USomaBlobComponent) as it lies by itself on a level floor once it has come to rest. It is worked out by the steps that the liquid itself takes (FSomaFluidSolver), once for all blobs of its size, beside the game.
 * So what is drawn of one that nobody is near is the very skin that its liquid would have there; and when it begins to be liquid, it has that shape already, and neither stirs nor looks any other than before.
 */
struct FSomaBlobShape
{
	struct FLies
	{
		/** Where each of its particles is, from the place on the floor that its middle is over (cm). And how high its middle is, how far it reaches to the side, and up. */
		TArray<FVector3f> At;
		float Middle = 0.f;
		float Wide = 0.f;
		float Top = 0.f;
		/** What is drawn of it, and a box round that. */
		TSharedPtr<const FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> Skin;
		FBox Box = FBox(ForceInit);
	};

	/** The shape of a blob of so much liquid (cm3), as tight as so (USomaBlobComponent::Tight), of particles so far apart (cm), with its skin worked out in cells of so many cm. The same one for the same numbers. */
	static TSharedRef<FSomaBlobShape, ESPMode::ThreadSafe> Of(float Volume, float Tight, float Spacing, float Cell);
	/** Whether the liquid's steps have brought it to rest by now, some tenths of a second after it was first asked for. bWait: it is waited for. */
	bool IsAtRest(bool bWait = false) const;
	/** How it lies: as those steps have it, or until they do as it can be reckoned (a few millimetres higher, and without a skin). */
	const FLies& Lies() const { return IsAtRest() ? Settled : Reckoned; }

	/** How many particles there are in so much liquid; how far across from its middle a ball of so many is (cm); and where they lie in it, from its middle. */
	static int32 DropsIn(float Volume, float Spacing);
	static float RadiusOf(int32 Drops, float Spacing);
	static void Ball(int32 Drops, float Spacing, TArray<FVector3f>& Out);
	/** The pull of its skin, where so many cm/s2 draw it down: as hard as makes its slowest wobble that of a ball in a skin of that tension. */
	static FSomaFluidPull PullOf(float Radius, float Tight, float Weighs, int32 Kind);

private:
	FLies Reckoned;
	FLies Settled;
	mutable UE::Tasks::TTask<void> Found;
	void Reckons(int32 Drops, float Tight, float Spacing);
	void Settles(float Tight, float Spacing, float Cell);
};
