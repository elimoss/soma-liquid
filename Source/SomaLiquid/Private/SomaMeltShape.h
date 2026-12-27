#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"

class UBodySetup;
class UStaticMesh;

/**
 * The triangles that a mesh is solid with as it is drawn (its complex collision), as the game has them in any build, whether the mesh keeps its own for the processor or not. They are added to what is there: their corners,
 * as Where puts them, less Origin; and three numbers for each. How many triangles there were.
 */
int32 SomaReadsTriangles(const UBodySetup& Of, const FTransform& Where, const FVector& Origin, TArray<FVector3f>& OutCorners, TArray<uint32>& OutTriangles);

/** The same from what is drawn of a mesh. In the editor that is there of every mesh; in a packaged game only of one that is told to keep it for the processor (Allow CPU Access), and of the others there is none. */
int32 SomaReadsTriangles(const UStaticMesh& Of, const FTransform& Where, const FVector& Origin, TArray<FVector3f>& OutCorners, TArray<uint32>& OutTriangles);

/**
 * What something solid is made of once it melts (USomaMeltComponent): where in it its particles are. Each stands for as much of it as a cube is that is as wide as they lie apart, and all of them together for
 * all of it.
 */
struct FSomaMeltShape
{
	/** How far apart they lie (cm); and where they are, from the middle of the thing's box, along its own axes (cm). */
	float Spacing = 0.f;
	TArray<FVector3f> At;
	/** How much of the thing they are (1: all of it). Less of what is so large that it would take more than Most of the largest that a liquid may have: then they lie further apart than Spacing. */
	float Share = 1.f;

	/** A room full of them, in layers that go into it a whole number of times, about so far apart; and further where it would take more than Most of them. */
	SOMALIQUID_API void FillsBox(const FBox3f& Room, float Grain, int32 Most);

	/**
	 * What triangles enclose, full of them, about so far apart, and further where it would take more than Most of them. The parts that a thing is put together of may stand in one another, and a face that nobody sees may
	 * be missing: a place is in it where most of three lines through it, one along each axis, say so. None, if nothing is enclosed: a sheet.
	 */
	SOMALIQUID_API void FillsMesh(const TArray<FVector3f>& Corners, const TArray<uint32>& Triangles, float Grain, int32 Most);

	/** Waits until they are there, if they are being worked out beside the game. */
	void Waits() const { Found.Wait(); }
	UE::Tasks::FTask Found;
};
