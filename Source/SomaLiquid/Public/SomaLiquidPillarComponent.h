#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "SomaLiquidColumnComponent.h"
#include "SomaLiquids.h"
#include "SomaLiquidPillarComponent.generated.h"

class AActor;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class ULightComponent;
class UPointLightComponent;
class UPostProcessComponent;
class USomaFluidComponent;
class USomaLiquidAsset;
class USomaLiquidOutlineComponent;
class USomaLiquidPillarComponent;
class USomaPlainMeshComponent;
struct FSomaPillarState;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSomaPillarTouched, USomaLiquidPillarComponent*, Pillar, const FSomaColumnTouch&, Touch);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSomaPillarChanged, USomaLiquidPillarComponent*, Pillar);

/**
 * Experimental. A wide straight column of liquid that stands in the open like the water of a round tank without its glass: its gravity points to its own axis from all sides, in place of down. The axis is Z of the component, with the foot at its origin, at any angle in the world.
 *
 * - The surface is a displacement over a cylinder with a rounded top. Its waves are the eigenmodes of linear potential flow in that cylinder, each stepped exactly, so that dents, bow waves, rings and the slow sway of the whole column come out of the equations.
 * - A body or a physics object that goes in displaces the surface, and what it strikes out flies off as real drops (USomaFluidComponent), which the column's gravity draws back as long as they are within Reach.
 * - Air bubbles rise inside. With bBubblesDrive they drive the flow that they rise in (incompressible, solved on a coarse grid, together with the bodies in the column); without it they only drift.
 * - The liquid can stretch out: ReachFor draws an arm of it toward a place, and Engulf spreads it over a body from a place that it has touched, wherever that body then moves.
 *
 * For thin columns, and for any that are bent along a path, there is USomaLiquidColumnComponent. This one is for radii of some 20 to 150 cm, and for whoever is to be inside. It takes some 0.1 ms of the game's thread while nobody is near, and 0.5 ms with a body in it.
 *
 * It is solid to nobody and moves nobody. The scale of the component is not read. Ticks last in the frame, after the poses of all bodies are final. Drops go through the same shared component as those of the thin columns.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Liquid Pillar"))
class SOMALIQUID_API USomaLiquidPillarComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	USomaLiquidPillarComponent();

	/** Radius and height at rest (cm), the height with the rounded top. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Shape", meta = (ClampMin = "10", ClampMax = "300"))
	float Radius = 50.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Shape", meta = (ClampMin = "40", ClampMax = "2000"))
	float Height = 280.f;

	/** Height of the rounded top alone (cm). 0: the column ends in something above it, a ceiling or a lid, and widens there as at its foot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Shape", meta = (ClampMin = "0", ClampMax = "300"))
	float RoundedTop = 38.f;

	/** By how much the column is wider where it comes out of the floor (cm), and over what height that is lost (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Shape", meta = (ClampMin = "0", ClampMax = "100"))
	float Flares = 9.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Shape", meta = (ClampMin = "1"))
	float FlaresOver = 12.f;

	/** Which liquid: one of the plugin's, or Custom for the description in Liquid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (InvalidEnumValues = "ByThickness"))
	ESomaLiquidPreset Preset = ESomaLiquidPreset::Water;

	/** The description of the liquid, read when Preset is Custom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (EditCondition = "Preset == ESomaLiquidPreset::Custom"))
	FSomaLiquid Liquid;

	/** The liquid from an asset: with one, neither Preset nor Liquid is read. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	TObjectPtr<USomaLiquidAsset> LiquidAsset;

	/** Material of the surface. None: the plugin's own for running liquid, in the look of the liquid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	TObjectPtr<UMaterialInterface> Material;

	/**
	 * Light that the liquid gives off by itself, its drops too: colour times strength (cd/m2) where the liquid is deep, and the depth of liquid over which it comes to two thirds of that (cm). A body inside stands dark before it, the darker the nearer it is to the surface. Black: none.
	 * With the plugin's own material only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FLinearColor Glow = FLinearColor(0.f, 0.f, 0.f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0.1"))
	float GlowDeep = 60.f;
	/** How many times as bright that is at its foot and at its top as in the middle, as in a tank with a lamp at either end, and over what height it is lost to a third (cm). It is paler there too. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "50"))
	float GlowAtFoot = 3.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "50"))
	float GlowAtTop = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "1"))
	float GlowEndsOver = 45.f;

	/**
	 * Light that the column throws on whoever is in it and on what is round it (lux, close to its axis), from each of two point lights without shadows on that, near the foot and near the top; its colour; and how far it reaches (cm). It falls off evenly over that
	 * way and not by its square, for the whole column is the lamp. 0: no lights.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0"))
	float Shines = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FLinearColor ShinesIn = FLinearColor(0.55f, 0.9f, 1.f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "10"))
	float ShinesFar = 450.f;

	/**
	 * The column has a second look, which it can take on during play: TakesSecondLook has that spread through it from any place, in billows, as a dye does in water. SecondLook: the look; SecondGlow and SecondGlowDeep: its light, as Glow and GlowDeep; SecondShinesIn: the colour of its two lamps then.
	 * SecondLookOver: the width over which one look goes over into the other (cm). What is made as a part of the column (MakePart, MakeCurrent) goes along with it, and what stretches out of its side has it as soon as it begins.
	 * It is still the same liquid: how it moves stays as it is. Set before the column is seen: both looks are in one material (ESomaLiquidSurface::ColumnTwoLooks), which is made once. With the plugin's own material only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look")
	bool bSecondLook = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (EditCondition = "bSecondLook"))
	FSomaLiquidLook SecondLook;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (EditCondition = "bSecondLook"))
	FLinearColor SecondGlow = FLinearColor(0.f, 0.f, 0.f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (ClampMin = "0.1", EditCondition = "bSecondLook"))
	float SecondGlowDeep = 60.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (EditCondition = "bSecondLook"))
	FLinearColor SecondShinesIn = FLinearColor(0.55f, 0.9f, 1.f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (ClampMin = "1", EditCondition = "bSecondLook"))
	float SecondLookOver = 50.f;
	/** Lamps of the game's that stand for its own two, or beside it: as the second look spreads, each goes over from its own colour into SecondShinesIn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Second look", meta = (EditCondition = "bSecondLook"))
	TArray<TObjectPtr<ULightComponent>> LampsBeside;

	/** How steep the short waves on its surface are (1: as on a brook; 0: a smooth surface), and how much foam it has where it is stirred (0: none). The thicker the liquid, the less of both: honey has none. Only drawn, and read as the material is made. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "3"))
	float Ripples = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "4"))
	float Foams = 1.f;
	/** So much of that foam comes where limbs go through its side, and where it closes over somebody (Engulf). Less of it for a liquid that is to stay clear round them: foam lies on whoever is under it like paint. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float FoamsAtBodies = 1.f;

	/** Gravity toward the axis (cm/s2; the world's is 980). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "10", ClampMax = "4000"))
	float Pulls = 600.f;

	/** Height of the swell that never ends (cm, root mean square), and how near a player's eyes have to be for it to be worked out (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "0", ClampMax = "8"))
	float Swells = 1.1f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow", meta = (ClampMin = "0"))
	float SwellsFor = 3000.f;

	/** It is full when play begins. Off: it is empty until Fill. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Flow")
	bool bFull = true;

	/** Bodies and physics objects displace the liquid. Off: nothing is looked for, and nothing touches it, save who is engulfed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch")
	bool bParts = true;

	/** Whoever touched it is told of again (OnTouched) once they have been out of it for so long (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (ClampMin = "0", EditCondition = "bParts"))
	float TouchesAgainIn = 0.5f;

	/**
	 * A column of a liquid that rinses (FSomaLiquidBehaviour::bRinses: water and what is as thin) washes the body that is in it: glue, honey and any other liquid come off the skin that is inside the column, and that skin is wet afterwards.
	 * Off, or with a liquid that doesn't rinse: a body leaves the column as it came in. For a game's own things on a body there is USomaLiquids::OnBodyWashed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (EditCondition = "bParts"))
	bool bWashes = true;
	/** How fast that goes (1/s). With 12, nine tenths of a liquid are off after 0.2 s in the column. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (ClampMin = "0", EditCondition = "bParts && bWashes"))
	float WashesBy = 12.f;
	/**
	 * How long the water on a body goes on washing the body after that has left the column (s). It runs down from wherever the column was round the body, at 150 cm/s. The foot of somebody who runs through a column 90 cm wide is in it for as
	 * little as 0.1 s, in which two thirds of a liquid come off, and the rest goes by this. 0: the wash ends as the body leaves the column.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Touch", meta = (ClampMin = "0", EditCondition = "bParts && bWashes"))
	float RunsOnFor = 1.f;

	/**
	 * What is struck out of the column becomes drops; the edge of the cube that one of them stands for (cm); and how many times the volume that is struck out flies off, for the look of the splash.
	 * What falls back into the column is gone, and the rest dries up within two seconds. While no player sees the column, none are thrown.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops")
	bool bThrowsDrops = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0.6", ClampMax = "6"))
	float DropSize = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0", ClampMax = "10"))
	float Splashes = 1.f;

	/** Distance from the surface within which the column's gravity acts on its drops (cm). It fades over the last third. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "5", ClampMax = "500"))
	float Reach = 90.f;

	/** So many air bubbles are in it at a time (0: none), and their mean radius (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bubbles", meta = (ClampMin = "0", ClampMax = "600"))
	int32 Bubbles = 160;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bubbles", meta = (ClampMin = "0.1", ClampMax = "6"))
	float BubbleSize = 1.1f;

	/** How much the surface is stirred where bubbles come out of it, mostly at the top: bulges, rings that run down the column, and small drops that jump up and fall back (0: not at all; 1: as over a strong plume of air). Worked out while a player's eyes are within SeethesFor cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bubbles", meta = (ClampMin = "0", ClampMax = "4"))
	float Seethes = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bubbles", meta = (ClampMin = "0"))
	float SeethesFor = 1200.f;

	/** The bubbles drive the flow that they rise in, and bodies stir it (some 0.15 ms on average). Off: they rise and drift, and go round bodies, at a tenth of that. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bubbles")
	bool bBubblesDrive = true;

	/**
	 * A camera that is inside the column sees the liquid from within: its haze and its light, and its far side, which bends the picture of what is outside. The engine draws its water from outside only, so this goes over the picture as a whole (ESomaLiquidSurface::Within), for as long as a player's
	 * camera is in the column or right before it, and costs nothing otherwise. Off: a camera in there sees as in the open air.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bSeenFromWithin = true;

	/** Material of the bubbles. None: the plugin's own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bubbles")
	TObjectPtr<UMaterialInterface> BubbleMaterial;

	/** The liquid that the column consists of. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FSomaLiquid GetLiquid() const;

	/** The column fills up to a share of what it is at rest (1: full; 0: empty) within so many seconds (0: at once). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Fill(float Share = 1.f, float Over = 1.f);
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetFilled() const;

	/**
	 * (experimental) Nothing keeps the liquid together any more: the column falls straight down, turns at the floor into a sheet that runs out from it with a round edge and throws drops up, and is gone some three seconds after the last of it has come down. GetFilled is 0 then, and OnFilled is
	 * called. Fill lets it stand again. For a column whose axis is about upright.
	 *
	 * Out: how far the sheet gets from the column's side at the most (cm). Less for thick liquids. It stops at walls and runs down over the edges of the floor (both looked for once, as it begins, among all that is static). MostDrops: so many drops of DropSize at the most, if bThrowsDrops.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Collapse(float Out = 300.f, int32 MostDrops = 1200);
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsCollapsing() const;

	/** An arm of the liquid stretches out from the axis to a place (the world), as thick as RootRadius at the axis and as TipRadius at its end (cm). Call it again as often as the place moves. The liquid goes there at up to 9 m/s. EndReach: it falls back.
	 * Froth: so much of the foam that this makes on the way out and back (0: the side bulges and stays clear). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void ReachFor(FVector To, float RootRadius = 26.f, float TipRadius = 15.f, float Froth = 1.f);
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void EndReach();

	/** The second look spreads through the column (bSecondLook), from the place in it that is nearest to From (the world), at this pace (cm/s; 0: all of the column has it at once). It goes on from where it is if it has begun: only its pace changes then. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void TakesSecondLook(FVector From, float Pace = 300.f);
	/** The second look draws back into where it began, at this pace (cm/s; 0: at once). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void TakesFirstLook(float Pace = 0.f);
	/** Share of the column that has its second look (0 to 1), by how far that has spread. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetSecondLook() const;

	/**
	 * The liquid spreads over somebody's body, beginning where it is nearest to From (the world) and at so many cm/s, and lies over it wherever it moves. LetOff: it falls back into the column.
	 * OutTo: only so far out of the column (cm), and less and less on the way there, so that it closes like a collar round a limb that sticks out further. 0: however far out the body is. (A slender limb far out in the open is too thin for the
	 * grid of the surface, which then stands about it in flat blades.)
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Engulf(AActor* Who, FVector From, float Pace = 600.f, float OutTo = 0.f);
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void LetOff(AActor* Who);

	/** Share of somebody's body, by volume, that is within the column as it is at rest, made wider by Margin (cm; less than 0: narrower). 0 for whoever isn't near. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetShareInside(const AActor* Who, float Margin = 0.f) const;

	/** Strikes its surface about a place (the world), within Over cm: with a velocity outward (cm/s; less than 0: inward) and a height (cm). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Stir(FVector At, float Pace, float Swelling = 0.f, float Over = 12.f);

	/**
	 * Something breaks through its surface about a place (the world): the surface sinks there, foams, and throws up a crown of drops. The crown leaves a ring of a radius of Over cm on the surface as it is then, beside whatever body is there, along Way (the world; zero:
	 * straight out of the surface) and Opens degrees off that, its first drops at Pace (cm/s). Along: velocity of what does it (the world, cm/s), if that goes on along the surface. Much, and Splashes on top of it, multiply how many drops there are. Those that stay within Reach fall back
	 * into the column, the others to the ground.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma", meta = (AutoCreateRefTerm = "Way,Along"))
	void Splash(const FVector& At, const FVector& Way, const FVector& Along, float Pace = 260.f, float Opens = 55.f, float Over = 18.f, float Much = 1.f);

	/** So many more bubbles at a place in it (the world), with a velocity (cm/s): somebody breathes out. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Breathe(FVector At, FVector Velocity, int32 Many = 12, float Size = 1.f);

	/**
	 * A swirl in it, as clear as all the rest of it: only what it does to the bubbles that it meets and to the light that the column gives off (Glow) is seen. At: its middle, and Along: half of its length in the direction that it has (both in the world; zero: as long as it is wide). Wide: how far it reaches from its middle line (cm).
	 * Much: how much it bends that light, as warm air bends what is behind it (0 to 1; 0: not at all). Going: how the liquid moves in it (the world, cm/s), and the bubbles there with it. Zero: they rise through it as if it weren't there.
	 * There is one at a time, and it stays where it is until this is called again: whoever has one drift says so in every frame, and Much 0 with Going zero takes it away.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma", meta = (AutoCreateRefTerm = "At,Along"))
	void Bend(const FVector& At, const FVector& Along, float Wide = 18.f, float Much = 0.5f, FVector Going = FVector::ZeroVector);

	/** Distance of a place (the world) from the surface as it is now (cm; less than 0: in the liquid), and the direction out of the column there. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetDistance(FVector At, FVector& OutOutward) const;

	/** Velocity of the liquid at a place in it (the world, cm/s): the flow that its bubbles and bodies drive. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FVector GetFlowAt(FVector At) const;

	/**
	 * A material for something that is to look as a part of the column, such as a limb or a stream that comes out of its side: it has the look of the column's liquid, the column's light, and the column behind it. Up to so many cm from the side (Joins) it has the column's waves, which go over into its own further out.
	 * Its mesh says in its first texture coordinates how much liquid lies behind a point (cm) and how stirred it is there (0 to 1), in the second how far along it the point is (cm) and at what angle round it (radians), and its tangents point along it (USomaPlainMeshComponent).
	 * Wide: its radius (cm). Runs: how fast its waves run along it (cm/s). Brighter: what is thin gives little light: so many times as much as as much liquid in the column gives, the same at any distance from the column.
	 * Denser: so many times as much liquid as there really is does each piece of it stand for, before somebody whom it lies on too. What its mesh says has to have that already.
	 * The column keeps the material up to date for as long as both are there, also if its liquid, its light or its place change. Null if nothing is drawn in this run of the game, or if the plugin is without its content.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	UMaterialInstanceDynamic* MakePart(UObject* Outer, float Wide = 8.f, float Joins = 30.f, float Runs = 90.f, float Brighter = 1.f, float Denser = 1.f);

	/**
	 * A material for a current in the column, a strand of its liquid that runs through it: one sees the light of the column through it, bent, and the threads and beads of air that wind round in it; what else is behind it is hidden. Nothing of it is seen right behind the side that is toward the eye.
	 * Outside the column it is seen only through that: the engine draws none of its water behind other water, so there the surface that such a strand has out there (MakePart) is missing in the picture, and this stands in for it. bIce: as it is once it has set into clear ice, and that is seen in the column alone.
	 * The mesh of a current says what that of a part says (MakePart), and in the third texture coordinates how much of it is seen (0 to 1) and how faint that is (0 to 1: no more than the column's light, bent). Of the ice's only its normals count, and the first texture coordinate if it is to come to an end (EndsCurrent). Runs: how fast its threads run along it (cm/s). The column keeps this material up to date as well.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	UMaterialInstanceDynamic* MakeCurrent(UObject* Outer, float Runs = 90.f, bool bIce = false);
	/** Such ice comes to an end: from where the first texture coordinate of its mesh is At on, one facet after the other is missing, and over so much more (Over) all are. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static void EndsCurrent(UMaterialInstanceDynamic* Ice, float At, float Over = 45.f);

	/** Time of the game's thread that it took, on average over the last frames in which it had something to do (ms), without its drops. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetCostMs() const { return CostMs; }

	/** The loose liquid that its drops are in, shared with other columns. None: it has thrown none yet. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	USomaFluidComponent* GetLoose() const { return Loose.Get(); }

	/** Somebody or something has come into the liquid. */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaPillarTouched OnTouched;

	/** It is as full as Fill has said, or has run out over the floor (Collapse). */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaPillarChanged OnFilled;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual void OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport) override;
	virtual void OnVisibilityChanged() override;

