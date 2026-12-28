#pragma once

#include "Commandlets/Commandlet.h"
#include "SomaFluidTextbookCommandlet.generated.h"

/**
 * The loose liquid's solver by itself, against what is known of liquids. What there is a formula for is held against that; what lies in a box has to lie still.
 *
 * - Honey and water in a box come to rest, and stand as deep as there is of them.
 * - Water 18 cm deep that a stream has stirred is calm again some seconds later, with steps as long as a frame. In a shaft two particles wide, where the walls hide most of the surface, water trembles only a little.
 * - A few quick particles among many slow ones don't ask for more steps, unless one could pass through something thin in such a step.
 * - A coat of honey runs down an upright wall as fast as its weight and its thickness make it: on the whole g h2 / (3 viscosity).
 * - A drop that was drawn out, without weight, goes round again as fast as its surface pulls: its length by e in 0.95 viscosity radius / tension.
 * - A ball that is shot at a wall spreads as wide as real ones do (Roisman 2009, https://doi.org/10.1063/1.3129283).
 * - A thin stream of honey out of a spout is as thin further down as it has to be for how fast it goes there, and whole for some way.
 *
 *   -run=SomaFluidTextbook [-Set=name=value,name=value] (console variables)
 *
 * It takes some seconds. Each finding is a line in the log (LogSomaLiquidTest), the last line says how many were right, and it ends with 0 if all were. Tools/try.py runs it.
 */
UCLASS()
class USomaFluidTextbookCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
