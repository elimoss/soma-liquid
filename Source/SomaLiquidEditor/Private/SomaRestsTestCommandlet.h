#pragma once

#include "Commandlets/Commandlet.h"
#include "SomaRestsTestCommandlet.generated.h"

/**
 * Loose liquid that nobody sees (USomaFluidComponent::bRestsUnseen), in an empty world without a game or a renderer:
 *
 * - A puddle that lies still goes, whole, and is counted and found as before. About to be seen it is back in that frame, where it was, and lies still.
 * - It comes back when something solid beside it moves, when something comes to stand there, when other liquid falls there, and when somebody asks what liquid there is; and
 *   one that lies elsewhere stays away. When the floor under it is taken out of the game it stays away too, and once there is a floor again it lies on that.
 * - A spout that pours into a drain goes with its stream, lets nothing out meanwhile, and is back with the stream as whole as it was. Shut off, it runs out.
 * - Room is made of what is away before anything else goes, and what dries up goes on drying.
 *
 *   -run=SomaRestsTest [-Set=name=value,name=value] (console variables)
 *
 * Each finding is a line in the log (LogSomaLiquidTest), the last line says how many were right, and it ends with 0 if all were. Tools/try.py runs it.
 */
UCLASS()
class USomaRestsTestCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
