#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SomaFluidPatch.h"
#include "SomaFluidBudgetComponent.generated.h"

class USomaFluidComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSomaFluidDriesEvent, USomaFluidComponent*, Fluid, const FSomaFluidPatch&, Patch);

/**
 * Experimental. One budget for all the loose liquid of a level, whichever USomaFluidComponent it is of: the world's, and those that a creature or a jet has for
 * itself. A level in which much is thrown and spilled fills up with it: what runs, drips and creeps is worked out in every frame, and what lies at rest until somebody comes to it
 * (USomaFluidComponent::bRestsSeen). This looks at what there is a few times a second, and where there is too much of it, what is missed least dries up.
 *
 * What goes first: what nobody sees; if it is put away besides (USomaFluidComponent::bRestsUnseen), at once. Then what is seen, the farthest first (HowLittleMissed, for a game to say
 * otherwise): that sinks away over a second or two (USomaFluidComponent::Dry).
 *
 * What never goes: what lies on a body or beside one, so that nobody loses their coat or the puddle they stand in; what a pull holds, which is what a creature is made of; a
 * stream that comes out just now, and what has only just come; and what is in a basin (USomaFluidComponent::AddBasin). A pool (USomaLiquidComponent) is no loose liquid.
 * Nothing is kept from coming out: whatever is thrown finds room as ever, and what lies about makes it.
 *
 * Put one on any actor of the level, or have one made (Of). Without one nothing of this is done, and each USomaFluidComponent goes by its own MostParticles.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Loose Liquid Budget"))
class SOMALIQUID_API USomaFluidBudgetComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USomaFluidBudgetComponent();

	/** The one there is in a world, or (bMake) one made on an actor of its own. */
	UFUNCTION(BlueprintCallable, Category = "Soma", meta = (WorldContext = "WorldContextObject"))
	static USomaFluidBudgetComponent* Of(const UObject* WorldContextObject, bool bMake = true);

	/** No more particles than this in the whole level: whatever is made of loose liquid, a creature's own body too, but for what lies on bodies or in basins, and streams that are put away. 0: any number. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	int32 MostInLevel = 8000;

	/**
	 * And no more than this that are worked out in every frame: what runs, drips and creeps about in sight, and what lies near somebody. Only what is left over of what was poured or thrown, no
	 * creature's body; and not what is put away, at rest in sight or unseen (USomaFluidComponent::GetNumAway). 0: any number.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	int32 MostInSight = 4000;

	/** What has lain still for so long dries up by itself, though there be room (s; 0: it doesn't). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float DriesAfter = 20.f;

	/** Where any has come out for less than so long ago (s), none dries: a stream, a jet, and what has just been spilled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float SparesFor = 3.f;

	/** And what was put away and has come back for less than so long (s) doesn't count yet as worked out, nor does it dry: a puddle that somebody walks up to, or that comes into view, is as a rule at rest again by then. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float SparesWoken = 5.f;

	/** For how long it takes to dry up (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float DriesOver = 2.f;

	/** How large the pieces are that it goes by (cm), and how long it is from one look to the next (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "10", ClampMax = "500"))
	float PatchSize = 50.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float LooksEvery = 0.25f;

	/**
	 * How little some of it would be missed: the most dries up first. Less than nothing: it stays, whatever there is of it. As it comes: what nobody sees before all that is seen, then
	 * the more the farther it is from the nearest player's view (a point for each metre), with a tenth of a point for each second that it has lain still, up to two; and half as much again
	 * where it is only a film.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Soma")
	float HowLittleMissed(const USomaFluidComponent* Fluid, const FSomaFluidPatch& Patch) const;

	/** Some of it begins to dry up here: for a game to leave a stain. */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaFluidDriesEvent OnDries;

	/** How many particles there were at the last look, as MostInLevel and as MostInSight count them, and how many have begun to dry up since it began. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void GetCounts(int32& InLevel, int32& InSight, int32& Dried) const;

	/** Looks at all there is now, and has go what is to: done by itself every so often (LooksEvery). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Looks();

	/**
	 * Takes all that lies loose out of the level in this very frame: puddles, what drips and what hangs. For a moment when nobody sees it: the
	 * picture is dark, and somebody else comes in. Else what one attempt has left lying in the last rooms is worked out all through the next,
	 * and it costs the more the further apart it lies.
	 *
	 * It leaves alone: what lies on a body, whoever's, and all within Round (cm) of that, so somebody who stays behind keeps their coat and
	 * the puddle they lie in; what a pull holds together (USomaFluidComponent::AddPull: a creature's own body); what is in a basin; and what came out less than two
	 * seconds ago and is still in the air, so that no stream, jet or orb is cut off. A pool (USomaLiquidComponent) is no loose liquid, and stays.
	 *
	 * Returns how many particles went. (It needs none of these components in the level.)
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma", meta = (WorldContext = "WorldContextObject"))
	static int32 DryLoose(const UObject* WorldContextObject, float Round = 60.f);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void OnRegister() override;

private:
	double LookedAt = -1.0;
	int32 LastInLevel = 0;
	int32 LastInSight = 0;
	int32 HasDried = 0;
	/** Where the players look from. */
	TArray<FVector> Eyes;
	/** Since it last said so (soma.FluidTrace): when that was, how many looks, how long they took, and how many particles began to dry. */
	double SaidAt = -1.0;
	int32 SaidLooks = 0;
	double SaidMs = 0.0;
	int32 SaidDried = 0;
};