private:
	/** From the space of the component, without its scale, into the world. */
	FTransform Own() const { return FTransform(GetComponentQuat(), GetComponentLocation()); }
	void LaysOut();
	void Resolves();
	void Wakes();
	/** Its rods for this frame, with those of the arm and of whoever it lies over. True: somebody is near. */
	bool Gathers(double Dt);
	/** What it washes off the bodies in it, in this round of washes. */
	void Washes();
	/** Its grid lies closer on the side to which it reaches out. */
	void Faces(double Dt);
	bool MakesLoose();
	void SetsPull();
	void Throws(double From, double Dt);
	/** What of its crowns leaves in this frame (Splash). */
	void ThrowsCrowns(double Dt);
	/** Bubbles have come out of the surface in this frame. */
	void Boils();
	bool Catches(const FVector& At, const FVector& Going);
	/** How far from the column the nearest camera of a player is (cm; 0: inside; less: nobody sees it), and where, in the column's own space. */
	double SeenFrom(FVector* OutEye = nullptr) const;
	/** Whether drops of it are for anybody: a player has it in the picture, or there are no pictures. */
	bool IsSeen() const;
	/** With one of its three meshes: 0, the finest, to 2. */
	void Draws(int32 Which);
	void DrawsBubbles(double From, const FVector& Eye);
	/** Tells a material where the column stands, how large it is and how its light falls off, under these names. */
	void Shapes(UMaterialInstanceDynamic* In, FName At, FName Up, FName Size, FName Ends) const;
	/** Whether it has both looks in one material. Dyes gives a material the second one, and Dyed tells it how far that has spread. */
	bool HasBoth() const;
	void Dyes(UMaterialInstanceDynamic* In) const;
	void Dyed(UMaterialInstanceDynamic* In) const;
	/** Tells its surface where the swirl is that bends its light (Bend). */
	void Bent() const;
	/** The second look spreads on, or draws back; and how far it has to come for all of the column to have it (cm). */
	void Spreads(double Dt);
	double DyesAll() const;
	void DressesDrops();
	/** Tells the materials that others have of it (MakePart, MakeCurrent) its look and its light, or if only its place may have changed (bPlace), that. */
	void TellsParts(bool bPlace);
	void Dresses(UMaterialInstanceDynamic& Part) const;
	void SetsLights();
	/** One frame of its fall (Collapse). True: that was the last of it. */
	bool FallsOn(double Dt);
	void ThrowsFalling(double Dt);
	/** Looks for walls and edges round it on which its sheet will stop or run down. */
	void FindsFloor();
	void StopsFalling();
	/** What a camera sees that is so far from the column (cm; 0: inside, less: nobody looks). */
	void SeesWithin(double From);
	void RemovesParts();

	TSharedPtr<FSomaPillarState> State;
	FSomaLiquid Told;
	FLinearColor ToldGlow = FLinearColor(0.f, 0.f, 0.f);
	float ToldGlowDeep = 0.f;
	FSomaLiquid ToldSecond;
	FLinearColor ToldSecondGlow = FLinearColor(0.f, 0.f, 0.f);
	float ToldSecondGlowDeep = 0.f;
	bool bTold = false;
	bool bToldSecond = false;
	float CostMs = 0.f;
	TWeakObjectPtr<USomaFluidComponent> Loose;
	UPROPERTY(Transient)
	TObjectPtr<USomaPlainMeshComponent> Surface;
	UPROPERTY(Transient)
	TObjectPtr<USomaPlainMeshComponent> Airs;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> Lamps;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Mine;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MineOfAir;
	UPROPERTY(Transient)
	TObjectPtr<UPostProcessComponent> Within;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MineOfWithin;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Drops;
	/** (theirs, for as long as they have a use for them) */
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> Lent;
#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	TObjectPtr<USomaLiquidOutlineComponent> Outline;
#endif
};
