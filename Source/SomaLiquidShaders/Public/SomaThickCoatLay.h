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
	/**
	 * What is drawn, for each of the mesh's levels of detail: the vertices, as the vertex buffer has them, and the triangles between them. For the mesh's creases (FSomaThickCoatLay::Creases). None: they are left as they are.
	 */
	struct FDrawn
	{
		/** Where each vertex is in the reference pose, and which way it faces. */
		TArray<FVector3f> At;
		TArray<FVector3f> Faces;
		/** Three vertices to a triangle. */
		TArray<uint32> Triangles;
		/** What moves each vertex. Empty on a mesh that doesn't go with its bones, as a cloth: there it is found by each vertex's own axes how its place has turned, and that takes the next two. */
		TArray<FMoves> Moves;
		/** The vertices' tangents in the reference pose, with the sign of their third axis (W), and where they are in the texture space. */
		TArray<FVector4f> Tangents;
		TArray<FVector2f> UV;
	};
	TArray<FDrawn> Drawn;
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
	/**
	 * The mesh's creases: the places where vertices face different ways, as at a hard edge, and on a cloth also those where one faces into a triangle beside it. The coat would part there if each vertex went its own way, or sink into the mesh, so all of a place go the way that they have in common. A
	 * table in which the vertex shader finds a vertex by its place in the reference pose (SomaLiquidThick.ush, SomaThickCreased), two entries to a slot: the place (XYZ; W 0: nothing is in this slot), and the way, as long as the coat stands out there for each cm that it does elsewhere.
	 * On a mesh that goes with its bones the way is in the reference pose. Its W says which two bones turn it, by their numbers in Bones (the first, and 4096 times the second), and the place's W is 1 more than the first one's share.
	 * On another mesh each vertex of a place has a slot of its own, with the way along the vertex's three axes (tangent, third axis, normal), and both W say which of them it is for: the way that it faces (1 and more) and where it is in the texture space (-1 and less; CreaseTold).
	 * Empty: the mesh has none.
	 */
	TArray<FVector4f> Creases;
	/** How many entries are in it, and how many slots it has (a power of two). A texture of it has CreaseRow slots to a row. */
	int32 NumCreases = 0;
	int32 CreaseSlots() const { return Creases.Num() / 2; }
	static constexpr int32 CreaseRow = 512;
	/**
	 * In which slot a vertex is looked for first, and in how many after that at the most. In: the second of its two W (CreaseTold), or 0 where the place alone counts, as in a table whose ways bones turn. By the place alone all vertices of a place would begin at one slot,
	 * and each search would go through a long row of slots that are taken.
	 */
	static uint32 CreaseSlot(const FVector3f& Rest, float In);
	static constexpr int32 CreaseTries = 32;
	/** The two W by which one vertex of a place is told from the others there: which way it faces in the reference pose, and where it is in the texture space. */
	static FVector2f CreaseTold(const FVector3f& Faces, const FVector2f& UV);
	/** Whether bones turn the ways in it. */
	bool bCreasesByBones = false;
	/**
	 * Which way the coat stands out at a vertex, as the vertex shader has it, with how far for each cm that it does elsewhere (W): in the mesh component's space, or with less than 0 for that along the vertex's own three axes; 0: the way that the vertex faces. Turns: for each of Bones, how it has moved
	 * since the reference pose. For tests.
	 */
	FVector4f Creased(const FVector3f& Rest, const FVector3f& Faces, const FVector2f& UV, TConstArrayView<FMatrix44f> Turns) const;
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
