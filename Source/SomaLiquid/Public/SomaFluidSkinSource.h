#pragma once

#include "CoreMinimal.h"

class FSomaWetMap;
class UActorComponent;
class USkinnedMeshComponent;

/**
 * Where the places of a mesh are at a moment, as somebody else has worked them out (ISomaFluidSkinSource). It only looks into what they
 * have, and Keeps holds on to that.
 */
struct SOMALIQUID_API FSomaFluidSkinFrame
{
	/** As the engine packs a direction: 32767 is 1. */
	struct FPacked
	{
		int16 X, Y, Z, W;
	};
	TSharedPtr<const void, ESPMode::ThreadSafe> Keeps;
	/** Each corner of the mesh, in its component's space. */
	TConstArrayView<FVector3f> Positions;
	/** Two for each corner: along the surface, and out of it. */
	TConstArrayView<FPacked> Tangents;
	/** The mesh has been put somewhere else since the frame before: how far it is from there says nothing about how fast it went. */
	bool bResetHistory = false;

	bool IsValid() const { return Keeps.IsValid(); }
	void Reset() { *this = FSomaFluidSkinFrame(); }
};

/** How the same mesh is made: where its corners rest, and which movers carry each of them by how much. Empty: not known, and each place is asked for by itself. */
struct SOMALIQUID_API FSomaFluidSkinRest
{
	/** Each corner at rest. */
	TConstArrayView<FVector3f> At;
	/** So many movers for each corner, one corner after the other, and how much of it goes with each. */
	int32 NumInfluences = 0;
	TConstArrayView<uint16> Movers;
	TConstArrayView<float> Weights;
	/** Holds on to all of this, so that it may be read while the game's thread goes on (soma.FluidFilmBeside). Empty: nobody says how long it is there. */
	TSharedPtr<const void, ESPMode::ThreadSafe> Keeps;
};

/**
 * Somebody who works out where the places of a mesh are, because its bones alone don't say it: a body whose flesh gives way, clothes that are
 * simulated. The liquid then lies on that, and not on what it would pose by itself.
 *
 * All of it may be asked on another thread than the game's, and by several liquids at once: they look round side by side. The game's thread does nothing else until they are done,
 * so where bones and components are may be read as on that one. But nothing of the engine's may be made or changed in here, and what is kept from one asking to the next
 * (a frame that is worked out once, for whoever asks first) needs a lock.
 */
class SOMALIQUID_API ISomaFluidSkinSource
{
public:
	virtual ~ISomaFluidSkinSource() = default;
	/** The mesh is going to be asked for in this frame (Build): it may be begun aside. */
	virtual void Begins(const USkinnedMeshComponent& Mesh) {}
	/** Where it is now. False: it isn't known, and the mesh is left out of this frame. */
	virtual bool Build(const USkinnedMeshComponent& Mesh, FSomaFluidSkinFrame& Out) = 0;
	/** Where it was in the frame before this one, if that is known still. */
	virtual bool GetBefore(FSomaFluidSkinFrame& Out) const { return false; }
	/**
	 * Where it was in the last frame that was asked for before this one, however long ago that is, and what its movers did to it then, as GetMoves had it. By
	 * that the liquid needn't wait for this frame's (USomaFluidComponent::bWaitsForSkin): it takes that along to where the movers have it now. False: there is
	 * none, or this frame does not follow on from it, or nobody says so here. Build is asked then, and waited for.
	 */
	virtual bool GetLastMoved(FSomaFluidSkinFrame& Out, TArray<FMatrix44f>& OutMoves) const { return false; }
	/** How it is made. False: not known. */
	virtual bool GetRest(FSomaFluidSkinRest& Out) const { return false; }
	/** What each of the movers of GetRest does to a corner at rest, now. False: not known. */
	virtual bool GetMoves(const USkinnedMeshComponent& Mesh, TArray<FMatrix44f>& Out) { return false; }
};

/**
 * What is known of a mesh that liquid lies on, beyond the mesh itself, by whoever has brought it (USomaFluidComponent::FindSkins, in a class
 * made on top of that one). None: the liquid has found the mesh itself, and goes by its bones.
 */
class SOMALIQUID_API FSomaFluidSkinOwner
{
public:
	virtual ~FSomaFluidSkinOwner() = default;
	/** The mesh still is what it was brought as (a garment that has been taken off isn't). */
	virtual bool IsThere(const USkinnedMeshComponent& Mesh) const { return true; }
	/** Who works its places out, if not the liquid by its bones. The same one for as long as it works on the same. (This and LeadOf are asked as that is: on any thread, by several liquids at once.) */
	virtual TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Source() const { return nullptr; }
	/** The mesh whose bones it goes by. */
	virtual const USkinnedMeshComponent* LeadOf(const USkinnedMeshComponent& Mesh) const;
	/** Its film as a picture (FSomaWetMap), if it takes another way there than by its corners as they are read. */
	virtual TSharedPtr<FSomaWetMap> LayMap(USkinnedMeshComponent& Mesh, int32 NumPlaces) const { return nullptr; }
	/** It is somebody's own skin, by which goes how wet they are: not something worn, and not a mesh besides. */
	virtual bool IsSkin() const { return false; }
	/** It is something worn. */
	virtual bool IsWorn() const { return false; }
	/** Nothing of the liquid shows on it any more: what has been made for that here (USomaFluidComponent::ShowsWetOn) goes. */
	virtual void Unwets(int32 Liquid = INDEX_NONE) {}
};
