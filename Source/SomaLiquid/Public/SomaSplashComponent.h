#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "SomaSplashComponent.generated.h"

class USceneComponent;
class UMaterialInterface;
class USomaFluidComponent;
class USomaLiquidComponent;
struct FSomaSplashPool;
struct FSomaSplashState;

/** Something splashes in a pool (USomaSplashComponent::OnSplash): about where, how fast the fastest of it struck the surface or broke out of it (cm/s; 0: it is in, and only sweeps along), and how much was thrown up (cm3). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FSomaSplashEvent, USomaLiquidComponent*, Pool, FVector, At, float, Struck, float, Volume);

/**
 * Experimental. What goes into the pools of a level (USomaLiquidComponent), and what comes out of them, strikes liquid out of them, as real liquid (USomaFluidComponent). A pool by itself is a surface that carries
 * waves: whoever falls in makes a ring, and nothing leaves it. With this one an arm or a leg that goes in fast throws up a crown all round it, one that sweeps along near the surface throws ahead of
 * itself, and where something large has gone under the hole behind it closes and a column rises in its middle. Whoever leaps out of a pool bursts through its surface, draws a tail of it up after them, and rains the
 * rest off on the way. All of it tears as it flies, into strands and drops of many sizes. What goes up comes down: back into the pool, on to the floor beside it, on whoever stands there.
 *
 * Nothing says that this is a fall, that a wade and that a leap. For every part that is cut by the surface it is worked out how much that takes along there and how fast, from its shape, its slant and how it goes
 * (SomaSplashSheet.h has the reckoning, and where it is from), and what of that would rise higher than LeastHeight is thrown. So whoever falls in flat throws far more than somebody who goes in like a knife, and
 * whoever slips in or out slowly throws nothing at all. A thick liquid throws lower: honey not half as high as water.
 *
 * Put one on any actor of the level, or have one made (Of). Without one pools are as they were. It finds the pools by itself, and who may go in: every character that has a physics asset, by the shapes in that and as
 * thick as the skin is round them, and whatever physics moves, however fast that comes and however close by it is let go (each pool looks in every frame who is at its surface: USomaLiquidComponent::GetAtSurface).
 * Anything else that is to splash is told to it (AddThing). It tells a pool in turn of all whom it sees go through the surface (GoesThrough), so that this heaps up round whoever dives in, sinks round whoever leaps out
 * and sends its rings, also for a creature that is no pawn. While nobody is near a pool it does next to nothing.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Pool Splash"))
class SOMALIQUID_API USomaSplashComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USomaSplashComponent();

	/** The one there is in a world, or (bMake) one made on an actor of its own. */
	UFUNCTION(BlueprintCallable, Category = "Soma", meta = (WorldContext = "WorldContextObject"))
	static USomaSplashComponent* Of(const UObject* WorldContextObject, bool bMake = true);

	/** Which pools. None named: every pool of the level. (Never a film on a floor, USomaLiquidComponent::bLies, nor one that lets nothing go, bLoose off.) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TArray<TObjectPtr<USomaLiquidComponent>> Pools;

	/** A pool less deep than this is left out (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1"))
	float LeastDepth = 10.f;

	/** So many times as much is thrown as comes of the reckoning. More than 1 is for the look of it; 0: nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "10"))
	float Strikes = 1.f;

	/** Only what would rise higher than this is thrown (cm): the pool's own waves show the rest. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "100"))
	float LeastHeight = 8.f;

	/**
	 * No more drops than this a second for each pool, and no more than that at once. Somebody who falls in flat would throw up some ten litres, or 10,000 drops of 1 cm: where there is more than there may
	 * be, what is thrown has more and larger holes in it, and the strands between them stay as thick.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "20000"))
	int32 MostDrops = 4000;

	/** How wide a drop is (cm): it stands for that much liquid cubed (USomaFluidComponent::ParticleSize). Half as wide is eight times as many for the same splash. Read when the first pool is found. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.3", ClampMax = "5"))
	float DropSize = 1.f;

	/** Which loose liquid the drops go into. None, as it comes: one of its own, with drops of DropSize. The level's own (USomaFluidComponent::Of): its drops are as wide as that has them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaFluidComponent> Into;

	/** Further than this from every player's view nothing is thrown, and no surface is stirred by it (cm). 0: wherever it is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float SeenFrom = 3000.f;

	/** Something splashes: for a sound, or whatever a game makes of it. Told at most ten times a second for each pool. */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaSplashEvent OnSplash;

	/**
	 * Something that it doesn't find by itself splashes too, such as an oar in somebody's hands. It is taken for a rod with round ends, from A to B in the thing's own space, so wide from its middle (cm; A and B the same: a ball).
	 * What it strikes out goes no higher than about Highest (cm; 0: as high as it goes). Drops leave a pool about as fast as whatever strikes them out: at 5 m/s, somebody who jumps in, they rise 1.3 m, and at 12 m/s, what a
	 * game shoots out of a pool, 7 m, which is above the ceiling of most rooms. Said again for the same thing it takes the place of what was said before.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void AddThing(USceneComponent* Thing, FVector A, FVector B, float Radius, float Highest = 0.f);

	UFUNCTION(BlueprintCallable, Category = "Soma")
	void RemoveThing(USceneComponent* Thing);

	/** How many drops it has thrown in all, and how much liquid that was (cm3). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	int32 GetNumThrown() const { return NumThrown; }

	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetThrown() const { return float(Thrown); }

	/** The loose liquid that its drops go into. Null as long as it has found no pool. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	USomaFluidComponent* GetDrops() const { return Into ? Into.Get() : Own.Get(); }

	/**
	 * That loose liquid, made now if there is none yet: for something else that strikes drops out of a liquid and throws them by itself (a pool that stands on its side, USomaUprightPoolComponent), so that all that splashes in a
	 * level is one liquid with one limit.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	USomaFluidComponent* MakeDrops();

	/** How long its work took in the last frame (ms). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetCostMs() const { return float(CostMs); }

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void OnUnregister() override;

private:
	/** Looks for pools, and for the characters of the level, that have come or gone. */
	void Finds();
	void FindsGuests();
	/** Whom of the others the pools have at their surfaces in this frame. */
	void Meets();
	/** Somebody or something that may go in from now on. */
	void Knows(USceneComponent& Whom);
	/** Which of a pool's rods are near it, where, and where they were a frame ago. */
	void Follows(FSomaSplashPool& Each, double Dt, bool bAnew);
	/** What of them goes through its surface, for the pool. */
	void Tells(const FSomaSplashPool& Each, float DeltaTime) const;
	/** One pool's frame. */
	void Strike(FSomaSplashPool& Each, float DeltaTime);

	TSharedPtr<FSomaSplashState> State;
	UPROPERTY(Transient)
	TObjectPtr<USomaFluidComponent> Own;
	/** What drops are drawn with, once there is a pool that they can come out of: to be there before the first of them flies. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> Kept;
	int32 NumThrown = 0;
	double Thrown = 0.0;
	double CostMs = 0.0;
};
