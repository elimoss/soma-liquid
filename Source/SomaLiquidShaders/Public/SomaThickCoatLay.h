#pragma once

#include "CoreMinimal.h"

class FSomaWetMapGpu;
struct FSomaWetMapMesh;

/** A mesh, for a thick coat on it to be laid out from. */
struct SOMALIQUIDSHADERS_API FSomaThickCoatMesh
{
	/** The mesh as its film's map has been laid out from it. */
	TSharedPtr<const FSomaWetMapMesh, ESPMode::ThreadSafe> Is;
	/** For each vertex: the two bones that move it most (as the mesh numbers them), and which part of what those two do is the first one's (0 to 1). */
	struct FMoves
	{
		uint16 First = 0;
		uint16 Second = 0;
		float Share = 1.f;
	};
	TArray<FMoves> Moves;
	/** For each bone: which way is down along it while the mesh stands in its reference pose (an arm that is held out level: toward the hand). The coat is streaky along that, and its runs go that way. */
	TArray<FVector3f> Along;
	/** For each vertex: how much of its thickness a coat may have there (0: none, only the film; 1). Empty: all of it everywhere. */
	TArray<float> May;
};

/**
 * A thick coat as it is laid out on a mesh: cells some 8 mm wide over its surface, up to 254 ways down the surface for runs, and the voxels near the surface in a volume over its reference pose. It goes by the mesh alone, not by what lies on it, so all
 * that draw the same mesh can have one between them. Nothing changes it once it is made.
 */
struct SOMALIQUIDSHADERS_API FSomaThickCoatLay
{
	/**
	 * Lays one out. On any thread, with the help of background threads: a second or so for a body. Film: the mesh's map, laid out. ApartCm: the least distance between two cells; VoxelCm: how wide a voxel is (both more on a mesh that is too large for that).
	 * Null if there is nothing to lay it on.
	 */
	static TSharedPtr<const FSomaThickCoatLay, ESPMode::ThreadSafe> Make(const FSomaThickCoatMesh& Mesh, const FSomaWetMapGpu& Film, float ApartCm, float VoxelCm);
	/** A number for all that Make goes by: with the same one the lay is the same. */
	static uint64 KeyOf(const FSomaThickCoatMesh& Mesh, const FSomaWetMapGpu& Film, float ApartCm, float VoxelCm);

	/** The cells (SomaThickCoat.usf, CellAt, CellOf, CellNext, CellTexels): where each is in the reference pose (cm) and how much of its thickness the coat may have there (W); which way it faces, what moves it, and its random numbers; its neighbours; and the texels of the film that lie in it. */
	TArray<FVector4f> At;
	TArray<FUintVector4> Of;
	TArray<uint32> Next;
	TArray<uint32> TexelsIn;
	/** Which triangle of the film's mesh the middle of each cell lies on, and where on it: three numbers each, as a texel of the film has them (SomaWetMap.usf). */
	TArray<uint32> On;
	/** The runs (RunIs, RunCells): how long and how wide each is and two random numbers, and the cells that its way goes over. */
	TArray<FVector4f> Runs;
	TArray<uint32> RunCells;
	/** The voxels that are written (VoxelOf, RunAt): each with the cells and with the runs that it goes by. */
	TArray<FUintVector4> Voxels;
	TArray<FUintVector2> RunsAt;
	/** The bones that move any of its cells, as the mesh numbers them. */
	TArray<int32> Bones;
	/** The mean distance between two cells (cm). */
	float Apart = 1.f;
	/** The volume: how many voxels it has, where in the reference pose its first corner is, and how wide a voxel is (cm). */
	FIntVector Across = FIntVector::ZeroValue;
	FVector3f Corner = FVector3f::ZeroVector;
	float Wide = 1.f;
	/** How long it took to lay it out (s). */
	double Took = 0.0;

	/** How much of the graphics chip's memory a coat with it takes, the volume included (bytes). */
	uint64 Takes() const;
};
