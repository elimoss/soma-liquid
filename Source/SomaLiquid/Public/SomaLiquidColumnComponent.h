#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "SomaLiquids.h"
#include "SomaLiquidColumnComponent.generated.h"

class AActor;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USomaFluidComponent;
class USomaLiquidAsset;
class USomaLiquidColumnComponent;
class USomaLiquidOutlineComponent;
class USomaPlainMeshComponent;
struct FSomaColumnState;

/** A body, or a thing that physics moves, has come into a column of liquid (USomaLiquidColumnComponent::OnTouched). */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaColumnTouch
{
	GENERATED_BODY()

	/** Whose body it is, or whose thing, and the bone that carries the part of it that is in the liquid (no name: it has no bones). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TObjectPtr<AActor> Who = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FName Bone;

	/** Where in the middle of the liquid (the world), how far that is from the beginning of the path (cm), and the velocity of that part of the body (cm/s, the world). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector At = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Along = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector Going = FVector::ZeroVector;

	/** The velocity of the liquid there as they met (cm/s, the world). Flowing - Going is how the liquid strikes the body. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector Flowing = FVector::ZeroVector;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSomaColumnTouched, USomaLiquidColumnComponent*, Column, const FSomaColumnTouch&, Touch);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSomaColumnChanged, USomaLiquidColumnComponent*, Column);

/**
 * Experimental. A column of liquid whose gravity points to its own axis from all sides, in place of down. The axis is a path through any points: straight at any angle, bent, closed to a ring, or the spline of its actor. The liquid runs along the path.
 *
 * - A body or a physics object that goes through it parts it. What the body displaces flies off as real drops (USomaFluidComponent), which the column's gravity curves back into it as long as they are within Reach; the rest falls.
 *   The gap closes at the speed that the equations of the flow give, the axis swings, and rings run along the column.
 * - LetGo switches its gravity off, from a place on it toward both ends: the column falls apart into drops, which the world's gravity takes. FallDown switches it off everywhere in the same moment: the column falls and breaks up on the way,
 *   as a falling stream does (FallDownFrom: beginning at one place). Fill lets it run in again from the beginning of the path.
 * - OnTouched says who came into it. bLetsGoWhenTouched makes a trigger line of it, bParts off a decoration that nothing disturbs.
 * - The path may move at any time: call SetPoints every frame, or move the component or what it is attached to. The liquid has its own inertia. It stays behind and is pulled after its axis, so a column that is swung trails like a whip,
 *   swings past where its axis stops, and loses drops where its gravity can't hold it. Pulls says how close it follows: well above the axis' own acceleration, or the column falls apart (1500 to 2500 for a pendulum of 3 m).
 *
 * The flow is one-dimensional along the path (shallow water equations for a round cross-section, with bending and Fourier modes of the cross-section on top), so a column costs next to nothing while nobody disturbs it, and about 0.1 ms while somebody does.
 * Meant for radii of 1 to some 10 cm. All columns of a world whose drops have the same size share one component for these.
 *
 * It is solid to nobody and moves nobody. The scale of the component is not read. Ticks last in the frame, after the poses of all bodies are final. A move of the component with ETeleportType::TeleportPhysics, or one of over 80 cm in a frame,
 * takes the liquid along at once.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Liquid Column"))
class SOMALIQUID_API USomaLiquidColumnComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	USomaLiquidColumnComponent();

	/** The points that its axis goes through, in the space of the component (cm). Two or more. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (MakeEditWidget))
	TArray<FVector> Points = { FVector::ZeroVector, FVector(300.0, 0.0, 0.0) };

	/** The axis is a spline of the same actor in place of Points: the first spline component, or the one that carries the component tag SplineTag. After a change of the spline during play, call SetPoints or Relay. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path")
	bool bAlongSpline = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (EditCondition = "bAlongSpline"))
	FName SplineTag;

	/** The last point is joined to the first: a ring. Its liquid runs round for ever. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path")
	bool bRing = false;

	/** A smooth curve goes through the points. Off: straight lines with corners. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path")
	bool bSmooth = true;

	/**
	 * The first point, or the last one, lies in the open: the column is rounded off there, as a tube that hangs from a ceiling is at its lower end. With such an end the liquid stands in the column (Runs moves only its unrest).
	 * Off: that end comes out of a wall, a floor or a thing. Not on a ring.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (EditCondition = "!bRing"))
	bool bOpenStart = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (EditCondition = "!bRing"))
	bool bOpenEnd = false;
	/**
	 * What an end comes out of (one that isn't open) takes the liquid along as it moves, so the column stays on it, and the liquid stays behind its axis only further along. For a column between two things that move: drawn between a hand and a bowl, say.
	 * Off: the liquid is pulled after its axis there as anywhere (Pulls), and comes off an end that moves faster than that. Not on a ring.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (ScriptName = "FastAtEnds", EditCondition = "!bRing"))
	bool bFastAtEnds = false;

	/** Radius of the column at rest (cm); and, if there are any, one radius for each of the points in place of that. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (ClampMin = "0.5", ClampMax = "30"))
	float Radius = 2.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path")
	TArray<float> Radii;

	/** By how much of its radius the column widens at both ends, and over what length (cm): for ends that come out of a wall or a floor. Not on a ring, nor at an end in the open. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (ClampMin = "0", ClampMax = "4"))
	float Flares = 0.7f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Path", meta = (ClampMin = "0"))
	float FlaresOver = 8.f;

	/** Which liquid: one of the plugin's, or Custom for the description in Liquid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (InvalidEnumValues = "ByThickness"))
	ESomaLiquidPreset Preset = ESomaLiquidPreset::Water;

	/** The description of the liquid, read when Preset is Custom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (EditCondition = "Preset == ESomaLiquidPreset::Custom"))
	FSomaLiquid Liquid;

	/** The liquid from an asset: with one, neither Preset nor Liquid is read. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	TObjectPtr<USomaLiquidAsset> LiquidAsset;

	/** Material of the column. None: the plugin's own for running liquid, in the look of the liquid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	TObjectPtr<UMaterialInterface> Material;

	/**
	 * Light that the liquid gives off by itself, its drops too: colour times strength (cd/m2) where the liquid is deep, and the depth of liquid over which it comes to two thirds of that (cm). For dark rooms, in which nobody sees clear water. Black: none.
	 * It lights nothing else. With the plugin's own material only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FLinearColor Glow = FLinearColor(0.f, 0.f, 0.f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0.1"))
	float GlowDeep = 2.f;

	/**
	 * The column has a second look, which it can take on during play: TakesSecondLook has that run along it from any place. SecondLook: the look; SecondGlow and SecondGlowDeep: its light, as Glow and GlowDeep. SecondLookOver: the length of column over which one look goes over into the other (cm).
	 * It is still the same liquid: its flow stays as it is, and its drops have the first look. Set before the column is seen: both looks are in one material (ESomaLiquidSurface::ColumnTwoLooks), which is made once.
	 * A Material of the game's own reads the red of the vertex colour: 1 in the first look, 0 in the second.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look")
	bool bSecondLook = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (EditCondition = "bSecondLook"))
	FSomaLiquidLook SecondLook;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (EditCondition = "bSecondLook"))
	FLinearColor SecondGlow = FLinearColor(0.f, 0.f, 0.f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (ClampMin = "0.1", EditCondition = "bSecondLook"))
	float SecondGlowDeep = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (ClampMin = "0", EditCondition = "bSecondLook"))
	float SecondLookOver = 15.f;

	/** Gravity toward the axis (cm/s2; the world's is 980). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "10", ClampMax = "4000"))
	float Pulls = 600.f;

	/** Speed of the liquid along the path (cm/s). Less than 0: from the end to the beginning. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "-400", ClampMax = "400"))
	float Runs = 90.f;

	/** How uneven the column is while nobody disturbs it: bulges and a sway that run along with the liquid (1: as a stream from a hose; 0: a smooth glassy rod); and how near a player's eyes have to be for that to be worked out (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "0", ClampMax = "3"))
	float Ruffles = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "0"))
	float RufflesFor = 1800.f;

	/** How steep the short waves on its surface are (1: as on a brook; 0: a smooth surface), and how much foam it has where it is stirred (0: none). The thicker the liquid, the less of both: honey has none. Only drawn, and read as the column is made. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "3"))
	float Ripples = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "4"))
	float Foams = 1.f;

	/** Bodies and physics objects part the column. Off: nothing is looked for, and nothing touches it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch")
	bool bParts = true;

	/** The column lets go by itself where somebody touches it (LetGo), as a trigger line does. It stays gone until Fill. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (EditCondition = "bParts"))
	bool bLetsGoWhenTouched = false;

	/** Whoever touched it is told of again (OnTouched) once they have been out of it for so long (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (ClampMin = "0", EditCondition = "bParts"))
	float TouchesAgainIn = 0.5f;

	/**
	 * A column of a liquid that rinses (FSomaLiquidBehaviour::bRinses: water and what is as thin) washes the body that parts it: glue, honey and any other liquid come off the skin where the column runs round the body, and below that,
	 * as the water runs down from there at 150 cm/s. That skin is wet afterwards. Off, or with a liquid that doesn't rinse: a body leaves the column as it came in. For a game's own things on a body there is USomaLiquids::OnBodyWashed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (EditCondition = "bParts"))
	bool bWashes = true;
	/** How fast that goes (1/s). With 12, nine tenths of a liquid are off 0.2 s after the water has come to a place. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (ClampMin = "0", EditCondition = "bParts && bWashes"))
	float WashesBy = 12.f;
	/**
	 * How long the water on a body goes on running down it after the body has left the column (s), for a column that is 10 cm thick or more. The time is shorter for a thinner column, and 0 for one of 5 cm and less, which has too little water.
	 * A body that walks through a column 10 cm thick is in it for some 0.2 s, in which the water comes 30 cm down. In one second more it comes from the chest down to the feet. 0: the wash ends as the body leaves the column.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (ClampMin = "0", EditCondition = "bParts && bWashes"))
	float RunsOnFor = 1.f;

	/** It is full when play begins. Off: it waits for Fill. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow")
	bool bFull = true;

	/** How fast LetGo runs along the column to both sides, and how fast liquid runs in with Fill (cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "50"))
	float LetsGoAt = 1300.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "50", ClampMax = "1000"))
	float FillsAt = 320.f;
	/** Fill runs in from both ends at once and meets in the middle: for a column whose ends are both in something solid. Neither may be an open end (bOpenStart, bOpenEnd). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ScriptName = "FillsFromBoth"))
	bool bFillsFromBoth = false;

	/**
	 * What is struck out of the column becomes drops; the edge of the cube that one of them stands for (cm); and how many times the volume that is displaced flies off, for the look of the splash (what falls back counts as much less).
	 * What falls back into the column is part of it again, and the rest dries up within two seconds. While no player sees the column, none are thrown but by LetGo.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops")
	bool bThrowsDrops = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0.4", ClampMax = "6"))
	float DropSize = 1.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0", ClampMax = "10"))
	float Splashes = 2.5f;

	/** Share of the column's volume that becomes drops when it lets go or falls down (LetGo, FallDown). Drops are the most expensive part of a column: a thick one that lets go makes thousands of them, and a share of 0.4 still looks full. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0", ClampMax = "1"))
	float Falls = 1.f;

	/** Distance from the axis within which the column's gravity acts on its drops (cm). It fades over the last third. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "5", ClampMax = "500"))
	float Reach = 75.f;

	/** Distance between two places of the simulation along the path (cm). 0: by the radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", AdvancedDisplay, meta = (ClampMin = "0", ClampMax = "20"))
	float CellSize = 0.f;

	/** The liquid that the column consists of. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FSomaLiquid GetLiquid() const;

	/** Gives it another path, as Points (the space of the component), or in the world: every frame, if need be. The liquid is pulled after it (see above). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void SetPoints(const TArray<FVector>& InPoints, bool bInWorld = false);

	/** Reads its path anew by its properties: after a change of the spline that it lies along. The liquid follows as after SetPoints. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Relay();

	/** Switches its gravity off, beginning at the point of the axis that is nearest to From (the world): the column falls apart into drops. Pace: how fast that runs to both ends (cm/s; 0: LetsGoAt). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void LetGo(FVector From, float Pace = 0.f);

	/**
	 * Experimental. Switches its gravity off everywhere in the same moment, and the world's takes the liquid: the column falls, with the velocity that it had, and breaks up as a falling stream does, into drops of all sizes with threads between them. Where those come
	 * down on something or somebody they are loose drops (Falls: how many). Past: an actor that isn't in its way, such as the one that the column rose out of. OnLetsGo tells of it. In a world without gravity it is LetGo.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void FallDown(const AActor* Past = nullptr);

	/** Experimental. As FallDown, but it begins at the point of the axis that is nearest to From (the world) and runs from there to both ends (Pace, cm/s; 0: LetsGoAt). What it hasn't come to yet stands still. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void FallDownFrom(FVector From, float Pace = 0.f, const AActor* Past = nullptr);

	/** It has been told to fall (FallDown, FallDownFrom), and some of it isn't down yet. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsFalling() const;

	/** The liquid runs in again from the beginning of the path; bAtOnce: the column is there at once. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Fill(bool bAtOnce = false);

	/** It is empty at once, with no splash and none of its drops in the air. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Empty();

	/** Stirs it about the place that is nearest to At (the world), within Over cm: gives it a velocity (cm/s), and makes it thicker by a share of its cross-section (less than 0: thinner). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Stir(FVector At, FVector Velocity, float Swells = 0.f, float Over = 8.f);

	/** The second look runs over the column (bSecondLook), from the point of the axis that is nearest to From (the world) toward both ends (cm/s; 0: all of the column has it at once). It goes on from where it is if it has begun already. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void TakesSecondLook(FVector From, float Pace = 400.f);

	/** All of the column has its first look again, at once. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void TakesFirstLook();

	/** The share of the column that has the second look (0 to 1). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetSecondLook() const;

	/** Whether all of it is there: neither let go of nor still running in; and which share of it is there (0 to 1). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsWhole() const;
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetFilled() const;

	/** Distance of a place (the world) from the surface of the liquid as it is now (cm; less than 0: in it), and how far along the path that is (cm). The liquid parts round a body, so a place in a body is never in it: ask with a margin, or go by OnTouched. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetDistance(FVector At, float& OutAlong) const;

	/** Length of the path (cm); and the axis at a distance along it: where (the world), its direction, and the radius of the column there at rest (cm). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetLength() const;
	UFUNCTION(BlueprintPure, Category = "Soma")
	FVector GetPlaceAt(float Along, FVector& OutDirection, float& OutRadius) const;

	/** The liquid itself at a distance along the path (cm), as far as it has come after a path that moves: its middle (the world), its velocity (cm/s), and its radius now (cm; 0: there is none). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FVector GetLiquidAt(float Along, FVector& OutVelocity, float& OutRadius) const;

	/** Time of the game's thread that it took, on average over the last frames in which it had something to do (ms), without its drops. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetCostMs() const { return CostMs; }

	/** The loose liquid that its drops are in, shared with other columns. None: it has thrown none yet. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	USomaFluidComponent* GetLoose() const { return Loose.Get(); }

	/** Somebody or something has come into the liquid. */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaColumnTouched OnTouched;

	/** It lets go, or begins to fall down; and it is whole again after Fill. */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaColumnChanged OnLetsGo;
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaColumnChanged OnWhole;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void BeginPlay() override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual void OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport) override;
	virtual void OnVisibilityChanged() override;

