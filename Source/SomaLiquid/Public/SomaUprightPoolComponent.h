#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "SomaCold.h"
#include "SomaLiquids.h"
#include "SomaUprightPoolComponent.generated.h"

class AActor;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USomaFluidComponent;
class USomaLiquidAsset;
class USomaLiquidOutlineComponent;
class USomaPlainMeshComponent;
class USomaSplashComponent;
class USomaUprightPoolComponent;
struct FSomaUprightState;

/** What the opening looks like that a pool stands upright in. */
UENUM(BlueprintType)
enum class ESomaUprightShape : uint8
{
	/** Two upright sides on a sill, with an arch or a lintel over them (Spring): a doorway. */
	Arched,
	/** An ellipse, as wide and as high as it is told: a frame on a wall. */
	Oval,
};

/** Somebody's middle goes through the surface: who (or what), where, and how fast they go there (cm/s, in the world). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FSomaUprightPassed, USomaUprightPoolComponent*, Pool, AActor*, Who, FVector, At, FVector, Going);

/**
 * Experimental. A pool of a liquid that stands on its side, in a doorway, an arch or a frame on a wall, with a gravity of its own into its plane: one can walk through it.
 *
 * - Whoever comes up against it presses it in, or, from behind, out. It lies over them as a film for as long as a liquid like that lets itself be drawn out, opens over a hand or a knee first and over the rest of them
 *   after that, closes behind them, hangs on to them by a few strings that part and draw back, and settles. Water does all of that in a moment and rings, what is as thick as honey slowly and hardly does; it follows from what the liquid is
 *   (its Viscosity, Springs and Coheres) and from how hard the pool is pulled into its plane (Pulls). **Nothing of it stays on anybody**: no film, no drops, and what they had on them they still have.
 * - A deep one is a body of liquid, and not only its surface: it swells before whoever comes through it, before they are there, flows round them and closes behind them, and all of it swings from one side to the other where its edge may slide along
 *   the stone (Slides).
 * - Whatever breaks through it strikes real drops out of it, if it is told to have them. Either they stay its own (bKeepsDrops): they fly out before it, fall back into it by its own gravity, and strike rings in it. Or they are the
 *   level's (bSplashes): they fall to the floor, and wet what they meet.
 * - It is solid to nobody, holds nobody back, and leads nowhere: where one gets to through it is up to the game.
 * - It finds whoever comes near by itself (bLooks): characters, and what physics moves. Or it is told (Comes, Leaves, GoesThrough), and then does nothing at all until it is.
 * - It fills its opening from the sill up (Fill), and drains out of it again.
 * - Left alone it lies still, shimmering a little, and costs nothing but its picture; with somebody near it heaves slowly (Heaves).
 * - Cold freezes it over (USomaColds), if it is told to let that (Freezes): where it gets enough of it it stands still as it stood just then, waves and all, for as long as the cold says, and thaws. It is
 *   still solid to nobody, and whoever goes through there breaks it; but whoever goes by it can ask (IsSolid, GetFrozen), such as somebody who hides behind one.
 *
 * **Where it is:** its origin is in the middle of the opening's lowest edge, in the plane of the surface; X points out of the opening, toward whoever comes, Y along the sill, Z up. Its size is told by its numbers; the scale
 * of the component is not read. The stone round the opening, and whatever is seen a hand's breadth deep in the liquid, are the level's.
 *
 * Ticks last in the frame (after everybody's poses are final), and only while there is something to do.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Upright Pool"))
class SOMALIQUID_API USomaUprightPoolComponent : public USceneComponent, public ISomaChills
{
	GENERATED_BODY()

public:
	USomaUprightPoolComponent();

	// ---- Its opening

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Opening")
	ESomaUprightShape Shape = ESomaUprightShape::Arched;

	/** How wide it is, and how high in its middle (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Opening", meta = (ClampMin = "20", ClampMax = "600"))
	float Wide = 120.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Opening", meta = (ClampMin = "20", ClampMax = "600"))
	float High = 220.f;

	/** Arched: how high its sides go up before the arch begins (cm). As far under High as half of Wide: a round arch. As much as High: a level lintel, and so a square opening. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Opening", meta = (ClampMin = "0", ClampMax = "600"))
	float Spring = 160.f;

	/** How deep the hollow behind it is (cm), as far as something solid: the surface is never pressed in further than 2 cm short of that. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Opening", meta = (ClampMin = "3"))
	float Deep = 80.f;

	/**
	 * An opening of any other outline (C++), Wide across: how high its upper and its lower edge are so far to one side of its middle (cm over the component). With these Shape, High and Spring are not read. Nothing (nullptr):
	 * as those say again.
	 */
	void SetOutline(TFunction<double(double Aside)> UpperEdge, TFunction<double(double Aside)> LowerEdge);

	// ---- What it is of

	/** Which liquid: one of the plugin's, or Custom for the description in Liquid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (InvalidEnumValues = "ByThickness"))
	ESomaLiquidPreset Preset = ESomaLiquidPreset::Iridescent;

	/** The liquid's description, read when Preset is Custom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (EditCondition = "Preset == ESomaLiquidPreset::Custom"))
	FSomaLiquid Liquid;

	/** The liquid from a file of its own: with one, neither Preset nor Liquid is read. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	TObjectPtr<USomaLiquidAsset> LiquidAsset;

	/** What it is drawn in. None: the plugin's surface of a pool, in the liquid's own look. One that is set is used as it is; its tangents run along the sill, and its second texture coordinate says how far the surface bulges there (1/cm, more than 0: out). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	TObjectPtr<UMaterialInterface> Material;

	/** The gravity of its own by which it lies in its plane (cm/s2; the world's own is 980). The less, the slower it swings back and the broader its rings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "10", ClampMax = "3000"))
	float Pulls = 260.f;

	/**
	 * Experimental. So far its edge may slide along the stone round it, out and in (cm), as that of a liquid in a basin does: then it swings as a whole, from one side to the other and back. The stone has to go on as far as that before its plane and behind it, or a gap is
	 * seen there. 0, as it comes: it is held where it meets the stone. What is thick slides less.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "60"))
	float Slides = 0.f;

	/** How far it swells and sinks by itself while somebody is near enough to see it (cm). 0: it stands as still as glass, and at rest has nothing to do at all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "10"))
	float Heaves = 0.8f;

	/** So near a player's eyes have to be for that (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0"))
	float HeavesFor = 900.f;

	/** Whether it is there from the beginning (or waits for Fill), and how long it takes to fill its opening (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	bool bFull = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0.1", ClampMax = "60"))
	float FillsIn = 2.6f;

	/** Whether it looks for whoever comes near by itself: four times a second, and some twenty times while a player has it near and in view. Off: it is told (Comes, Leaves, GoesThrough), and does nothing until then. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	bool bLooks = true;

	/**
	 * Whether whatever breaks through it, and as fast as that, strikes some of it out, as it would out of a pool on a floor: real drops, which fly out before it, fall to the floor and wet what they meet. They are the level's
	 * splash's, with its numbers and in its one liquid (USomaSplashComponent, which is made if there is none). Off, as it comes: nothing leaves it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops")
	bool bSplashes = false;

	/**
	 * Experimental. Whether whatever breaks through it strikes drops out of it that stay its own, for a surface that people walk through: as real as those, but drawn back by the pool's gravity and not the world's. They fly out before it as a crown that tears into strands and drops, run
	 * along whatever they meet, fall back into it, and strike rings in it. They leave no film, wet nobody and go along with nobody. They are a loose liquid of this pool alone (GetLoose), made as play begins, which costs nothing while none of
	 * them fly. With it bSplashes is not read.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops")
	bool bKeepsDrops = false;

	/** Experimental. Of its own drops (bKeepsDrops): how wide one is (cm), how hard they are drawn back into it (cm/s2; less than the world's 980, and they hang before it for longer), and about how far out the furthest get (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0.4", ClampMax = "4"))
	float DropSize = 1.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "50", ClampMax = "3000"))
	float DropsFall = 450.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "5", ClampMax = "500"))
	float DropsReach = 160.f;

	/** Experimental. Of its own drops: so many times as much liquid leaves it as a body that goes in strikes out of a pool by the reckoning, and no more drops than this a second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0", ClampMax = "10"))
	float Strikes = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "0", ClampMax = "20000"))
	int32 MostDrops = 4000;

	/**
	 * Experimental. Of its own drops: the jet that shoots out where it closes behind somebody who has gone in. 1: as that was measured behind a ball that falls into water, all of a piece, and no more of it for Strikes. More: up to so
	 * many times as much, as Strikes says, and ragged: parts of it go up to so many times as fast as others, out of more of the place where they went in, so it comes apart as it flies.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Drops", meta = (ClampMin = "1", ClampMax = "6"))
	float Jets = 3.f;

	/** How far apart the places of its surface are (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", AdvancedDisplay, meta = (ClampMin = "1.5", ClampMax = "20"))
	float CellSize = 2.5f;

	/** The liquid it is of. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	FSomaLiquid GetLiquid() const;

	// ---- What it is told

	/** It wells up from its lowest edge until its opening is full, or drains out of it. bAtOnce: it is so already. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Fill(bool bIn = true, bool bAtOnce = false);

	/** Somebody (or something) is near, and it is to follow them from now on. Going: they stand somewhere else than a moment ago, and go so fast there (cm/s, in the world), as somebody who has just been put behind it. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Comes(AActor* Who, FVector Going = FVector::ZeroVector);

	/** They are gone, in the middle of it too: what hung on to them parts, and it closes. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Leaves(AActor* Who);

	/**
	 * Experimental. From now on it climbs out along whoever that is, wherever they touch it: a coat of it creeps up on them, so far out of its plane at the most (cm) and so fast (cm/s), first on what has touched it first, and more of
	 * them is covered the nearer they come. It holds nobody by that. 0 far: it lets go of them and falls back, in waves. Over by itself once they are gone (Leaves).
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Climb(AActor* Who, float Out, float Pace = 90.f);

	/** For this frame: a rod with round ends is there, from A to B (in the world), as thick as that, and goes so fast (cm/s). For whatever it can't find by itself. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void GoesThrough(FVector A, FVector B, float Radius, FVector Going);

	/** Heaps it up about a place by so much (cm out of its opening; less than 0: in), as wide as that. It runs off in rings. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Disturb(FVector At, float Height, float Radius = 25.f);

	/** Gives what is about a place so much speed out of its opening (cm/s). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Push(FVector At, float Pace, float Radius = 25.f);

	/** All of it: how far it has set (0: liquid, as it comes; 1: solid, and it stands as it stood), for as long as whoever says so says no other, besides what cold does to it (Freezes). In between it goes the slower. It is solid to nobody still: a door in its place is somebody else's. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void SetFrozen(float Share);

	// ---- Cold

	/** How readily cold freezes it (USomaColds; times what its liquid says of itself). 0: cold does nothing to it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Cold", meta = (ClampMin = "0", ClampMax = "10"))
	float Freezes = 1.f;

	/** What the ice on it is drawn in. None: the plugin's, in the liquid's own look. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Cold")
	TObjectPtr<UMaterialInterface> IceMaterial;

	/** How far it is frozen at a place, seen from before it: 0, liquid; 1, as cold as can be, and so solid if its liquid hardens. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetFrozen(FVector At) const;

	/** Whether it is solid at a place. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsSolid(FVector At) const;

	/** How much of its opening is solid (0 to 1). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetSolid() const;

	virtual bool Chill_Implementation(const FSomaCold& Cold) override;

	// ---- What it says

	/** How much of its opening it fills (0 to 1), and whether that is all of it: nothing is seen past it from then on. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetFilled() const;

	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsShut() const;

	/** The furthest that it stands out of its plane, or in behind it (cm). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetSwell() const;

	/** How far it stands out of its plane at a place, seen from before it (cm; less than 0: in behind it). Over whoever presses it out it lies on them. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetStandsOut(FVector At) const;

	/** How far a place is out of its plane (cm; less than 0: behind it), and whether that is before its opening. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsBefore(FVector At, float& OutFar) const;

	/** What it has taken of the game's thread, on average over the last frames in which it had something to do (ms). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetCostMs() const { return CostMs; }

	/** How many drops have been struck out of it in all (bSplashes, bKeepsDrops), and how many of its own it has taken back. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	int32 GetNumThrown() const { return NumThrown; }

	UFUNCTION(BlueprintPure, Category = "Soma")
	int32 GetNumBack() const { return NumBack; }

	/** Its own drops (bKeepsDrops). None: it has none, or play hasn't begun. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	USomaFluidComponent* GetLoose() const { return Loose; }

	/** Somebody goes through, from either side. */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaUprightPassed OnPassed;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void BeginPlay() override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual void OnVisibilityChanged() override;

	double UpperAt(double Aside) const;
	double LowerAt(double Aside) const;

