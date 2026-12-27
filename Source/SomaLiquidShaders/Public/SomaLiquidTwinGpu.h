#pragma once

#include "CoreMinimal.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"

class FRDGPooledBuffer;
class FRHICommandListImmediate;
class FRHIGPUBufferReadback;
class FSomaFluidGpuSkin;
class FTexture;

/** What says how much is seen through a liquid where it lies on something (SomaLiquidTwin.usf). */
struct FSomaLiquidTwinLook
{
	/** What a cm of it stops of red, green and blue, and how much of its own colour it shows there (W). */
	FVector4f Stops = FVector4f(1.f, 1.f, 1.f, 1.f);
	/** Where it is only a film: how much of its own colour that shows, and how many cm of the liquid it stops as much as. */
	FVector2f Film = FVector2f(1.f, 0.f);
	/** Several liquids in one skin: the table of their looks, a row for each (null: one liquid alone, as the numbers above say) ... */
	const FTexture* Table = nullptr;
	/** ... and where in a row the numbers are: the texels of what a cm takes and scatters, and four times the texel and the part of it for what is in Stops.W, in Film.X and in Film.Y. */
	FUintVector4 Places = FUintVector4(0, 0, 0, 0);
	uint32 FilmPlace = 0;
};

/**
 * The triangles of a liquid's skin as mirrors are to have them (SomaLiquidTwin.usf): a list of a length that is known, for rays are
 * met by what is built over a list of a known length, and in it what there is of the skin in this frame, and nothing after that. The
 * drawing thread's.
 */
class SOMALIQUIDSHADERS_API FSomaLiquidTwinIndex
{
public:
	FSomaLiquidTwinIndex();
	~FSomaLiquidTwinIndex();

	FSomaLiquidTwinLook Look;
	/** Where it lies on something, and more than this part of what is under it is seen through it, it is left out (1: nowhere). */
	float SeenThrough = 1.f;
	/** Three numbers a triangle, for so many triangles. */
	TRefCountPtr<FRDGPooledBuffer> Index;
	uint32 Triangles = 0;

	/**
	 * Sees to it that the list is about as long as it has to be. Only the chip knows how many triangles the skin has, and it says so a few
	 * frames late: the list has room for some more than that, and is made anew when they come near to it, or when it has become much too long.
	 * True: it is another list now.
	 */
	bool Fits_RenderThread(const FSomaFluidGpuSkin& Of);
	/** Writes the list from the skin as it is now: to be called when the chip has been given the frame's own work on that. */
	void Write_RenderThread(FRHICommandListImmediate& RHICmdList, const FSomaFluidGpuSkin& Of);

private:
	/** How many triangles there are, on the way back from the chip: asked for in one frame each. */
	static constexpr uint32 MostAsked = 4;
	TUniquePtr<FRHIGPUBufferReadback> Asked[MostAsked];
	uint32 Asks = 0;
	uint32 Heard = 0;
	/** How many there were when that was last heard. */
	uint32 Has = 0;
};
