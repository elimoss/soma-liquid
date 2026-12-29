#pragma once

#include "CoreMinimal.h"

class AActor;
class USceneComponent;
class USkeletalMeshComponent;
struct FKAggregateGeom;

/**
 * Who may go into a liquid, as whatever has to know that takes them: a number of rods with round ends. A character by the shapes that their mesh has in physics, each as thick as they are there with their flesh on;
 * a thing that physics moves by its own; or whatever was told of. For the splash in a pool (USomaSplashComponent) and for a pool that stands on its side (USomaUprightPoolComponent).
 */
struct FSomaLiquidGuest
{
	/** A rod with round ends: in the space of the bone that carries it, or of the thing, but (unless bTold) as large as in the world. */
	struct FShape
	{
		int32 Bone = INDEX_NONE;
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		double Radius = 0.0;
	};
	TWeakObjectPtr<USceneComponent> Is;
	/** Whose shapes these are, for a character: another physics asset or mesh in its place has others. */
	TWeakObjectPtr<const UObject> Of[2];
	TArray<FShape> Shapes;
	/** What it strikes out of a pool goes no higher than about this (cm; 0: as high as it goes; USomaSplashComponent::AddThing). */
	double Highest = 0.0;
	bool bTold = false;
	bool bStays = false;
	/** Never the same for two of them that the same one knows. */
	int32 Number = 0;
	/** When it was last at the liquid's surface (s, the world's time). */
	double SeenAt = 0.0;

	/** It is them from now on, with the shapes that they have in physics: a character, by their mesh, or a thing. */
	void Takes(USceneComponent& Whom);

	/** A character who isn't drawn isn't there, whether they are gone or have yet to come. (One that was told of is, drawn or not.) */
	bool IsThere() const;

	/** Where one of its shapes is carried: a bone's, where it is drawn, whether physics or an animation has put it there. False: it isn't there now. */
	bool Carried(const FShape& Shape, FTransform& Out) const;

	/** Where one of its shapes is in the world. False: it isn't there now. */
	bool Places(const FShape& Shape, FVector& OutA, FVector& OutB) const;

	/** How physics moves the two ends of a shape that is there (cm/s). False: it isn't physics that moves it. */
	bool Moves(const FShape& Shape, const FVector& A, const FVector& B, FVector& OutA, FVector& OutB) const;

	/** A ball round all of it. */
	FSphere Round() const;
};

namespace SomaLiquidGuests
{
	/** Nobody falls or runs faster than this (cm/s). Whoever is further than that comes to from where they were a frame ago was put there, unless physics moves them and says that they go so fast (FSomaLiquidGuest::Moves). */
	constexpr double Fastest = 2000.0;

	/** Whether somebody is drawn: neither their mesh nor all of them is hidden. */
	bool IsDrawn(const USkeletalMeshComponent& Mesh);

	/** Whether a mesh is somebody who can go into a liquid: it has a body in physics, follows no other mesh, and no liquid pours through it. */
	bool MayGoIn(const USkeletalMeshComponent* Mesh);

	/** Of several meshes on one of them (a head, hair, clothes) the one with the most shapes in physics speaks for all, and one that is drawn before one that isn't. More: rather this one. */
	int32 Speaks(const USkeletalMeshComponent& Mesh);

	/** The mesh that speaks for somebody. None: they have no body. */
	USkeletalMeshComponent* Of(const AActor& Who);

	/** The shapes of something in physics as rods. */
	void Rods(const FKAggregateGeom& Geom, const FVector& Scale, int32 Bone, TArray<FSomaLiquidGuest::FShape>& Into);

	/** A character's shapes, as thick as they are with their flesh on. Finding out takes some milliseconds, and is done once for each mesh with its physics, at each size. */
	TArray<FSomaLiquidGuest::FShape> ShapesOf(const USkeletalMeshComponent& Mesh);
}
