#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class USkinnedMeshComponent;

/**
 * Which of a skinned mesh's materials draw something solid, that liquid lies on and wets. What is cut out of its faces by a mask is not (lashes, hair on cards), nor what is seen through (the film over
 * an eye). But the mask may be there for something else: Epic's mannequins have such a material all over, and no hole anywhere. So where next to nothing of a mesh is drawn in any other
 * way, what has a mask is solid too.
 */
struct FSomaDrawnSolid
{
	SOMALIQUID_API explicit FSomaDrawnSolid(const USkinnedMeshComponent& Mesh);
	/** Whether one of its materials does (none: the engine's own, which it is drawn with then, does). */
	SOMALIQUID_API bool Has(const UMaterialInterface* Drawn) const;

private:
	bool bMaskedToo = false;
};

/**
 * A skinned mesh that is not a body's own (a head that is a mesh of its own), read so that it can be posed here:
 * the vertices of the sections it draws solid, at the finest level of detail that has no more than some thousands of
 * them, as they are at rest, with the four bones that have most of each.
 */
struct FSomaOwnMesh
{
	int32 Lod = 0;
	TArray<FVector3f> RefAt;
	TArray<FVector3f> RefFaces;
	TArray<uint16> Bones;
	TArray<float> Weights;
	/** Which vertex of the mesh each is. */
	TArray<int32> VertexOf;
	TArray<uint32> Triangles;

	/** Reads it. False, and why, if it cannot be read. */
	SOMALIQUID_API bool Read(const USkinnedMeshComponent& Mesh, FString& OutWhy);
};
