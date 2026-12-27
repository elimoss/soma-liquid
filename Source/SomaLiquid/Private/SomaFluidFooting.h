#pragma once

#include "CoreMinimal.h"

/** What bears somebody on liquid that has set (USomaFluidFootingComponent): from where its particles are to a few boxes. All of it by one set of axes, z up (cm). */
struct FSomaFluidFooting
{
	/** What it goes by: where what has set is, how far apart that lies, and the component's own numbers. */
	TArray<FVector3f> At;
	float Spacing = 1.f;
	float Block = 10.f;
	float Share = 0.5f;
	float Thin = 4.f;
	float Exact = 1.f;
	float Step = 25.f;
	/** Whoever may be in it: a box round each part of them, with as much round it as is to be free. */
	TArray<FBox3f> In;
	/** No more boxes than this: where it takes more to be as exact as asked it is less so. */
	int32 Most = 300;

	/** What comes of it. */
	TArray<FBox3f> Boxes;

	SOMALIQUID_API void Finds();
};
