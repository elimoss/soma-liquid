#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"

class USkinnedMeshComponent;

/**
 * Experimental. Where on a mesh the thick coat of a viscous liquid may be (FSomaLiquidLook::CoatThick), for a game that wants parts of a character to have the liquid's film only, a face for example.
 *
 *     FSomaThickCoats::OnLays().AddLambda([](const USkinnedMeshComponent& Mesh, TConstArrayView<FVector3f> Rest, TConstArrayView<FVector3f> Faces, TArrayView<float> May)
 *     {
 *         for (int32 v = 0; v < Rest.Num(); ++v)
 *         {
 *             May[v] *= FMath::SmoothStep(150.f, 140.f, Rest[v].Z);   // no coat above 150 cm
 *         }
 *     });
 *
 * The listeners are asked on the game thread as a coat is laid out for a mesh: ahead of time, once such a liquid is in the level and the mesh is known to it (console variable soma.ThickCoatAhead), and at the latest when the first of the liquid lies on the mesh.
 * They are asked again about a few hundred of the vertices every now and then and before the coat shows for the first time. If the answer has changed by then, the coat is laid out anew: it takes a listener a moment to know a character that has only just been put together.
 * The same mesh and the same vertices have to get the same answer, therefore. Without a listener the coat may be everywhere.
 */
struct SOMALIQUID_API FSomaThickCoats
{
	/**
	 * Mesh: the mesh the coat is laid out for (a body, or something that is worn). Rest: each of its vertices in the mesh's reference pose; Faces: which way the surface faces there. May: for each vertex, how much of its thickness the coat may have
	 * there: 1 as it comes, 0 for the film only. A listener lowers these numbers, best over a few cm: the coat then thins out to the film without an edge.
	 */
	DECLARE_MULTICAST_DELEGATE_FourParams(FLays, const USkinnedMeshComponent& /*Mesh*/, TConstArrayView<FVector3f> /*Rest*/, TConstArrayView<FVector3f> /*Faces*/, TArrayView<float> /*May*/);
	static FLays& OnLays();
};
