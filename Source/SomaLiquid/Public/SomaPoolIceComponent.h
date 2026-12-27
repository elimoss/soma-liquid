#pragma once

#include "CoreMinimal.h"
#include "SomaCold.h"
#include "SomaPlainMeshComponent.h"
#include "SomaPoolIceComponent.generated.h"

class UBodySetup;
class UMaterialInstanceDynamic;
struct FKBoxElem;
class UMaterialInterface;
class USomaLiquidComponent;

/**
 * Experimental. The ice on a pool of liquid (USomaLiquidComponent), which makes it as soon as cold reaches its surface (FSomaCold) and takes it away once there is none any more.
 *
 * - It is the liquid's own surface. Frost comes first: it creeps over the surface, rides on its waves and bears nothing, and the waves under it get slower, as those of a thick liquid are. Where enough cold has
 *   gone in it sets just as it is, waves and all, in the liquid's own colour and white with frost: solid to everything, so that whoever walks up to it walks on over the pool, and what falls on it lies there.
 * - What it comes to is up to the liquid (FSomaLiquidBehaviour): how readily it freezes (Freezes); whether it gets solid at all or only thicker, as oil does (Hardens); and how slippery it is then (SlipsCold): ice
 *   on water is, and frozen glue isn't. What only gets thicker lies there dull, hardly stirs, slows whoever wades in it and bears nobody.
 * - It stays so for as long as the cold said (FSomaCold::StaysFor), longer wherever more cold comes. Then cracks run through it (Warns), it gives way, breaks up into floes and melts. As each place has a time of
 *   its own, a path that somebody breathed ahead of them opens behind them in the order in which they made it.
 * - None sets round what stands in the liquid (KeepsOff), and over whoever gets in under it, it breaks open at once. The pool's waves are thrown back by its rim, and that rim stops nobody:
 *   whoever slips on it may slide off it into the liquid.
 * - On a film on the floor (Spill) it bears nothing, for the floor does. But whatever treads there has the frozen liquid under its soles, and is held as well by that as SlipsCold says.
 *
 * Everything that is a number here is a setting: make a class of your own of it, in C++ or as a Blueprint, and name it in the pool's IceClass.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, NotPlaceable, meta = (DisplayName = "Soma Pool Ice"))
class SOMALIQUID_API USomaPoolIceComponent : public USomaPlainMeshComponent
{
	GENERATED_BODY()

public:
	USomaPoolIceComponent(const FObjectInitializer& ObjectInitializer);

	/** How far its top is over the liquid's own surface, which it follows (cm). A hair, so that it is what is seen there; more, and it is a sheet that lies on the liquid. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.05", ClampMax = "20"))
	float Stands = 0.15f;

	/** How thick it is to what strikes it (cm; no thicker than the pool is deep). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "50"))
	float Thick = 8.f;

	/** So long before it gives way cracks begin to run through it (s). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "10"))
	float Warns = 1.6f;

	/** Round what stands in the liquid it leaves so much free (cm). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "100"))
	float KeepsOff = 7.f;

	/** How ragged its rim is: 0, as round as the cold; 1, in tongues and bays of a hand's breadth and more. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Ragged = 0.6f;

	/** How much longer some floes of it stay than others (0: all of it as long as the cold said; 0.1: a tenth longer or shorter). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "0.9"))
	float Uneven = 0.09f;

	/** It bears whoever treads on it, where its liquid gets solid. Off: it is only drawn, and holds the waves. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma")
	bool bBears = true;

	/** How far what it bears with may be off what is seen of it (cm): boxes, each as large as the waves in it allow, and tilted as they lie. More: fewer of them. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.1", ClampMax = "5"))
	float Exact = 0.35f;

	/** How much steeper its waves look than they are, to the light alone: 1, no steeper. What moves is seen by its moving; a low swell that has set, and lies still, hardly is. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "10"))
	float Relief = 2.2f;

	/**
	 * What it is drawn in. None: the plugin's (ESomaLiquidSurface::Ice), in the pool's own look; its number "IceSets" is 1 for a liquid that gets solid and 0 for one that only gets thicker. Each point's colour says:
	 * red, how far it is frozen (1: as cold as can be); green, how far it is cracked, from sound to giving way; blue, whether it has been solid and is melting now. Its texture coordinates go by the metre, from the
	 * pool's corner; the second ones say when it set (in the world's own seconds; a time far off where it hasn't) and how high the wave stood there (cm).
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> Material;

	/** The pool it lies on. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	USomaLiquidComponent* GetPool() const { return Pool.Get(); }

	/** How much of the pool is solid now (cm2). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetArea() const { return Area; }

	virtual UBodySetup* GetBodySetup() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

private:
	/** What follows is for the pool alone, which has it done in each of its frames. */
	friend class USomaLiquidComponent;

	/** It is this pool's from now on, and there is none yet. */
	void Begins(USomaLiquidComponent& Of);
	/** Cold reaches the pool. Says whether any of it goes into it. */
	bool Takes(const FSomaCold& By);
	/** So much time goes by: it thaws, cracks, gives way. */
	void Goes(double Dt);
	/** The surface as it is now, before the pool stirs it and moves its waves on; and after that: where it is solid it is as it was, and where it is only cold it has moved as much less as it is thicker. */
	void Holds();
	void Keeps(double Dt);
	/** It is drawn as it is now. bLook: what the pool is drawn in has changed. */
	void Draws(bool bLook);
	/** There is none any more, and has been none for a while. */
	bool IsOver() const { return Has.Num() == 0 && Idle > 1.0; }
	/** What it has done is told, if it is time for that (Goes). Last of all that the pool does in a frame: whoever hears it may do anything to that, and take it out of the world with its ice. */
	void Says(double Now);
	/** How far it is frozen at a place of the pool's own (cm from its middle): 0 liquid, 1 as cold as can be. And whether it is solid there. */
	float FrozenAt(double U, double V) const;
	bool IsSolidAt(double U, double V) const;
	bool IsSolidPoint(int32 i) const { return (Is[i] & Solid) != 0; }
	/** How thick the pool's liquid is once it is so cold (0 to 1, as the pool's own is said). */
	float ThickAt(float Frozen) const { return Thickens[FMath::Clamp(FMath::RoundToInt32(Frozen * float(Colds)), 0, Colds)]; }

	/** What it is at each point of the pool's surface. */
	enum : uint8
	{
		/** It is solid. */
		Solid = 1,
		/** It has been, and melts. */
		Melts = 2,
		/** Cold has come into it since the last frame. */
		Chilled = 4,
		/** It has said that it cracks. */
		Cracked = 8,
		/** It is as cold as can be and yet only thick, for its liquid gets no harder. */
		Stiff = 16,
	};
	/** Its surface goes in squares of so many cells either way: only those that have some of it are gone through, and drawn. */
	static constexpr int32 Tile = 32;
	/** So many points each way have a say in how a point is drawn, so that its rim is seen as a round line. */
	static constexpr int32 Rounded = 2;
	/** What cold does to the liquid is known for so many steps of it. */
	static constexpr int32 Colds = 32;

	int32 TileAt(int32 I, int32 J) const { return FMath::Min(J / Tile, TilesY - 1) * TilesX + FMath::Min(I / Tile, TilesX - 1); }
	/** The floe that a point belongs to: a number from 0 to 1 that is that floe's own, and where its middle is (cm from the pool's middle). */
	double FloeAt(int32 I, int32 J, FVector2D& OutMiddle) const;
	/** There is no liquid at that point: the pool isn't there, or its floor is higher than its level. */
	bool IsDry(int32 i) const;
	/** Whether something stands so near that point that it is not to set there. */
	bool IsKeptOpen(int32 I, int32 J) const;
	/** What its liquid does in the cold, looked up once and again whenever the pool holds another. */
	void Knows();
	/** How far over the liquid it is drawn at a point (cm). */
	double LiftAt(double Here) const;
	/** Whether there is any at that rim of a square (-1, 0 or 1 along each way), so near that the next one shows some of it. */
	bool HasAtRim(int32 Which, int32 AlongX, int32 AlongY) const;
	/** False: there is nothing to be seen in it. */
	bool DrawTile(int32 Which);
	/** Its solid cells, as few boxes as cover them and follow its surface. */
	void Builds();
	/** The same, each box no further off its surface than that (cm). */
	void BuildsWithin(double Off, TArray<FKBoxElem>& To);
	/** So much of it does something, there: said a few times a second (USomaColds::OnIce). */
	void Does(ESomaIce What, int32 I, int32 J);
	/** What it looks like from above, in the log (soma.IceTrace 2). */
	void Maps(double Now) const;

	TWeakObjectPtr<USomaLiquidComponent> Pool;
	int32 NumX = 0;
	int32 NumY = 0;
	int32 TilesX = 1;
	int32 TilesY = 1;
	/** At each point: how far it is frozen (0 to 1), how much longer it stays so (s), what it is, and when it set (the world's seconds). */
	TArray<float> Cold;
	TArray<float> Stays;
	TArray<uint8> Is;
	TArray<float> SetAt;
	/** How high the surface was at each of them as the pool began this frame (cm). */
	TArray<float> Was;
	/** Which squares have any of it, which of those have some that rides on the waves, which have changed since they were drawn, and which are drawn now. */
	TSet<int32> Has;
	TSet<int32> Rides;
	TSet<int32> Changed;
	TSet<int32> Made;
	/** Whether its liquid gets solid, how readily it takes the cold, and for each step of cold how thick it is (as the pool's own thickness) and how much sooner that ends a wave than what it is by itself (a second). */
	bool bHardens = true;
	float Readily = 1.f;
	float Thickens[Colds + 1] = {};
	float Slows[Colds + 1] = {};
	int32 KnowsLook = -1;
	float KnowsThick = -1.f;
	/** The pool's surface as it was when it was last drawn (USomaLiquidComponent::GetSurfaceStamp). */
	uint32 DrawnStamp = 0;
	/** How fast it melts, as the last cold said (s from solid to liquid). */
	float ThawsIn = 2.5f;
	float Area = 0.f;
	double Idle = 0.0;
	/** The wind of what brings the cold (FSomaCold::Ruffles): how many puffs of it are still to come, and where. */
	double Puffs = 0.0;
	FRandomStream Wind;
	bool bSolidChanged = false;
	double BuiltAt = -1.e9;
	FBox Boxes = FBox(ForceInit);
	/** What it has done and not said yet: for each of ESomaIce, the sum of where, of how many points; when it last said so; and whether it is to in this frame. */
	FVector SumAt[3] = {};
	int32 SumOf[3] = {};
	double SaidAt = -1.e9;
	bool bSays = false;

	UPROPERTY(Transient)
	TObjectPtr<UBodySetup> Bears;

	/** What it is drawn in: Material, or the plugin's with the pool's look on it. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Wears;
};
