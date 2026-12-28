#pragma once

#include "CoreMinimal.h"
#include "SomaThickCoatLay.h"
#include "Templates/RefCounting.h"

class FRDGPooledBuffer;
class FRHITexture;
class FSomaWetMapGpu;

/** What the next step of a coat goes by. */
struct SOMALIQUIDSHADERS_API FSomaThickCoatStep
{
	/** For each of the coat's bones (FSomaThickCoatLay::Bones): which way is down now, in the reference pose of what the bone moves (X, Y, Z), and how deep the origin of the reference pose lies under the surface of a pool that the mesh is in, moved by that
	 * bone (W, cm; NoPool without one). What is under the surface comes out with a fresh coat. */
	TArray<FVector4f> Downs;
	static constexpr float NoPool = -1.e6f;
	/** How thick a fresh coat of each of the four liquids of the film's map is (cm; 0: it leaves a film and no more). */
	FVector4f Thick = FVector4f(0.f, 0.f, 0.f, 0.f);
	float DeltaTime = 0.f;
	/** How fast a coat of 1 cm runs down an upright wall (cm/s; it goes with the square of the thickness), and the highest speed. */
	float Runs = 1.6f;
	float RunsMost = 8.f;
	/** Which part of a fresh coat doesn't run off, on average: it differs from place to place. */
	float Rests = 0.48f;
	/** How fast bumps even out (cm2/s in a coat of 1 cm). */
	float Levels = 0.2f;
	/** How fast it draws together into runs on a wall, and into drops under an overhang (cm2/s). */
	float Gathers = 3.f;
	/** How high it piles up on a wall, and under an overhang, in thicknesses of a fresh coat. */
	float Piles = 1.8f;
	float Hangs = 2.4f;
	/** How thick it is round whatever stands in a pool, at the level of the pool's surface, in the same. It is drawn up into a collar there, which is gone a hand's breadth over and under the surface. */
	float Collars = 2.8f;
	/** The runs that it gathers into. Fronts: how fast the front of one goes down an upright wall out of a coat as thick as a fresh one, in multiples of Runs. Proud: how far a run stands out of the coat round it at its front, as a part of its width. */
	float Fronts = 9.f;
	float Proud = 0.42f;
	/** For tests: what the cells have after the step (SomaThickCoat.usf, Has) and what touched them before it (Touched), read back from the chip and given to this on the drawing thread. Everything waits for that. None: nothing is read back. */
	TFunction<void(TConstArrayView<FVector4f> Has, TConstArrayView<float> Touched)> Told;
};

/**
 * A coat of a viscous liquid on a mesh that is up to a centimetre or two thick, runs down it, closes gaps and thins with the film that is under it (FSomaWetMapGpu). It is computed on the graphics chip from the film's map, so it takes no particles, and
 * nothing of it is read back: it is there to be seen, and what a game asks of a film (how much of a body is covered, how it sticks) goes by the film as before.
 *
 * It is laid out once for a mesh (FSomaThickCoatLay). Then one step a frame (Steps) moves the coat from cell to cell and the runs down their ways, and writes how thick both are into a volume texture over the mesh's reference pose, where a material finds it by the reference
 * position of what it draws (red: how thick it is, cm; green: how much of its thickness it may have there). The film has to be painted before the step.
 */
class SOMALIQUIDSHADERS_API FSomaThickCoatGpu : public TSharedFromThis<FSomaThickCoatGpu, ESPMode::ThreadSafe>
{
public:
	/** With the lay of its mesh, which others may have as well. The graphics chip gets that, and the memory for the rest, at the first step. */
	explicit FSomaThickCoatGpu(const TSharedRef<const FSomaThickCoatLay, ESPMode::ThreadSafe>& InLay);
	~FSomaThickCoatGpu();
	FSomaThickCoatGpu(const FSomaThickCoatGpu&) = delete;
	FSomaThickCoatGpu& operator=(const FSomaThickCoatGpu&) = delete;

	const FSomaThickCoatLay& GetLay() const { return *Lay; }

	/** One step: Film, the texture of the mesh's film; Volume, a texture as large as FSomaThickCoatLay::Across in PF_G16R16F that shaders can write to. Both are asked for on the drawing thread. */
	void Steps(TFunction<FRHITexture*()>&& Film, TFunction<FRHITexture*()>&& Volume, FSomaThickCoatStep&& By);
	/** It is as thick as a copy of it was: Was, the copy's volume. (The film has to have been taken over before.) */
	void TakesOver(TFunction<FRHITexture*()>&& Film, TFunction<FRHITexture*()>&& Volume, TFunction<FRHITexture*()>&& Was, const FVector4f& Thick);
	/** The one volume as it is now into the other, which is as large and of the same kind. */
	static void Copies(TFunction<FRHITexture*()>&& From, TFunction<FRHITexture*()>&& To);
	/**
	 * Empties all of a volume. One that the engine has just made is empty only in its first slice, whatever it is asked for, and has in the others what lay in that memory before. The steps write no voxel away from the mesh's skin, so it would stay there, and
	 * a vertex of the coat that lies among such voxels would stand out by as much as they say: metres.
	 */
	static void Empties(TFunction<FRHITexture*()>&& Volume);

private:
	friend class FSomaWetMapGpu;
	struct FPass;
	TSharedRef<const FSomaThickCoatLay, ESPMode::ThreadSafe> Lay;
	/** On the chip: its lay, how thick it is, and what touches it. */
	TRefCountPtr<FRDGPooledBuffer> AtThere;
	TRefCountPtr<FRDGPooledBuffer> OfThere;
	TRefCountPtr<FRDGPooledBuffer> NextThere;
	TRefCountPtr<FRDGPooledBuffer> TexelsThere;
	TRefCountPtr<FRDGPooledBuffer> VoxelsThere;
	TRefCountPtr<FRDGPooledBuffer> OnThere;
	TRefCountPtr<FRDGPooledBuffer> HasThere;
	TRefCountPtr<FRDGPooledBuffer> TouchedThere;
	TRefCountPtr<FRDGPooledBuffer> RunsThere;
	TRefCountPtr<FRDGPooledBuffer> RunCellsThere;
	TRefCountPtr<FRDGPooledBuffer> RunsAtThere;
	TRefCountPtr<FRDGPooledBuffer> RunHasThere;
};
