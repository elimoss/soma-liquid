#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "SomaCold.h"
#include "SomaLiquids.h"
#include "SomaSpoutComponent.generated.h"

class UMaterialInterface;
class USomaFluidComponent;
class USomaLiquidAsset;
class USomaLiquidOutlineComponent;

/**
 * Experimental. Something liquid pours from: a round stream, or a sheet (Width). The liquid leaves it along the
 * component's own x, so much a second, and from there it is the world's loose liquid (USomaFluidComponent): it
 * falls, strikes whatever is under it, spatters, runs and gathers by itself. Nothing of the stream is laid out
 * beforehand, and what stands in its way changes it.
 *
 * A stream as thick as a finger is 40 cm3 a second at 50 cm/s; a sheet 60 cm wide and a few millimetres thick,
 * 1500 at 100. What falls gets faster, and as much thinner: a stream that is to be seen for half a metre and more
 * wants 150 and up, for thinner than a particle it is single drops. What is poured counts toward the most the world's loose liquid may be (its MostParticles): give
 * the liquid somewhere to go (a pool under it takes it back), or it lies where it lands until room is needed.
 *
 * Its mouth freezes when cold reaches it (USomaColds::Chill): less and less comes out, and with a liquid that gets solid nothing at all, until it has thawed. What was on its way hangs from it.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Liquid Spout"))
class SOMALIQUID_API USomaSpoutComponent : public USceneComponent, public ISomaChills
{
	GENERATED_BODY()

public:
	USomaSpoutComponent();

	/** Makes a spout on Owner at a place, pouring toward another. Null if Owner is. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static USomaSpoutComponent* Stand(AActor* Owner, FVector At, FVector Toward, float InFlow, float InSpeed, float InWidth = 0.f, float InThick = 0.f, UMaterialInterface* InMaterial = nullptr);

	/** Makes a spout on Owner at a place, pouring a liquid toward another place. Null if Owner is. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static USomaSpoutComponent* StandOf(AActor* Owner, FVector At, FVector Toward, float InFlow, float InSpeed, const FSomaLiquid& InLiquid, float InWidth = 0.f);

	/**
	 * Which liquid it pours: one of the plugin's (Water, Pearl, Oil, Syrup, Honey, Glue, Iridescent, Slime, Cheese, Alabaster, Quicksilver: how it moves
	 * and how it looks, both), Custom for the description in Liquid, or ByThickness for a liquid as thick as Thick says, drawn
	 * in the materials set here (as a spout was before liquids had descriptions), and with no Material set, as clear as water.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	ESomaLiquidPreset Preset = ESomaLiquidPreset::ByThickness;

	/**
	 * The liquid, when Preset is Custom: every number of how it moves and how it looks. Start from a preset
	 * (USomaLiquids::Preset) and change what is to differ. Numbers changed here while the game runs change all the
	 * liquid of its name that is out already.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaLiquid Liquid;

	/** Experimental. A liquid saved as a file, picked from the list of them. While one is set here the spout pours that one, whatever Preset and Liquid say. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaLiquidAsset> LiquidAsset;

	/**
	 * Experimental. A second liquid, and how much of the way to it what the spout pours now is (0: none, the one above;
	 * 1: this one): how it moves and how it looks both lie between the two (USomaLiquids::Between). Change the part while
	 * it pours, and what leaves it changes, bit by bit, while what is out already stays what it was. The second liquid
	 * wants a name of its own. With USomaFluidComponent::bDrawnAsOne there is no edge between the bits. Not with ByThickness.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaLiquid Into;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float PartInto = 0.f;

	/** With Preset ByThickness, how thick the liquid is: 0, like water; 1, like thick honey. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Thick = 0.f;

	/** How much it pours (cm3 a second). As it comes, at the Speed it comes with: a stream two centimetres thick that is whole for a metre of its fall. (40 are as thick as a finger, and single drops after a hand's breadth.) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "20000"))
	float Flow = 150.f;

	/** How fast the liquid leaves it (cm/s), along the component's own x. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "1500"))
	float Speed = 50.f;

	/** 0: a round stream. Else a sheet this wide (cm), along the component's own y. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1000"))
	float Width = 0.f;

	/**
	 * How unsteady what leaves it is, against what a stream of its size, pace and liquid is in fact (1). Thin liquid
	 * that leaves a mouth fast is turbulent: its pace and its way waver by a few hundredths, so the stream ripples
	 * and snakes a little as it flies, and where it lands moves about. Slow or thick liquid leaves as steady as
	 * glass whatever this is. 0: perfectly steady, every bit of liquid on the same path.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "4"))
	float Wavers = 1.f;

	/** It is pouring. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bPours = true;

	/**
	 * What the liquid is drawn with: a material of the game's own. None means the plugin's material with the
	 * liquid's look; with ByThickness, that of water.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> Material;

	/**
	 * What its liquid leaves on the skin of a body it has lain on, and on a head that is a mesh of its own
	 * (USomaFluidComponent::SetLiquidFilm): materials of the game's own. With a preset or a description, none
	 * means the plugin's with the liquid's look (and bLeavesFilm off in the description, nothing); with
	 * ByThickness and a Material, nothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> WetMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> WetOverMaterial;

	/**
	 * Experimental. Into which loose liquid it pours. None: the world's (USomaFluidComponent::Of), whose particles are as fine as whatever else is in it wants them. Else that one: for something
	 * that has loose liquid of its own (USomaFluidComponent::bByItself), of a coarser grain than the world's, such as a jet of so many litres that the world's would have no room for them.
	 * Two litres are 9,000 particles of 0.6 cm, and 1,200 of 1.2 cm.
	 */
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaFluidComponent> PoursInto;

	/** How much it has poured in all (cm3), and how much of that there was no room for. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetPoured() const { return Poured; }

	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetSpilt() const { return Spilt; }

	/** Experimental. How far its mouth is frozen: 0, not at all; 1, as cold as can be, and shut if its liquid gets solid. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetFrozen() const { return Frozen; }

	/** Experimental. Cold reaches it: USomaColds tells it by itself. */
	virtual bool Chill_Implementation(const FSomaCold& Cold) override;

	/** The liquid it pours as it is now: the preset's, the description's, or what its thickness makes it; with the materials set here in place of the look's; and as much of the way to Into as PartInto says. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	FSomaLiquid GetLiquid() const;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	/** When the next of its liquid leaves the mouth, on the liquid's own clock (s), and how many particles it has let out. */
	double LeavesAt = 0.0;
	/** Whether it poured in the last frame, or has been waiting since with what it had poured, which is put away (USomaFluidComponent::bRestsUnseen). And how it poured then: which liquid, how much, how fast; and how long after the liquid's time the next of it was to leave. */
	bool bRuns = false;
	int32 RanNumber = INDEX_NONE;
	float RanFlow = 0.f;
	float RanSpeed = 0.f;
	double RanAhead = 0.0;
	void Stops();
	/** How far its mouth is frozen, for how much longer it stays so, and how long it takes to thaw (s). */
	float Frozen = 0.f;
	float StaysFrozen = 0.f;
	float ThawsIn = 1.f;
	int32 LetOut = 0;
	/** Where a round stream's files of particles run through the mouth, the one half of them and the other (whose particles lie beside the gaps of the first's), in parts of how far apart they lie (Beside, cm); for how many that was worked out; and how many times it has let some out. */
	TArray<FVector2D> Lies[2];
	double Beside = 1.0;
	double PackedFor = 0.0;
	int32 Layer = 0;
	void Packs(double Section, double Spaced);
	float Poured = 0.f;
	float Spilt = 0.f;

	/**
	 * How its pace and its way are off just now (along it, across it and over it; each about 1 in size): what the
	 * liquid that leaves within a dozen widths of stream shares, and what all that leaves within a third of a second
	 * does. And where its chance comes from: the same every time for a spout of the same name.
	 */
	FVector WaverQuick = FVector::ZeroVector;
	FVector WaverSlow = FVector::ZeroVector;
	FRandomStream Chance;
	bool bChance = false;
	bool bSaidThin = false;

	/** The liquid it last told the world's loose liquid of, which that was, and the number it got for it. */
	UPROPERTY(Transient)
	FSomaLiquid Told;

	TWeakObjectPtr<USomaFluidComponent> ToldTo;
	int32 ToldNumber = INDEX_NONE;

	/** The same of the liquid it goes over into. */
	UPROPERTY(Transient)
	FSomaLiquid ToldInto;
	int32 ToldIntoNumber = INDEX_NONE;

	/** Its own liquid, whatever it goes over into. */
	FSomaLiquid Mine() const;
	/** Preset; Custom while the liquid is a file's, or no more than a thickness, with no material to draw it in. */
	ESomaLiquidPreset Which() const;

#if WITH_EDITORONLY_DATA
	/** What it shows of itself while the world is edited, and nothing plays: its mouth and its way. */
	UPROPERTY(Transient)
	TObjectPtr<USomaLiquidOutlineComponent> Outline;
#endif
};
