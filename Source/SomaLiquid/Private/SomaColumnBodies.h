#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "SomaLiquidGuests.h"

class AActor;
class UActorComponent;
struct FSomaColumnTouch;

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

		/** It is of this actor: Who, or the one that has the mesh, which may hang on Who. */
		bool IsOf(const AActor* Whom) const { return Whom && (Who.Get() == Whom || (Is.Is.IsValid() && Is.Is->GetOwner() == Whom)); }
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
