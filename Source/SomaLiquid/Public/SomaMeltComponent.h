#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "SomaLiquids.h"
#include "SomaMeltComponent.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;
class USceneCaptureComponent2D;
class USomaFluidComponent;
class USomaLiquidAsset;
class USomaMeltComponent;
class UTextureRenderTarget2D;
struct FSomaMeltPhotos;
struct FSomaMeltShape;
struct FSomaMeltStands;
struct FSomaMeltTone;

/** It begins to melt, is seen as liquid for the first time (and what it was is gone), has set hard again, or is what it was before. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSomaMeltSignature, USomaMeltComponent*, Melt);

/** What of a thing becomes liquid. */
UENUM(BlueprintType)
enum class ESomaMeltShape : uint8
{
	/** What its triangles enclose. For a chair, a door, a pillar. */
	Mesh,
	/** The box that it fits into, along its own axes. For a slab of a floor, and for whatever is a plain sheet without a thickness of its own (Thick). */
	Box,
};

/**
 * Experimental. Something solid that can melt: any mesh of a level, a slab of its floor, a door, a chair.
 *
 * Until it is told to (Melt) it is the thing that it was, with its own material and its own collision, and costs nothing. Then it is liquid: the shape that it had is filled with particles, the thing is taken out of
 * the picture as soon as its liquid is in it, and that looks as the thing did. Its own stone or wood runs from then on, drawn out and folded as the liquid goes: each point of the liquid's skin shows what was seen of
 * the thing where that point comes from. What has not moved from its place looks dry and hard as ever, whatever it is by then; what has gone looks wet. As it comes it is the plugin's melted cheese, which hangs in
 * strings. Told to (Harden), it sets where it has run to, and is stone again.
 *
 * To photograph the thing, to fill it and to make the skin of its liquid takes some milliseconds, and the liquid is there a frame or two after Melt. Something that is to be liquid from the very instant of a touch
 * (SoftensIn: 0) is told beforehand that it may come to that (StandBy): then all of it is done by then, a little in each frame, waits out of sight, and costs nothing more while it does.
 *
 * Put it on an actor whose mesh is to melt (the mesh that it hangs on, or the actor's first; or say which: Thing, SetThing). It knows nothing of who sets it off or what for (OnMelt, OnLiquid, OnHard tell), needs nothing but the
 * liquid's plugin, and may come and go at any time: taken out of the world, the thing is what it was.
 *
 * What to know of it. The liquid needs something to lie on: for a slab of a floor, a pit under it. While it is liquid it costs what as many particles do anywhere (Grain), and one that lies still next to nothing.
 * What the thing looks like is photographed as it becomes liquid, from above or from its six sides (bFromAbove): what none of them sees, such as the inside of a bowl from the side, is painted with what is nearest to it.
 * The photographs need a renderer; without one it melts all the same, and nobody sees it.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent))
class SOMALIQUID_API USomaMeltComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	USomaMeltComponent();

	/** Makes one on the actor of a mesh, for that mesh. Null if there is no mesh. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static USomaMeltComponent* PutOn(UPrimitiveComponent* InThing);

	/** What melts: a mesh of this actor or of another. None: the mesh that this hangs on; and if it hangs on none, the actor's first. From code: SetThing. */
	UPROPERTY(EditAnywhere, Category = "Soma", meta = (UseComponentPicker, AllowedClasses = "/Script/Engine.PrimitiveComponent"))
	FComponentReference Thing;

	/** Which mesh melts, whatever Thing says. Not while it is liquid. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void SetThing(UPrimitiveComponent* InThing);
	UFUNCTION(BlueprintPure, Category = "Soma")
	UPrimitiveComponent* GetThing() const;

	/** What of it becomes liquid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	ESomaMeltShape Shape = ESomaMeltShape::Mesh;

	/** For a Box: how thick what melts is, from the thing's upper side down (cm). 0: as thick as the thing is. For a plain sheet such as a piece of a floor it has to be said. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", EditCondition = "Shape == ESomaMeltShape::Box"))
	float Thick = 0.f;

	/** For a Box: how much further than the thing it goes to every side (cm), and how much lower than its upper side it ends. For a slab in a floor: its edge is then under what is round it, and isn't seen. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", EditCondition = "Shape == ESomaMeltShape::Box"))
	float Under = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (EditCondition = "Shape == ESomaMeltShape::Box"))
	float Lower = 0.f;

	/** Which liquid it melts into: one of the plugin's, or Custom for the description in Liquid. How it moves, that is: it looks as the thing did. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (InvalidEnumValues = "ByThickness"))
	ESomaLiquidPreset Preset = ESomaLiquidPreset::Cheese;

	/** The liquid, when Preset is Custom. Start from a preset (USomaLiquids::Preset) and change what is to differ. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaLiquid Liquid;

	/** A liquid saved as a file, picked from the list of them. While one is set here it is that one, whatever Preset and Liquid say. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaLiquidAsset> LiquidAsset;

	/** What stays of it on a body is as sticky as its liquid is (FSomaLiquidBehaviour::Sticks). Off: it only weighs and shows there. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bSticky = false;

	/** It looks as its liquid does from the first, and not as the thing did: a door that turns into honey. Nothing is photographed then. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bLooksOfLiquid = false;

	/**
	 * How far apart its particles lie (cm), about: a little more or less, so that a whole number of them goes into a slab's thickness. Half as much is eight times as many. A slab of 1.5 m by 1.5 m that is 9 cm thick
	 * has 8,000 of 3 cm, a chair some 4,000 of 2 cm. No string of it is thinner than two of them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.4", ClampMax = "6"))
	float Grain = 2.5f;

	/** No more particles than this: a thing that would take more is made of larger ones. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "100", ClampMax = "100000"))
	int32 MostParticles = 10000;

	/** How long it takes from as stiff as cold wax to as thick as its liquid is, once it is told to melt (s). 0: it is liquid at once (see StandBy). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float SoftensIn = 1.f;

	/**
	 * It melts on from one place (MeltFrom), so fast (cm/s): what of it has not melted yet is as solid as it was, and stays where it was. For what is tall: a door that melts all at once has fallen in on itself after half a
	 * second, and one that melts on opens from where it was touched, and its upper part comes down in strings. What melts of it is as thick as its liquid there and then, whatever SoftensIn says. 0: all of it melts at once.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Spreads = 0.f;

	/**
	 * What its liquid lies in is there already, a pit or a tub: for so long it is left to come to rest in that (s), out of sight, while it is made ready (StandBy), so that nothing of it moves in the moment in which it melts. 0:
	 * it stands just as the thing does until then.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Settles = 0.f;

	/**
	 * How readily it freezes while it is liquid, once cold reaches it (USomaFluidComponent::Freezes): it is solid there for a while, with frost on it, and bears whoever steps on it (USomaFluidFootingComponent). 0: no cold does
	 * anything to it. As the thing that it was, and set hard, it never does.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Freezes = 1.f;

	/** What it has melted to is there to stay: a level's budget of loose liquid (USomaFluidBudgetComponent) neither counts it nor has it dry up. Off: it is loose liquid like any other, and goes after a while where there is such a budget. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bStays = true;

	/** The thing's collision is gone as it begins to melt, or once most of it has (Spreads), and nobody stands on it or is stopped by it any more. Off: whoever sets it off sees to that. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bGivesWay = true;

	/** What else its liquid isn't stopped by, besides the thing itself (as solid as ever to everything else): what bears others in the thing's place, or lies round it and leaves it no room. */
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Soma")
	TArray<TObjectPtr<UPrimitiveComponent>> Passes;

	/**
	 * How rough it looks solid, and molten (0, a mirror, to 1); how much darker it is molten (1: no darker); and how much of its relief, joints and chips, is still seen on it then. (Molten at a roughness of 0.3 dark stone shows a lamp behind it
	 * as a blaze some ten times as bright as at 0.6: gold leaf on a floor of a torch-lit hall, and no wet stone.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0", ClampMax = "1"))
	float Rough = 0.85f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0", ClampMax = "1"))
	float RoughMolten = 0.6f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0", ClampMax = "2"))
	float DarkMolten = 0.9f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0", ClampMax = "1"))
	float ReliefMolten = 0.45f;

	/**
	 * How light what has come out of it is at the least, molten (0 to 1): what hangs on the legs of whoever wades in it, what splashes out of it, and the coat that it leaves on them. Dark stone is seen by the light that falls on a floor from above;
	 * on somebody's legs it is seen from the side, and in a dark place it would be black there, with nothing to tell its shape by. 0: as dark as the thing is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0", ClampMax = "1"))
	float LightMolten = 0.2f;

	/** What colour it is taken to be all over until its photographs tell (GetTone), some ten pictures after they were taken: what splashes out of it by then is of that. Grey stone as it comes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look")
	FLinearColor Likely = FLinearColor(0.115f, 0.108f, 0.098f);

	/**
	 * What its liquid is drawn in, where it looks as the thing did: a material of a game's own in place of the plugin's (M_SomaLiquidMelted, ESomaLiquidSurface::Melted). It is told all that that one is, by the same names: the
	 * photographs, where the thing stood, how far it has melted and the numbers above. So a copy of that is what to begin with. None: the plugin's. Read as the thing is photographed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look")
	TObjectPtr<UMaterialInterface> Material;

	/** Molten it leaves a coat on the skin of whoever has been in it, as other liquids do: of the colour that the thing has all over, on the average. Off: nothing stays on anybody. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look")
	bool bLeavesFilm = true;

	/** How deep the joints and hollows are at the most that its material draws under the mesh's own surface (cm), as many a stone's does (parallax occlusion mapping). 0: it draws none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0", ClampMax = "20"))
	float JointsDeep = 5.f;

	/** It is photographed from above alone: enough for a floor, at a sixth of the price. Off: from its six sides. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look")
	bool bFromAbove = false;

	/** How many points of the photographs go to a centimetre, at the most, and how many to the whole length of one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0.5", ClampMax = "32"))
	float PointsACm = 8.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "64", ClampMax = "4096"))
	int32 MostPoints = 1024;

	/**
	 * What is photographed along with it, so that its pattern goes on past its own edge: the floor round a slab of it. And how far past (cm). From above (bFromAbove) that lies over it: what of its liquid is under it isn't seen,
	 * through its joints neither.
	 */
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Soma|Look")
	TArray<TObjectPtr<UPrimitiveComponent>> Neighbours;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Look", meta = (ClampMin = "0"))
	float Around = 2.f;

	/** It begins to melt (Melt). */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaMeltSignature OnMelt;
	/** It is seen as liquid for the first time, and the thing is gone. */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaMeltSignature OnLiquid;
	/** It has set hard again (Harden). */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaMeltSignature OnHard;

	/**
	 * It may be told to melt soon: all that takes time of that is done from now on, a little in each frame, and then its liquid waits out of sight, in the thing's shape and with its look (IsStandingBy). The thing is as it
	 * was. It takes some ten frames, and longer where what the thing is drawn with isn't loaded yet. True if it stands by, or is on its way there; false if there is nothing that could melt (GetWhyNot), or it has melted
	 * already. PutBack undoes it. (Told to melt before it is ready, it does what is left at once. If the thing goes from its place meanwhile, all of it is done once more as it melts.)
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool StandBy();

	/** It melts. False if it is melting already (and not about to set: Harden), or there is nothing that could melt (GetWhyNot). One that melts on (Spreads) does so from its middle. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool Melt();
	/** The same, for one that melts on (Spreads): from that place of it that is nearest to At (the world). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool MeltFrom(FVector At);

	/** It sets hard where it has run to, within so many seconds, and is stone or wood again to look at. Until it is told to melt again, or put back. By itself it bears nobody then and lets other liquid through: for that it takes a USomaFluidFootingComponent. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Harden(float Within = 0.5f);

	/** While it is liquid or has set: that of it goes which Which picks, by where it is (the world). For what had run up somebody who isn't there any more, and would stand there in their shape. What is left is drawn anew, and costs nothing after that. How many particles went. C++ only. */
	int32 ClearWhere(TFunctionRef<bool(const FVector& At)> Which);

	/**
	 * Once it has set (OnHard): that of it which Which picks is liquid yet for so long (s), and runs off. For what somebody has on their hands whom the rest of it holds, and for drops in the air: set where it was, it would hang there.
	 * What has come to lie elsewhere by then sets as it lies, and what Which still picks goes. Harden ends that at once. C++ only.
	 */
	void LeaveLiquid(TFunction<bool(const FVector& At)> Which, float For);

	/**
	 * That of it which Which picks, by where it is (the world), doesn't set with the rest (Harden), and is liquid again if it has: a hole that stays open in it, for a body or a thing that is in there. Until it is told none (null: then that sets as it lies), melts all over again or is put back. For as long as
	 * it flows there all of its liquid is worked out, what has set as well (LetLie). C++ only.
	 */
	void StayLiquid(TFunction<bool(const FVector& At)> Which);

	/**
	 * Once it has set: what stays liquid (StayLiquid) flows no further. It is drawn as it lies then and no longer worked out, so all of it costs what one that has set all over does: next to nothing. Nothing stirs it, whoever moves in there, and it bears nobody either
	 * (USomaFluidFootingComponent). Until StayLiquid is told of a place again. What of it is in the air or on somebody just then would hang there: take that away first (ClearWhere). C++ only.
	 */
	void LetLie();

	/** It is the thing again that it was, where that was, and its liquid is gone. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void PutBack();

	/** Works out now, beside the game, what it will be made of, so that nothing is waited for when it melts. By itself it does so as play begins; call it if the thing or a number of the shape was changed since. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Prepare();

	/** It is the thing yet, and all is made ready for it to melt (StandBy). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsStandingBy() const { return Is == EIs::Ready; }
	/** It has begun to melt and has not set yet. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsMolten() const { return Is == EIs::Molten; }
	/** It was liquid and has set hard. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsHard() const { return Is == EIs::Hard; }
	/** How far it has softened: 0, as stiff as wax, to 1, as thick as its liquid. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetSoftness() const { return Soft; }
	/** How much of it has melted (0 to 1): all of it as soon as it is told to, but for one that melts on (Spreads). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetMelted() const;

	/** How far its liquid has gone from where it was as it melted (cm): on the average, and what of it went farthest. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetGone(float& OutMost) const;

	/** The loose liquid that it is, once it is: one of its own (USomaFluidComponent::bByItself); and which liquid in that. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	USomaFluidComponent* GetFluid() const { return Fluid; }
	UFUNCTION(BlueprintPure, Category = "Soma")
	int32 GetNumber() const { return Number; }

	/**
	 * What its liquid is drawn in: the thing's own look, out of the photographs. For something that is to look as it does, such as the bed that it lies on where it draws aside: with where in the thing each point was
	 * (from the middle of its box, along the world's axes as it became liquid, cm) in its second and third texture coordinates, two and one. None while it is the thing itself, or with bLooksOfLiquid.
	 */
	UFUNCTION(BlueprintPure, Category = "Soma")
	UMaterialInstanceDynamic* GetPaint() const { return Paint; }

	/** What colour the thing is all over, on the average, without any light on it: for dust or drops of it. False until its photographs tell (IsStandingBy, OnLiquid, or a few frames after that), and with bLooksOfLiquid. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool GetTone(FLinearColor& OutTone) const;

	/** The liquid that it melts into, as it is now: the preset's, the description's, or the file's. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	FSomaLiquid GetLiquid() const;

	/** Why it did not melt when it was told to. Empty: nothing is wrong. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FString GetWhyNot() const { return WhyNot; }

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	enum class EIs : uint8
	{
		/** The thing itself. */
		Whole,
		/** The thing itself, and its liquid is being made. */
		Readying,
		/** The thing itself, and its liquid waits out of sight. */
		Ready,
		/** Liquid, or about to be drawn as that. */
		Molten,
		/** Set where it has run to. */
		Hard,
	};
	EIs Is = EIs::Whole;

	bool Says(const FString& Why);
	/** The box of the thing along its own axes, its middle and its turn in the world; and of that what becomes liquid. */
	bool Measures(FTransform& OutWhere, FVector3f& OutHalf) const;
	/** Whether one that is half so large has no thickness, and hasn't been given one. */
	bool IsSheet(const FVector3f& Half) const;
	/** Whether there is something that can melt, and what it is before it does. */
	bool Begins();
	/** What its liquid is drawn in: Material, or the plugin's own for that. */
	UMaterialInterface* DrawnIn() const;
	/** Its look: what is to be photographed is laid out, the next so many photographs are taken, and once all of them are, what its liquid is drawn in is made of them. True once there is nothing left to do of that. */
	bool Photographs(int32 Many);
	/** The thing's shape is filled with liquid, as stiff as can be. */
	bool Fills();
	/** One frame's share of getting ready. */
	void Readies(float Dt);
	/** Whatever is left of getting ready, now. */
	bool ReadiesNow();
	/** Before each frame's steps: how thick it is by now. */
	void Follows(float Dt);
	/** What its material is to know: how far it has melted. */
	void Paints();
	/** Once it is known what colour the thing is all over, that is the colour of what its liquid leaves on skin. */
	void Tones();
	/** Has a look be that of a thing which is of such a colour all over, molten. */
	void Colours(FSomaLiquidLook& Look, const FLinearColor& All) const;
	/** Melts it: all at once, or from the place nearest to that. */
	bool Melts(const FVector* From);
	/** It melts on from there, for one frame. */
	void MeltsOn(double Dt);
	/** Nothing is stopped by the thing any more, and nobody stands on it. */
	void GivesWay();
	/** The thing goes out of the picture, for its liquid is in it. */
	void Swaps();
	void LetsGo();
	/** What it was photographed with goes: a camera with a state of its own holds on to much of what it drew. */
	void DropCamera();
	/** What was liquid yet when the rest had set (LeaveLiquid) sets as well, or goes. */
	void SetsLoose();
	/** It has set, and what of it is liquid all the same is as thick as its liquid is, and no longer as what was about to set. */
	void ThinsAgain();
	/** All of it sets but for the hole in it (StayLiquid). */
	void SetsButHole();

	TSharedPtr<FSomaMeltShape, ESPMode::ThreadSafe> Made;
	UPROPERTY(Transient)
	TObjectPtr<UPrimitiveComponent> Given;

	/** The liquid of its own; which one in it; what is heard there; what it is drawn in, and the photographs. */
	UPROPERTY(Transient)
	TObjectPtr<USomaFluidComponent> Fluid;
	int32 Number = INDEX_NONE;
	FDelegateHandle Hears;
	/** Its liquid has told of its steps since this last ticked: not while all of it is put away. */
	bool bFollowed = false;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Paint;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> PhotoColour;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> PhotoRelief;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> PhotoDeep;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> PhotoRest;
	/** The photographs while they are taken, and what is needed for that alone. */
	TSharedPtr<FSomaMeltPhotos> Photos;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextureRenderTarget2D>> PhotoSides;
	/** How much higher its pattern is seen than the thing lies, on its way from the graphics chip; and that (cm), as it was when its liquid came to be seen. */
	TSharedPtr<FSomaMeltStands, ESPMode::ThreadSafe> Stands;
	float High = 0.f;
	/** What colour the thing is all over, on its way from there as well; and whether its liquid has been told. */
	TSharedPtr<FSomaMeltTone, ESPMode::ThreadSafe> Tone;
	bool bToned = false;
	/** For how long what the thing is drawn with has been waited for (s). */
	float Waited = 0.f;
	/** The materials that it will need as it melts: kept, for they are to be there by then. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> Needs;
	UPROPERTY(Transient)
	TObjectPtr<USceneCaptureComponent2D> Camera;

	/** Which mesh it was that melted, and what that was like before: where; seen, and solid in which way, as either was taken from it. Whether its liquid has taken its place in the picture yet, and whether it has given way (bGivesWay). */
	TWeakObjectPtr<UPrimitiveComponent> Was;
	FTransform WasAt;
	/** Its box then: the middle and the turn of that, and half its size. */
	FTransform WasBox;
	FVector3f WasHalf = FVector3f::ZeroVector;
	bool bWasSeen = true;
	TEnumAsByte<ECollisionEnabled::Type> WasSolid = ECollisionEnabled::QueryAndPhysics;
	bool bSwapped = false;
	bool bGaveWay = false;

	/** Its liquid as it will be; for how long it has been that; how soft it is by now; how fast it hardens, and how hard it has set. */
	FSomaLiquid Will;
	float Since = 0.f;
	float Soft = 0.f;
	float Hardens = 0.f;
	float Hard = 0.f;
	float Told = -1.f;
	/** For how long it has been let come to rest (s), and how many frames ago that was done. Whether it is still kept out of the picture, though it melts. */
	float Settled = 0.f;
	int32 Rests = 0;
	bool bKeptBack = false;
	/** What of it is liquid yet though the rest has set, by where it is, and for how much longer (s). */
	TFunction<bool(const FVector& At)> Stays;
	float StaysFor = 0.f;
	/** What of it doesn't set at all (StayLiquid), and whether that flows no further (LetLie). */
	TFunction<bool(const FVector& At)> Hole;
	bool bHoleLies = false;
	/** One that melts on: from where, how far it has come and how far that has it for sure (cm); how many particles have not melted yet, of how many; and how far the farthest of them is (cm). */
	FVector Begun = FVector::ZeroVector;
	double Reached = 0.0;
	double Surely = 0.0;
	double Farthest = 0.0;
	int32 Left = 0;
	int32 Of = 0;
	/** Whether what of its liquid lies still may be put away, once it is seen (USomaFluidComponent). */
	bool bRestsUnseen = true;
	bool bRestsSeen = true;
	FString WhyNot;
};
