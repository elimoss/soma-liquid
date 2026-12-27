#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "Tasks/Task.h"
#include "SomaFluidFootingComponent.generated.h"

class UBodySetup;
class USomaFluidComponent;
struct FSomaFluidFooting;

/**
 * Experimental. Ground to stand on, out of loose liquid that has set (USomaFluidComponent): a deep tub of it that has frozen, a floor that has melted and is stone again. Put it on any actor, and say whose liquid it
 * goes by (Fluid; none: the level's own).
 *
 * What has set of loose liquid is solid to other liquid by itself, and to nobody else: whoever treads on a frozen puddle is borne by the floor under it. Where there is depth under it this bears them: boxes, as few as cover what
 * has set, as high as that is, and solid to all that a floor is solid to. It has them anew as more of it sets or some of it gives way, a few times a second at the most.
 *
 * Nobody is thrown out of it as it sets: round whoever is in it deeper than a step there is none (Step, KeepsOff). It is not seen. What is seen is the liquid.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Fluid Footing"))
class SOMALIQUID_API USomaFluidFootingComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	USomaFluidFootingComponent();

	/** Whose liquid it goes by. None: one on the same actor, or else the level's (USomaFluidComponent::Of). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaFluidComponent> Fluid;

	/** It bears. Off: it is no more than looked up (GetFooting). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bBears = true;

	/** It goes by blocks so wide (cm), which lie along the component's own axes: so ragged is its rim. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "3", ClampMax = "50"))
	float Block = 10.f;

	/** A block bears once so much of it has set (a share of it, seen from above), and is so thick there (cm). What is thinner lies on something that bears, or bears nobody. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.05", ClampMax = "1"))
	float Share = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Thin = 4.f;

	/** Blocks whose tops are no further apart than this (cm) are one box: more, and it is fewer of them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.1", ClampMax = "20"))
	float Exact = 1.f;

	/** Whoever is in it deeper than so (cm) has none of it nearer to any part of them than so (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Step = 25.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float KeepsOff = 7.f;

	/** Only what has set no further from what this is attached to than so bears somebody, along its axes (half of how long and how wide that is, cm): a floor that sets is one, and what somebody has carried off on
	 *  their legs and left lying is none. 0: wherever it lies. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	FVector2D Only = FVector2D::ZeroVector;
	/** And only what is no higher over that than so (cm): what has run up somebody who is in it stands round them once it has set, and is no ground for whoever comes by. 0: however high it is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float OnlyUnder = 0.f;

	/** And these have none of it near them however little of them is in it: whoever something else bears for as long, or holds. */
	UPROPERTY(BlueprintReadWrite, Category = "Soma")
	TArray<TObjectPtr<AActor>> Spares;

	/** So long it goes by at least between two looks at the liquid (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.02"))
	float Often = 0.2f;

	/** Whether it bears at a place (the world), no further over or under that than so (cm); and how high its top is there (the world's height). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool GetFooting(const FVector& At, float Within, float& OutHeight) const;

	/** How much ground it is now, seen from above (cm2), and in how many boxes. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetArea() const;
	UFUNCTION(BlueprintPure, Category = "Soma")
	int32 GetNumBoxes() const { return Boxes.Num(); }

	/** Looks at the liquid now, and waits for what comes of it: for whoever has just set some, and wants it to bear at once. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void LookNow();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual UBodySetup* GetBodySetup() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;

private:
	USomaFluidComponent* Whose() const;
	/** Has a look at the liquid, and at who is in it: what they come to is worked out beside the game (Found). */
	void Looks();
	/** What came of that. */
	void Takes();

	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<UBodySetup> Bears;
	/** What bears now: boxes along its own axes (cm); and whether they were made to (bBears). */
	TArray<FBox3f> Boxes;
	bool bBore = true;
	TSharedPtr<FSomaFluidFooting, ESPMode::ThreadSafe> Found;
	UE::Tasks::FTask Finds;
	float Since = 1.e9f;
	/** Whether all of what it has was found while the liquid stood still, with nobody in it: then there is nothing to look at anew. */
	bool bStill = false;
	/** It has been put to another place since it has had these boxes. */
	bool bElsewhere = false;
};
