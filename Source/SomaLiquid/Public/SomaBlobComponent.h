#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "SomaLiquids.h"
#include "SomaBlobComponent.generated.h"

class UPrimitiveComponent;
class USomaBlobComponent;
class USomaFluidComponent;
class USomaFluidSurfaceComponent;
class USomaLiquidAsset;
struct FSomaBlobShape;

/** It has burst: on whose body (none: on the level or a thing, or it was told to), and where (the world). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FSomaBlobBurstSignature, USomaBlobComponent*, Blob, AActor*, By, FVector, At);

/**
 * Experimental. A blob: some liquid in a skin that holds it together, as a water balloon is. It lies on the floor as a ball that has sunk in a little, wobbles when it is touched, rolls aside, and flies whole when it is
 * thrown (Throw). It bursts when something presses in on it so far (Gives): a foot that comes down on it, a wall that it is thrown at. What was in it is the world's loose liquid from then on (USomaFluidComponent) and does
 * what that does: a glue sticks, an oil leaves the floor slippery. Until then it does none of that, and nobody is wet with it.
 *
 * Put it on any actor. Its place is the floor under it. While nobody is near, it is a picture of itself, which costs what any small mesh does and is seen in the editor too. When somebody comes near (WakesWithin), or a
 * thing that moves, or liquid that does, it is liquid: the same shape, of as many particles as so much liquid has anywhere (half a litre: 980 of 8 mm, 2000 of 6.3 mm), at the price of those. A second after they have gone it is a
 * picture again, wherever it has come to lie.
 *
 * It knows nothing of who treads on it or what for (OnBurst tells), needs nothing but the liquid's plugin, and may come and go at any time: taken out of the world while it is whole, what is in it goes with it; what has
 * burst stays. What it can't do: nothing is stretched over what goes into it, as a skin of rubber would be, so a thin bar goes some way in before it bursts. And while any blob is awake, all the liquid of the
 * component it is in is worked out on the processor (FSomaFluidPull::bToItsMiddle), whatever is on the graphics chip otherwise.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent))
class SOMALIQUID_API USomaBlobComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	USomaBlobComponent();

	/** Makes a blob on Owner, on the floor at a place (the world), with so much of a liquid in it. Null if Owner is. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static USomaBlobComponent* Put(AActor* Owner, FVector On, const FSomaLiquid& InLiquid, float InLitres = 0.5f);

	/** Which liquid is in it: one of the plugin's, or Custom for the description in Liquid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (InvalidEnumValues = "ByThickness"))
	ESomaLiquidPreset Preset = ESomaLiquidPreset::Glue;

	/** The liquid, when Preset is Custom. Start from a preset (USomaLiquids::Preset) and change what is to differ. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaLiquid Liquid;

	/** A liquid saved as a file, picked from the list of them. While one is set here it is that one, whatever Preset and Liquid say. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaLiquidAsset> LiquidAsset;

	/** How much is in it (litres). Half a litre lies there 11 cm wide and 7 high, two litres 18 and 12. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.05", ClampMax = "4"))
	float Litres = 0.5f;

	/** How tight its skin is, against the weight of what is in it: 1, it lies there as a ball sunk in by a third, and shakes a little; 0.25, slack, as flat as a cushion; 4, as good as round. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.25", ClampMax = "4"))
	float Tight = 1.f;

	/**
	 * How far it gives before it bursts: how deep something can press into it, as a share of the way to its middle. 0.75, as it comes: it can be nudged, rolled over and dropped from a hand's breadth, and bursts under
	 * whoever treads on it and on whatever it is thrown at. 1: only Burst bursts it. (Lying there it has given by half of that already, a slack one by more: under 0.6 it hardly bears its own weight.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Gives = 0.75f;

	/** While it is whole it looks as Look says, and not as the liquid in it does: a skin of another colour, say. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bLookOfItsOwn = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (EditCondition = "bLookOfItsOwn"))
	FSomaLiquidLook Look;

	/** How near somebody comes, or a thing that moves, before it is liquid (cm from its side). For whoever is on the way there it is so much more as they go in a third of a second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "10"))
	float WakesWithin = 80.f;

	/** It is drawn as it lies there. Not: a game draws something in its place (GetMiddle, GetRadius, IsAwake). Once it is liquid it is drawn as that is, by the component it is in (USomaFluidComponent::bDraws). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bDraws = true;

	/** Into which loose liquid it goes. None: the world's (USomaFluidComponent::Of). Else that one: for liquid of its own (USomaFluidComponent::bByItself), such as of a coarser grain. */
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaFluidComponent> PoursInto;

	/** It has burst. (Told at its own next tick, so that whoever hears it may do anything; or at once, by Burst.) */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaBlobBurstSignature OnBurst;

	/** Throws it, whole, as a ball with its middle at a place, going so (cm/s) and turning so (radians a second, about its middle). One that has burst or lies somewhere else is made anew for it. False: it can't be (GetWhyNot). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool Throw(FVector From, FVector Velocity, FVector Spin = FVector::ZeroVector);

	/** It bursts, now and where it is. By: who did it, for the game's own use. Nothing if it is not whole. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Burst(AActor* By = nullptr);

	/** Puts a new one where it was put at first, or was moved to since by anybody but itself. If the old one is still whole it goes; if it has burst, what was in it stays where that is. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void PutBack();

	/** It has not burst. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsWhole() const { return Is == EIs::Lies || Is == EIs::Awake; }
	/** It has burst, and there is no new one yet. (Neither whole nor burst: its liquid was taken out of the world while it was whole, by USomaFluidComponent::Clear, say. PutBack.) */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool HasBurst() const { return Is == EIs::Burst; }
	/** It is whole, and liquid just now. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsAwake() const { return Is == EIs::Awake; }

	/** Its middle (the world), as the last steps of the liquid left it; once it has burst, where that was. How it goes (cm/s). And how far from its middle its side is, were it round (cm). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FVector GetMiddle() const;
	UFUNCTION(BlueprintPure, Category = "Soma")
	FVector GetGoing() const { return Is == EIs::Awake ? GoingIs : FVector::ZeroVector; }
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetRadius() const;

	/** The liquid in it as it is now: the preset's, the description's, or the file's. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	FSomaLiquid GetLiquid() const;

	/** Why it is not liquid though somebody is near, or was not thrown. Empty: nothing is wrong. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FString GetWhyNot() const { return WhyNot; }

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport) override;

private:
	enum class EIs : uint8
	{
		/** At rest, and a picture. */
		Lies,
		/** Whole, and liquid. */
		Awake,
		Burst,
		/** Its liquid was taken out of the world while it was whole (USomaFluidComponent::Clear). */
		Gone,
	};
	EIs Is = EIs::Lies;

	/** The loose liquid it goes into: the one it is told to, or the world's, made if there is none yet and it is wanted. */
	USomaFluidComponent* Into(bool bMake) const;
	/** The liquid in it as it is while it is whole: nothing about it sticks, clings or wets, and only its skin's pull holds it together. */
	FSomaLiquid InSkin(const FSomaLiquid& Of) const;
	/** The number of the plain liquid there. */
	int32 Tells(USomaFluidComponent& Fluid);
	/** Its shape at rest is what its numbers make it now; and what is drawn of it is that, or nothing. */
	void AsksShape();
	void Draws();
	/** Somebody is near, or something that moves, or liquid that does. */
	bool IsAnyNear();
	/** It is liquid from now on, a particle at each of these places, its middle there: held by a pull of its own. */
	bool Wakes(TConstArrayView<FVector> At, TConstArrayView<FVector> Goes, const FVector& Middle, const FVector& Going);
	bool WakesAsItLies();
	bool Says(const FString& Why);
	/** Before each frame's steps, while it is awake: whether it bursts, or may lie down. */
	void Follows(float Dt);
	void Settles(USomaFluidComponent& Fluid, float Dt);
	void Bursts(AActor* By, const FVector& At);
	/** What is in it goes out of the world; and nothing pulls on it any more, nor is it told from the rest. */
	void TakesOut();
	void LetsGo(USomaFluidComponent& Fluid);

	TSharedPtr<FSomaBlobShape, ESPMode::ThreadSafe> Shape;
	/** The one that is drawn, while the one it is to have has not come to rest yet. */
	TSharedPtr<FSomaBlobShape, ESPMode::ThreadSafe> Shown;
	UPROPERTY(Transient)
	TObjectPtr<USomaFluidSurfaceComponent> Picture;
	/** What it was when it was last drawn, and last told to a component; and which number that gave it for it. */
	UPROPERTY(Transient)
	FSomaLiquid Drawn;
	UPROPERTY(Transient)
	FSomaLiquid Told;
	bool bDressed = false;
	TWeakObjectPtr<USomaFluidComponent> ToldTo;
	int32 Plain = INDEX_NONE;

	/** Awake: in which component, by which number its liquid is told from the rest, which pull holds it, and what is heard there. How it goes; whether that is known yet; for how long it has been still; and when it woke (the world's time). */
	TWeakObjectPtr<USomaFluidComponent> In;
	int32 Number = INDEX_NONE;
	int32 Pull = INDEX_NONE;
	FDelegateHandle Hears;
	FVector MiddleIs = FVector::ZeroVector;
	FVector GoingIs = FVector::ZeroVector;
	bool bHeld = false;
	float StillFor = 0.f;
	double WokeAt = 0.0;

	/** Where it was put (as its parent has it); and whether it is itself that moves it just now. */
	FTransform Home = FTransform::Identity;
	bool bHomed = false;
	bool bMovesItself = false;
	/** When it looks about next, may try again to be liquid where it could not, and when somebody was near last (the world's time); and where each thing near it was then. */
	double LooksAt = 0.0;
	double TriesAt = 0.0;
	double NearAt = -1.e9;
	bool bLooked = false;
	TMap<TWeakObjectPtr<const UPrimitiveComponent>, FTransform> Things;
	/** At rest: the loose liquid there was when it last looked. */
	TWeakObjectPtr<const USomaFluidComponent> Loose;
	FString WhyNot;
	/** What is still to be told of its bursting. */
	bool bTells = false;
	TWeakObjectPtr<AActor> BurstBy;
	FVector BurstAt = FVector::ZeroVector;
};
