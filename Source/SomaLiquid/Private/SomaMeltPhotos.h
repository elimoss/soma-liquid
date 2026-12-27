#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class UPrimitiveComponent;
class USceneCaptureComponent2D;
class USceneComponent;
class UTextureRenderTarget2D;
struct FSomaMeltStands;

/**
 * Photographs of something solid, square on, for its liquid to look as it did (USomaMeltComponent, SomaMelted.ush): its colour, without any light on it; the way that it faces, in the world; how far it was from the
 * camera (cm); and the rest of what its material says: how rough it is, how much of the light from all round gets to it, how much it throws back or how much of a metal it is (one number for both, SomaMelted.ush), and 1 where there is
 * anything of it at all.
 * From above, or from its six sides on one sheet: above and below, then the two ends of x and of y, three across and two down.
 *
 * They may be taken one in each frame: each is a picture of its own to draw. (Begin, then Takes until it says that that was the last.) Whoever has them taken keeps the sheets and the camera from being thrown away: the
 * pointers here are plain ones.
 */
struct FSomaMeltPhotos
{
	UTextureRenderTarget2D* Colour = nullptr;
	UTextureRenderTarget2D* Relief = nullptr;
	UTextureRenderTarget2D* Deep = nullptr;
	/** None where the plugin's material for it isn't there: the thing is as rough then as its liquid is told that it was, and has no dark in its joints. */
	UTextureRenderTarget2D* Rest = nullptr;
	/** What one side is taken on before it is laid on its sheet, of either format. None for a photograph from above. */
	UTextureRenderTarget2D* Wide = nullptr;
	UTextureRenderTarget2D* Narrow = nullptr;
	/**
	 * For a thing whose material draws its points further off than its mesh is: three small ones more, of its widest side, from which it is found out how much higher its pattern is seen than it says that it lies. That is known some
	 * frames after the last of them. None for any other.
	 */
	UTextureRenderTarget2D* Tries[3] = {};
	TSharedPtr<FSomaMeltStands, ESPMode::ThreadSafe> Stands;

	/** Nothing is photographed as if it were less wide than twice so much (cm): a sheet has no thickness. */
	static constexpr float Least = 0.5f;

	/** What is to be photographed: a box, by its middle and its turn in the world and half its size (cm); how far outside each of its sides the camera stands; from above alone; how many points to a cm, and to the whole of one side. */
	struct FWhat
	{
		FTransform Where;
		FVector3f Half = FVector3f::OneVector;
		float Beyond = 10.f;
		bool bFromAbove = true;
		float PointsACm = 8.f;
		int32 MostPoints = 1024;
		/** How much higher or lower than it lies its pattern may be seen (cm), if it is one of those whose may (Stands). */
		float Deepest = 10.f;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> Of;
	};

	/** Lays out the sheets, for By (their outer, on whose actor the camera is made if there is none yet). False where nothing is drawn at all. */
	bool Begin(USceneComponent* By, const FWhat& InWhat, TObjectPtr<USceneCaptureComponent2D>& Camera);

	/**
	 * Takes the next so many of them, of these meshes and nothing else, as they stand now. They are drawn before the frame that is being made. The camera has to stay until that one has been drawn. True once there is no
	 * more to take.
	 */
	bool Takes(USceneCaptureComponent2D* Camera, int32 Many = MAX_int32);

	/** What the last of each side's is taken with (M_SomaLiquidPhotoRest). It is loaded as it is first asked for: whoever is about to need it asks early, and keeps it. */
	static UMaterialInterface* Hands();

	/**
	 * Whether a mesh is drawn with all that is its own by now, so that it can be photographed: until its materials, their pictures and its pipelines are there, the engine draws something grey in its place. What isn't there is asked
	 * for, in full: its pictures too, however far off whoever plays may be. bNow: a material that isn't made yet (in the editor alone) is made here and now, however long that takes.
	 */
	static bool IsAllThere(UPrimitiveComponent& Of, bool bNow = false);

private:
	FWhat What;
	FIntPoint Size = FIntPoint::ZeroValue;
	int32 Sides = 1;
	/** Which is next: side by side, and of each its colour, its relief, how far it is and the rest; and after those the three small ones. */
	int32 Next = 0;
	void TakesTry(USceneCaptureComponent2D& Camera, int32 Which);
};
