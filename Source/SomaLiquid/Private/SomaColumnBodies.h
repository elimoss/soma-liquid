#pragma once

#include "Components/SceneComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "CoreMinimal.h"
#include "SomaLiquidGuests.h"
#include "SomaLiquidWash.h"

class AActor;
class UActorComponent;
struct FSomaColumnTouch;
struct FSomaLiquid;

/**
 * The bodies near a column of liquid (USomaLiquidColumnComponent, USomaLiquidPillarComponent): characters, by the shapes that their mesh has in physics, and things that physics moves. Gives them as rods with round ends in the column's own space, with the velocity of
 * each end by where it was a frame before.
 */
struct FSomaColumnBodies
{
	struct FWho
	{
		FSomaLiquidGuest Is;
		TWeakObjectPtr<AActor> Who;
		/** The ends of its shapes in the frame before (the world). */
		TArray<FVector> WasA;
		TArray<FVector> WasB;
		/** When it was last near, and last in the liquid (s, the column's clock). */
		double Seen = 0.0;
		double Touched = -1000.0;
		/** Since when it is in the liquid this time. */
		double Since = -1000.0;
		/** Where the liquid has run round it since then: a box about the middle of its bounds, along the world's axes (cm). */
		FBox Ran = FBox(ForceInit);

		/** It is of this actor: Who, or the one that has the mesh, which may hang on Who. */
		bool IsOf(const AActor* Whom) const { return Whom && (Who.Get() == Whom || (Is.Is.IsValid() && Is.Is->GetOwner() == Whom)); }

		/** The liquid runs round it there (Round: the world, cm). */
		void RunsRound(const FBox& Round) { Ran += Round.ShiftBy(-Is.Round().Center); }
		/** It has left the liquid, less than so long ago (For, s): what came round it in there still runs down it, and RanRound says where that is now. */
		bool HasRunning(double Clock, double For) const { return Touched < Clock && Clock - Touched < For && Ran.IsValid && Is.IsThere(); }
		FBox RanRound() const { return Ran.ShiftBy(Is.Round().Center); }

		/** The actor with the skin that a liquid can lie on. None for a thing without a skeleton. */
		AActor* HasSkin() const { return Cast<USkinnedMeshComponent>(Is.Is.Get()) ? Is.Is->GetOwner() : nullptr; }
	};
	TArray<FWho> Who;

	/** A box to look in (the column's space). */
	struct FBoxed
	{
		FTransform In;
		FVector Half = FVector::ZeroVector;
	};

	/** One shape of somebody: its ends and their velocities (the world's, along the column's axes), and whose it is: which of Who, and which of their shapes. */
	struct FRod
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		FVector GoesA = FVector::ZeroVector;
		FVector GoesB = FVector::ZeroVector;
		double Radius = 0.0;
		int32 Whose = INDEX_NONE;
		int32 Shape = INDEX_NONE;
	};

	/** Looks for bodies in the boxes, each made larger by Far (cm) on all sides. Whoever is found is moved before For ticks. */
	void Looks(UActorComponent& For, const FTransform& In, TConstArrayView<FBoxed> Boxes, double Far, double Clock);

	/** Somebody whom it knows of already, or knows of from now on. */
	FWho& Knows(UActorComponent& For, USceneComponent& Is, AActor* Of, double Clock);

	/** The rods of all that are within Far of the column, by Off, which says how far a place is from it (cm; less than 0: in it). Only those that come within Close of it in this frame. True: somebody is near. */
	bool Gathers(const FTransform& In, double Dt, double Clock, double Far, double Close, TFunctionRef<double(const FVector&)> Off, TArray<FRod>& Rods);

	/** Whose rod it is, and on which bone it is. */
	void Names(const FRod& Rod, FSomaColumnTouch& Out) const;
};

/** The washes that a column of water gives to the bodies in it. They are worked out while the column looks at its bodies, and given at the end of its tick, for whoever hears of a wash may take the column away. */
struct FSomaColumnWashes
{
	/** Whether the next round of washes is due by the column's clock, and how much of what is on a skin it takes off, for a rate in 1/s (FSomaLiquidWash::Takes). */
	bool IsDue(double Clock) const { return Clock - Last >= Every; }
	float Takes(double Clock, float Rate) const { return FSomaLiquidWash::OfRate(Rate, float(FMath::Min(Clock - Last, 2.0 * Every))); }

	/** The wash of what runs down a body from where the column came round it (Round: the world, cm), for so long by now (For, s). Over: how far above and below Round it lies on the skin (cm). */
	static FSomaLiquidWash RunsDown(const FBox& Round, double For, double Over);

	/** One body's wash of this round. */
	void Add(AActor* Whose, const FSomaLiquidWash& By, double Clock)
	{
		Last = Clock;
		Round.Emplace(Whose, By);
	}

	/** Gives them. False: the column is gone (bLasts says no). */
	bool Gives(const FSomaLiquid& Liquid, TFunctionRef<bool()> bLasts);

private:
	/** 20 rounds a second (s). */
	static constexpr double Every = 0.05;
	double Last = -1000.0;
	TArray<TPair<TWeakObjectPtr<AActor>, FSomaLiquidWash>, TInlineAllocator<2>> Round;
};
