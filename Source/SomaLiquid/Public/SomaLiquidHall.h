#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SomaLiquidHall.generated.h"

class FSceneViewFamily;
class FSomaLiquidHallView;
class UMaterialParameterCollection;

/**
 * Experimental. A dark hall for liquids that are metals to mirror, where the engine has no mirrors.
 *
 * A polished metal is nothing but what is round it. With Lumen's reflections, with rays or without, that is the level itself. Without them (r.ReflectionMethod 0 or 2, or a level of quality that leaves them out) all that the engine gives it is the level's
 * sky light and glints of the lamps, and in a dark room it is grey plastic there. So it can have a hall of its own to mirror: a floor of slabs, walls some metres off, a vault in the dark, and haze, in the light of the lamps that truly burn near it, from
 * where they truly are (SomaLiquidHall.ush). It takes the place of the sky light on what of the metal is polished, all but a tenth of that, and of its look's Gleam; frost on it is lit as before.
 *
 * It is right in halls and wrong under an open sky, so a level says that it is to be there. All else goes by itself: it comes and goes with the engine's mirrors, also while the game runs.
 *
 *     if (USomaLiquidHall* Hall = USomaLiquidHall::Of(this))
 *     {
 *         Hall->bShows = true;                // this level is a dark hall
 *     }
 *
 * It costs what one more look at each lamp near them costs, at the points of the picture that show such a metal, and nothing where the engine has mirrors. What it doesn't show: any other thing of the level, and whoever stands before it.
 * For the liquid itself, pools, and a creature's skin (ESomaLiquidSurface::Metal, MetalPool, WornMetal), and for materials of a game's own that call SomaLiquidHall with the numbers of the plugin's collection for it (Collection).
 */
UCLASS()
class SOMALIQUID_API USomaLiquidHall : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** The one of the world that this is in. None in a run that draws nothing. */
	UFUNCTION(BlueprintPure, Category = "Soma|Mirrors", meta = (WorldContext = "In"))
	static USomaLiquidHall* Of(const UObject* In);

	/** This level is a dark hall: metals have one to mirror where the engine has no mirrors. Off: they mirror the level's sky light there, as everything else does. */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors")
	bool bShows = false;

	/** How bright the hall is in them, against what the lamps would make of it (1: as they would). */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors", meta = (ClampMin = "0"))
	float Bright = 1.f;

	/** How far off its walls stand all round (cm). */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors", meta = (ClampMin = "100"))
	float Far = 700.f;

	/** How large the slabs of its floor are (cm). */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors", meta = (ClampMin = "10"))
	float Slab = 95.f;

	/** How much of the light its stone throws back (0 to 1). As it comes that is wet, dark stone: a paler floor made silver look like paint. */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors", meta = (ClampMin = "0", ClampMax = "1"))
	float Stone = 0.09f;

	/** How much of the light that comes through a metre of its air is thrown aside (0 to 1). (The engine's own mirrors show nothing of the mist that a level's lamps shine in, and a misty mirror is a dull one: so there is hardly any.) */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors", meta = (ClampMin = "0", ClampMax = "1"))
	float Haze = 0.004f;

	/** Metals mirror it just now. */
	UFUNCTION(BlueprintPure, Category = "Soma|Mirrors")
	bool IsSeen() const { return bSeen; }

	/** Why no metal mirrors it here. Empty where they do. */
	UFUNCTION(BlueprintPure, Category = "Soma|Mirrors", meta = (WorldContext = "In"))
	static FString GetWhyNot(const UObject* In);

	/** What the materials read it from: the plugin's collection of its numbers (MPC_SomaLiquidHall). HallIs: whether there is one, how bright, Far, Slab; HallOf: Stone, Haze. None where the plugin's content is not there. */
	UFUNCTION(BlueprintPure, Category = "Soma|Mirrors")
	static UMaterialParameterCollection* Collection();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	/** Once for each picture of the game, before it is drawn. */
	void BeforeDrawing(const FSceneViewFamily& Views);

private:
	/** The engine has mirrors in the pictures of this world: Lumen's. */
	bool bMirrors = true;
	bool bSeen = false;
	/** As the materials were told last: HallIs and HallOf. */
	FLinearColor Told[2] = { FLinearColor(-1.f, 0.f, 0.f, 0.f), FLinearColor(-1.f, 0.f, 0.f, 0.f) };
	TSharedPtr<FSomaLiquidHallView, ESPMode::ThreadSafe> View;
};
