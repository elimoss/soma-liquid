#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SomaLiquidMirrors.generated.h"

class FSceneViewFamily;
class FSomaLiquidMirrorsView;
class USomaLiquidTwinComponent;
class USomaPoolTwinComponent;

/**
 * Experimental. Liquid in mirrors, where those are traced by rays (Lumen's hardware path): loose liquid, and the surface of a pool.
 *
 * A liquid's skin is made on the graphics chip and drawn in the engine's water shading, and rays know neither: a body that ran with honey
 * had none in the mirror, and a pool was black there. So each gets a twin that is on no screen and throws no shadow, and that rays
 * meet: the same skin, from the same memory of the chip, or the same surface, in a solid look made of the liquid's own
 * numbers. A mirror shows it lit as it shows everything else, and the light that goes round a room takes its colour with it.
 *
 * There is one of these in every world of a game that can trace rays, and it sees to every liquid by itself: nothing has to be
 * called. (A pool's own surface is kept from the rays while it has a twin.) Without rays there is no twin, and it costs nothing.
 *
 *     if (USomaLiquidMirrors* Mirrors = USomaLiquidMirrors::Of(this))
 *     {
 *         Mirrors->bShows = false;                // none of them is in mirrors
 *     }
 *
 * What it does not show: the films that liquid leaves on a body, a liquid whose skin the processor makes (soma.FluidGpu 0), and liquid that
 * lies on something where that is mostly what is seen: clear water, or any of them thinned out to a film (SeenThrough). Clear liquid in the
 * air is a pale grey.
 */
UCLASS()
class SOMALIQUID_API USomaLiquidMirrors : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** The one of the world that this is in. None in a run that cannot trace rays. */
	UFUNCTION(BlueprintPure, Category = "Soma|Mirrors", meta = (WorldContext = "In"))
	static USomaLiquidMirrors* Of(const UObject* In);

	/** Off: liquid is in mirrors as the engine has it, from the next picture on: loose liquid not at all, and a pool black. */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors")
	bool bShows = true;

	/** How near to a camera (cm) a liquid or a pool has a twin. */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors")
	float Within = 2500.f;

	/** Where liquid lies on something and more than this part of what is under it is seen through it, a mirror shows that and not the liquid (1: always the liquid). */
	UPROPERTY(BlueprintReadWrite, Category = "Soma|Mirrors")
	float SeenThrough = 0.5f;

	/** Why no liquid is in mirrors here. Empty where it is. */
	UFUNCTION(BlueprintPure, Category = "Soma|Mirrors", meta = (WorldContext = "In"))
	static FString GetWhyNot(const UObject* In);

	/** How many liquids and pools have a twin just now. */
	UFUNCTION(BlueprintPure, Category = "Soma|Mirrors")
	int32 HowMany() const { return Twins.Num() + Pools.Num(); }

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	/** Once for each picture of the game, after everything was handed to the renderer and before it is drawn. */
	void BeforeDrawing(const FSceneViewFamily& Views);

private:
	/** Once for each picture of the game, before its changes are handed to the renderer. */
	void BeforeSending(UWorld* In);
	bool Works() const;
	void LookAnew();
	void Clear();

	UPROPERTY(Transient)
	TArray<TObjectPtr<USomaLiquidTwinComponent>> Twins;
	UPROPERTY(Transient)
	TArray<TObjectPtr<USomaPoolTwinComponent>> Pools;
	/** Where the last picture was looked at from. */
	TArray<FVector> Eyes;
	double NextLook = 0.0;
	uint64 SentIn = 0;
	uint64 DrawnIn = 0;
	FDelegateHandle Sending;
	TSharedPtr<FSomaLiquidMirrorsView, ESPMode::ThreadSafe> View;
};
