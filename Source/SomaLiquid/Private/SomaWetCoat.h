#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class USkinnedMeshComponent;
struct FSomaLiquidLook;

/**
 * The coat over a mesh that liquid has wetted and that is not a body's skin: a head that is a mesh of its own
 * (M_SomaLiquidFilmOver, or a game's own material). There is one coat for a mesh, whatever wets it: a pool it has
 * been under, loose liquid that has lain on it. Each of those says how wet places on the mesh are, and the coat is
 * shown wet where they are: by a block of numbers laid through the mesh as it stands at rest, which the material
 * reads at each point it draws ("WetIn", a volume texture; "WetFrom" and "WetSize", where the block lies in the
 * mesh's own space; "WetByPlace" at 1). A material that knows nothing of that is told how wet the mesh is as a
 * whole ("Wet"), as it was before there were places.
 */
namespace SomaWetCoat
{
	/** What one of those that wet a mesh has to say of it. */
	struct FTold
	{
		/** The material of the coat, if this is the first to wet the mesh. */
		UMaterialInterface* Material = nullptr;
		/** How wet the mesh is as a whole, 0 to 1: all a coat that knows no places is told. */
		float Whole = 0.f;
		/** Places on the mesh as it stands at rest, in its own space, and how wet each is (0 to 1). */
		TConstArrayView<FVector3f> At;
		TConstArrayView<float> Wet;
		/** Faces among the places, three to a face. None: each place speaks for Reach cm round it. */
		TConstArrayView<uint32> Triangles;
		float Reach = 2.f;
		/** For a coat in the plugin's own material: the look of the liquid, and whether it has changed since it was last told. */
		const FSomaLiquidLook* Look = nullptr;
		bool bLookLeft = false;
		bool bLookNew = false;
		/** Off: the places are not gone into, and the whole of the mesh is shown as wet as Whole. */
		bool bByPlace = true;
	};

	/** Says it: every tick, or whenever something has changed. Who is the one that says (a pointer that is its own). */
	SOMALIQUID_API void Tell(USkinnedMeshComponent* Mesh, const void* Who, const FTold& Told, double Now);

	/** Who has nothing on the mesh any more. The coat goes with the last that had. */
	SOMALIQUID_API void Forget(USkinnedMeshComponent* Mesh, const void* Who);

	/** Who has nothing on any mesh any more. */
	void ForgetAll(const void* Who);

	/**
	 * Places spread evenly over what a skinned mesh draws solid, about Apart cm from one to the next: where each is
	 * as the mesh stands at rest, and the bone of the mesh that has most of it. False if its vertices cannot be
	 * read here.
	 */
	SOMALIQUID_API bool Spread(const USkinnedMeshComponent& Mesh, float Apart, TArray<FVector3f>& OutAt, TArray<int32>& OutBone);
}
