#pragma once

#include "CoreMinimal.h"

class USkinnedMeshComponent;
struct FSomaWetMapMesh;

/**
 * A check, for tests alone (soma.FluidFilmSeams 1): where two meshes of somebody's skin meet, as a head does the neck that it sits on, the films that are drawn on the two have to be one.
 * Once a second what is on their maps is read back and held against each other all along that line, and the log says how far apart they are.
 */
namespace SomaWetSeams
{
	/** Takes down what the map of a mesh is laid out from, if the check is on by then. */
	void Notes(USkinnedMeshComponent& Mesh, const FSomaWetMapMesh& Read);
}
