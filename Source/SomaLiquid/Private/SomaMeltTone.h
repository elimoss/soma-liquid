#pragma once

#include "CoreMinimal.h"
#include <atomic>

class FRHIGPUTextureReadback;
class UTextureRenderTarget2D;

/**
 * What colour something is all over, on the average, out of its photographs (USomaMeltComponent): for what its liquid leaves on whoever has been in it. It is read back from the graphics chip, a few frames after it was asked for.
 */
struct FSomaMeltTone : public TSharedFromThis<FSomaMeltTone, ESPMode::ThreadSafe>
{
	FSomaMeltTone();
	~FSomaMeltTone();

	/** The photograph of its colour, with its smaller sizes; and the one whose fourth number says how much of each point is the thing at all (none: whatever isn't black). Once they are taken, and on the way to being drawn. */
	void Asks(UTextureRenderTarget2D* Colour, UTextureRenderTarget2D* Rest);
	/** Once a frame, until it says that it is known. */
	bool Looks();
	/** Whether there is any. False until it is known, and where nothing came back. */
	bool Get(FLinearColor& OutTone) const;

	/** The same from the numbers: colours, and as many numbers for how much of each is the thing (none: whatever isn't black counts in full). False if there is nothing of it. */
	SOMALIQUID_API static bool Works(TConstArrayView<FVector3f> Colours, TConstArrayView<float> Much, FVector3f& OutTone);

private:
	enum class EIs : uint8 { Nothing, Asked, Known };
	std::atomic<EIs> Is { EIs::Nothing };
	bool bAny = false;
	FVector3f Tone = FVector3f::ZeroVector;
	FIntPoint Sizes[2];
	/** (the colour in eight bits a number and finer where it is dark, as FColor has it, or in sixteen; and the other likewise, but even) */
	bool bEight[2] = {};
	TUniquePtr<FRHIGPUTextureReadback> Back[2];
};
