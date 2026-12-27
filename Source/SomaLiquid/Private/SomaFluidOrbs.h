#pragma once

#include "CoreMinimal.h"
#include "SomaFluidSolver.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UPrimitiveComponent;
struct FSomaOrbStruck;

/**
 * The orbs of liquid that a game has thrown (USomaFluidComponent::Throw), each from when it is thrown until a moment after
 * it has burst.
 *
 * An orb is liquid like any other: it flies, strikes, bursts, sticks and runs off by what its particles do, and nothing in here
 * moves any of them. It is only watched. Its particles carry its mark (FSomaFluidSolver::Thrown), and by what has become of them
 * after each frame's steps the game is told what it has struck, on which part, and how much of it stayed behind there.
 */
class FSomaFluidOrbs
{
public:
	/** An orb is about to be thrown: from where to where its middle is in the world, how it goes (cm/s), how large it is (cm from its middle). Gives the mark that its particles are to carry. 0: there are as many about as can be told apart. */
	uint8 Begins(int32 Liquid, FName Kind, AActor* By, const FVector& Middle, const FVector& Goes, double Radius, double Clock);
	/** So many particles of it there was room for. Gives the number the game knows it by. 0: there were none, and it is forgotten. */
	int32 Ends(uint8 Mark, int32 Particles);
	/** All of the liquid has been taken away. */
	void Empty() { Orbs.Reset(); Largest = 0; }
	bool IsAny() const { return Orbs.Num() > 0; }
	/** The most particles any orb has had: so much room is kept for the next (USomaFluidComponent::MakeRoom). */
	int32 GetLargest() const { return Largest; }

	/** What a particle that touches something touches: whose body (none: the level, or a thing), and, where that was asked for, by which mesh and which bone. */
	struct FWhere
	{
		AActor* Body = nullptr;
		UPrimitiveComponent* Mesh = nullptr;
		FName Bone;
	};
	/**
	 * What the last steps made of them. Sim: the liquid as those steps left it, before any is added or taken away, and Lay what
	 * was solid to them. Origin: where the solver's space is in the world. Clock: how long the liquid has been stepped through by
	 * their end (s). WhereIs: what a touch is on, and by which mesh and bone if that is asked for (bClosely). What the game is to be told is added to the two
	 * lists: what each has struck just now, and what became of it a moment later.
	 */
	void Looks(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, const FVector& Origin, double Clock,
		TFunctionRef<FWhere(const FSomaFluidTouch& Touch, const FVector3f& Place, bool bClosely)> WhereIs, TArray<FSomaOrbStruck>& OutStrikes, TArray<FSomaOrbStruck>& OutBursts);
	/**
	 * Whether any of them strikes something in the coming steps, or did a moment ago. Seconds: how long those steps are. IsInWay: whether
	 * there is anything solid to the liquid between two places in the world, for something so far across from its middle.
	 */
	bool IsStriking(const FSomaFluidSolver& Sim, double Clock, float Seconds, TFunctionRef<bool(const FVector& From, const FVector& To, double Radius)> IsInWay) const;

private:
	/** Something an orb has struck: a body; or (none) the level, or whatever else is solid. */
	struct FStruck
	{
		TWeakObjectPtr<AActor> Body;
		bool bBody = false;
		/** When so much of it touched as counts (by the liquid's clock; under 0: not yet), and how the orb came then (cm/s). */
		double Since = -1.0;
		FVector Came = FVector::ZeroVector;
		/** How many of its particles touched it before they touched anything else, the places in the world where they did, and the ways it faces there, all summed. */
		int32 Touched = 0;
		FVector Places = FVector::ZeroVector;
		FVector Faces = FVector::ZeroVector;
		/** How many it stopped: those, and what came to a stop behind them (IsStopped). */
		double Stopped = 0.0;
		/** The meshes and the bones it struck, by how many of its particles (one in eight is asked). */
		TArray<TPair<TWeakObjectPtr<UPrimitiveComponent>, int32>> Meshes;
		TArray<TPair<FName, int32>> Bones;
		bool bToldBurst = false;
		/** In this look: how many touched it. */
		int32 Now = 0;
	};
	struct FOrb
	{
		uint8 Mark = 0;
		int32 Number = 0;
		int32 Liquid = 0;
		FName Kind;
		TWeakObjectPtr<AActor> By;
		double Radius = 0.0;
		int32 Particles = 0;
		/** How many of those still fly as it was thrown. */
		int32 Flying = 0;
		double ThrownAt = 0.0;
		/** Whether its particles have been seen in the liquid yet (they are put in when the steps on the chip are taken up). */
		bool bSeen = false;
		/** Where its middle was in the world and how it went, while it last flew as it was thrown, and when that was. */
		FVector Middle = FVector::ZeroVector;
		FVector Goes = FVector::ZeroVector;
		double FlewAt = 0.0;
		/** When it first struck something (under 0: it has not), and when it last did. */
		double FirstAt = -1.0;
		double LastAt = -1.0;
		TArray<FStruck> Struck;
	};
	TArray<FOrb> Orbs;
	/** How many there have been: each one's number, and where the next one's mark is looked for (none comes round again soon). */
	int32 Made = 0;
	int32 Largest = 0;

	/** How long after an orb has struck something it is told what became of it (s): it has burst by then, and what of it was to fly past has flown past. */
	static double Bursts(const FOrb& Orb) { return FMath::Max(0.1, 3.0 * Orb.Radius / FMath::Max(Orb.Goes.Size(), 1.0)); }
	/** How an orb that nothing has stopped goes at a time. */
	static FVector FliesAt(const FSomaFluidSolver& Sim, const FOrb& Orb, double Clock) { return Orb.Goes + FVector(Sim.Gravity) * (Clock - Orb.FlewAt); }
	/** Whether a particle that goes so has been stopped, if the orb flew so: more than half its speed along the orb's way is gone. (Liquid in the air stirs by a few cm/s, which an orb at the top of its flight may be as slow as.) */
	static bool IsStopped(const FVector3f& Goes, const FVector3f& Flies) { return (Goes | Flies) < 0.5f * Flies.SizeSquared() && (Goes - Flies).SizeSquared() > FMath::Square(30.f); }
	/** So few of it make no strike, and are not waited for: a drop or two that came loose. */
	static int32 Least(const FOrb& Orb) { return FMath::Max(Orb.Particles / 50, 3); }
	static void Tells(const FSomaFluidSolver& Sim, const FOrb& Orb, const FStruck& Struck, double Clock, TArray<FSomaOrbStruck>& Out);
};