private:
	/** From the world into its own space, with no scale. */
	FTransform Own() const { return FTransform(GetComponentQuat(), GetComponentLocation()); }
	void LaysOut();
	/** What it is of now, and what it is drawn in. */
	void Resolves();
	/** To what it is drawn in: how large its opening is. */
	void SaysOpening(UMaterialInstanceDynamic* To) const;
	void Looks(bool bAtAll);
	/** Takes somebody's shapes up among those that it follows. */
	void Knows(USceneComponent& Is, AActor* Who, const FVector* Going);
	/** Everybody whom it follows, as rods in its own space. False: nobody is anywhere near its surface. */
	bool Gathers(double Dt);
	/** What they strike out of it in this frame (bSplashes, bKeepsDrops), and whose drops those are. */
	void Throws(double Dt);
	USomaSplashComponent* FindsSplash();
	/** Its own: makes them if they aren't there yet, and takes in what has fallen back into it. */
	USomaFluidComponent* MakesLoose();
	void TakesBack();
	bool HasDrops() const { return bSplashes || bKeepsDrops; }
	void Draws();
	void DrawsIce();
	/** Its ice goes on for so long (s), and says what it does. */
	void Thaws(double Dt);
	/** How often it has to tick from now on. */
	void Paces(bool bBusy);
	/** Last of all in its tick: who has gone through, and what its ice has done. Whoever hears it may do with the pool what they like, and take it out of the world too. */
	void Tells();
	void Wakes();
	bool IsSeenNear() const;

	TSharedPtr<FSomaUprightState> State;
	TFunction<double(double)> Upper;
	TFunction<double(double)> Lower;
	/** What was told of the liquid last, and what the surface is drawn in. */
	FSomaLiquid Told;
	bool bTold = false;
	/** Whether it is to be there, and whether somebody has said so (Fill): until then it goes by bFull. */
	bool bWanted = false;
	bool bAsked = false;
	float Frozen = 0.f;
	float CostMs = 0.f;
	int32 NumThrown = 0;
	int32 NumBack = 0;
	TWeakObjectPtr<USomaSplashComponent> Splash;
	UPROPERTY(Transient)
	TObjectPtr<USomaFluidComponent> Loose;
	UPROPERTY(Transient)
	TObjectPtr<USomaPlainMeshComponent> Surface;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Mine;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MineLines;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MineIce;
	/** What the drops that are struck out of it are drawn with: to be there before the first of them flies. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Drops;
#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	TObjectPtr<USomaLiquidOutlineComponent> Outline;
#endif
};
