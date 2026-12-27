#pragma once

#include "CoreMinimal.h"
#include "SomaFluidSolver.h"

class UPrimitiveComponent;

/**
 * Ground that is a field of heights: a landscape. Physics has it as that and in no other way, so there is no body setup with shapes or triangles in it to read; and it may go on for kilometres.
 * Only what lies round the liquid is read of it, as the triangles that physics itself goes by, and read again once there is liquid anywhere else.
 */
struct FSomaFluidGround
{
	/** Round which places it has been read (the world; how high they are is all the same). */
	TArray<FBox> Read;

	/** Whether all of it that lies under or over some boxes is read already. */
	bool Has(TConstArrayView<FBox> Boxes) const;
	/** Reads what lies under or over some boxes, and for some metres round each. Origin: where the liquid's own space is in the world. False: the thing is no such ground. */
	bool Reads(const UPrimitiveComponent& Thing, TConstArrayView<FBox> Boxes, const FVector& Origin, FSomaFluidSolids::FSurface& Into);
};
