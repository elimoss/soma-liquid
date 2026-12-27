#pragma once

#include "Commandlets/Commandlet.h"
#include "SomaBlobTestCommandlet.generated.h"

class USomaBlobComponent;

/**
 * Blobs (USomaBlobComponent), in empty worlds without a game or a renderer, with particles of 6.3 mm and of 8, at 60 frames a second and at 30:
 *
 * - One that lies there is no liquid at all as long as nobody is near. When a thing moves near it, it is, in that frame, and neither stirs nor counts as the plain liquid; when that has gone it is a picture again.
 * - It can be pushed aside and dropped from a hand's breadth, and stays whole. Trodden on, it bursts, once, and what was in it is the plain liquid.
 * - Thrown, it flies whole and as a stone does, and bursts on the wall that it strikes.
 * - Two side by side stay two. It can be put back, taken out of the world, burst by a game and robbed of its liquid at any time, and leaves no pull and no liquid that is told apart behind.
 * - Where there is no room for it, it stays a picture and says why.
 *
 *   -run=SomaBlobTest [-Sizes=0.63,0.8] [-Frames=60,30] [-Litres=0.5] [-Set=name=value,name=value] (console variables)
 *
 * Each finding is a line in the log (LogSomaLiquidTest), the last line says how many were right, and it ends with 0 if all were. Tools/try.py runs it.
 */
UCLASS()
class USomaBlobTestCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;

	/** How often it was told of one that burst, and of the last: which, whose body, and where. */
	UFUNCTION()
	void Hears(USomaBlobComponent* Blob, AActor* By, FVector At);
	int32 Heard = 0;
	TWeakObjectPtr<USomaBlobComponent> Last;
	FVector LastAt = FVector::ZeroVector;

private:
	void Plays(struct FSomaLiquidStage& On, float Size, double Frames, float Litres);
};
