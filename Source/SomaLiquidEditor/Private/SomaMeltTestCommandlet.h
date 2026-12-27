#pragma once

#include "Commandlets/Commandlet.h"
#include "SomaMeltTestCommandlet.generated.h"

class UPrimitiveComponent;
class USomaMeltComponent;
struct FSomaLiquidStage;

/**
 * Something solid that melts (USomaMeltComponent) and what bears somebody on liquid that has set (USomaFluidFootingComponent), in an empty world without a game or a renderer:
 *
 * - What a shape is filled with: a block, two that stand in one another, a chair of thin boards and a slab hold as much liquid as they are large, right up to their faces and nothing beside them; a sheet holds none.
 * - What is read out of photographs: how much higher a stone's pattern is seen than it lies, and what colour the thing is all over.
 * - The ground on what has set: as few boxes as cover it, as high as it is, none where somebody is in it, and none of what is too thin.
 * - A cone on a floor melts, runs flat, sets hard where it lies, bears a block that is dropped on it and stops water, melts once more, and is put back as it was.
 * - A slab over a pit that was made ready costs nothing while it waits, and is liquid in the frame in which it is told, without anything in it moving. Cold sets it, and it thaws.
 * - What a game may do in between: have it melt in the frame in which it has set, change the thing itself while its liquid waits, and put it back in the moment in which it gives way.
 *
 *   -run=SomaMeltTest [-Set=name=value,name=value] (console variables) [-Only=Shapes, Photographs, Footing, Cone, Door, Waits, Slab or Between: that part alone]
 *
 * Each finding is a line in the log (LogSomaLiquidTest), the last line says how many were right, and it ends with 0 if all were. Tools/try.py runs it.
 */
UCLASS()
class USomaMeltTestCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;

private:
	/** What a game does with a thing that melts at moments of its own. */
	void Between(FSomaLiquidStage& On);

	/** Told that the thing is no longer solid, or is again: puts it back. */
	UFUNCTION()
	void Changed(UPrimitiveComponent* What);

	/** What is put back by that, and how often it has been. */
	TWeakObjectPtr<USomaMeltComponent> Melts;
	int32 Told = 0;
};