private:
	friend class USomaLiquidColumnDrops;

	/** From the space of the component, without its scale, into the world. */
	FTransform Own() const { return FTransform(GetComponentQuat(), GetComponentLocation()); }
	/** The path by the properties, in the space of the component, and the radius at each of its points. */
	void ReadsPath(TArray<FVector>& OutPoints, TArray<double>& OutWidths) const;
	void LaysOut();
	/** For each place along the path: how far down it is from there to something solid or to the surface of a pool (cm). Less than 0: the place is in something solid itself. */
	void FindsEnds(const AActor* Past, TArray<float>& Out) const;
	/** FallDown and FallDownFrom (Pace of 0: everywhere at once). */
	void LetsFall(const FVector& From, double Pace, const AActor* Past);
	void Resolves();
	void Wakes();
	bool Gathers(double Dt);
	bool MakesLoose();
	void SetsPull();
	void Throws(double From, double Dt);
	/** A drop of its own (the space of the world) that is back in the column: it is taken in. */
	bool Catches(const FVector& At, const FVector& Going, double Dt);
	/** How far the nearest player's eyes are from it (cm). Less than 0: nobody has it in the picture. */
	double SeenFrom() const;
	/** Whether drops of it are for anybody: a player has it in the picture, or there are no pictures. */
	bool IsSeen() const;
	/** bCoarse: with the mesh of longer pieces, which is enough for a column that nothing disturbs, or that is far off. */
	void Draws(bool bCoarse);
	/** The material for both of its looks, or for the one that it has if there is none for both. */
	UMaterialInstanceDynamic* MakesLooks(const FSomaLiquidLook& First);

	TSharedPtr<FSomaColumnState> State;
	FSomaLiquid Told;
	FLinearColor ToldGlow = FLinearColor(0.f, 0.f, 0.f);
	float ToldGlowDeep = 0.f;
	bool bTold = false;
	float CostMs = 0.f;
	TWeakObjectPtr<USomaFluidComponent> Loose;
	UPROPERTY(Transient)
	TObjectPtr<USomaPlainMeshComponent> Surface;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Mine;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Drops;
#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	TObjectPtr<USomaLiquidOutlineComponent> Outline;
#endif
};
