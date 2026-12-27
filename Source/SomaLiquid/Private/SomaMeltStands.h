#pragma once

#include "CoreMinimal.h"
#include <atomic>

class FRHIGPUTextureReadback;
class UTextureRenderTarget2D;

/**
 * How much higher a thing's pattern is seen than the thing says that it is (USomaMeltComponent, SomaMelted.ush).
 *
 * Many a stone's material draws its joints deeper than its mesh is: the more it is looked at from the side, the further off is the point of its pictures that it shows (parallax occlusion mapping). And beside that it says of each
 * point how far behind the mesh it lies (its pixel depth offset), which is what a photograph of the depth has. The two need not agree. One pack's paving has its bricks stand up out of the mesh by as much as
 * its joints are deep, and says that they begin at it: seen from straight above that is the same, and from the side everything on it is seen where a floor would have it that lies some 4 cm higher.
 *
 * So it is found out from the picture itself: one photograph from straight in front, and one from aslant with how far off each of its points is. Where the second says that a point lies, the first has its colour a little nearer to the
 * eye, by the same way all over; and at half a right angle that way is as long as the pattern is higher. It is read back from the graphics chip, and worked out, beside the game: a few frames.
 */
struct FSomaMeltStands : public TSharedFromThis<FSomaMeltStands, ESPMode::ThreadSafe>
{
	FSomaMeltStands();
	~FSomaMeltStands();

	/** How many points each photograph is long and wide, what half of that comes to (cm), how far from the middle the camera stands for the one aslant, and how much higher or lower it is looked for (cm). */
	int32 Points = 192;
	float Half = 60.f;
	float Off = 100.f;
	float Most = 10.f;

	/** The colour from straight in front, the colour from aslant, and how far off that is there: once they are taken, and on the way to being drawn. */
	void Asks(UTextureRenderTarget2D* const (&Sheets)[3]);
	/** Once a frame, until it says that it is known. */
	bool Looks();
	/** How much higher (cm). Nought until it is known, and where nothing says so. */
	float Get() const { return Is.load() == EIs::Known ? High : 0.f; }

	/**
	 * The same from the numbers: colours row by row from the top left, straight in front and aslant, and how far off the latter are. The camera of the second stands above the first one's upper edge, half a right angle from either
	 * way, and sees the same width.
	 */
	SOMALIQUID_API static float Works(TConstArrayView<FVector3f> Straight, TConstArrayView<FVector3f> Aslant, TConstArrayView<float> Far, int32 Points, float Half, float Off, float Most);

private:
	enum class EIs : uint8 { Nothing, Asked, Worked, Known };
	std::atomic<EIs> Is { EIs::Nothing };
	float High = 0.f;
	TUniquePtr<FRHIGPUTextureReadback> Back[3];
};
