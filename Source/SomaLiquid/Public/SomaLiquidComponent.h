#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"
#include "SomaCold.h"
#include "SomaLiquids.h"
#include "SomaLiquidWash.h"
#include "SomaLiquidComponent.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UProceduralMeshComponent;
class USomaFluidComponent;
class USomaLiquidAsset;
class USomaLiquidOutlineComponent;
class USomaPoolIceComponent;

/**
 * Experimental. A pool of liquid: a level surface inside a rectangle, a circle or any outline, so deep.
 *
 * - Its surface is a field of heights that carries waves. What stands in the surface stirs it: where something comes into it the liquid is heaped up round it, where it leaves the
 *   liquid is drawn down, so whoever wades pushes a bow wave and trails a wake, and what falls in throws a ring. bDraws draws it, with Material. Every pawn stirs it (as round as its
 *   capsule is), and so does whatever physics moves; it is told of anything else (GoesThrough).
 * - Whoever walks in it is wet with it up to where it stands on them (the world's loose liquid shows that: USomaFluidComponent).
 * - Loose liquid (USomaFluidComponent) that falls into it is the pool's: a ring goes out from there.
 * - The liquid may be thick, like honey (Thick, Preset, Liquid).
 * - Cold that reaches it freezes it (FSomaCold): frost first, and then ice that whoever comes up to it can walk on, until it thaws (USomaPoolIceComponent).
 *
 * A plugin that has bodies of its own knows more of who is in it, and can have them borne up and slowed by it, hold their breath under it,
 * bring liquid up on their skin and drip (SetClassToMake).
 *
 * The pool itself is not a volume of liquid: nothing in it flows, the level does not rise by what is put in, and only the surface is drawn (what is seen under it is the surface
 * material's doing: a solid one hides it, the engine's water shading shows it dimmer the deeper it is). The pool is where its component is (its level is the component's height):
 * moved, it goes along with its waves, so a level can be raised and let down.
 *
 * Ticks last in the frame (after everybody's poses are final).
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Liquid Pool"))
class SOMALIQUID_API USomaLiquidComponent : public USceneComponent, public ISomaChills
{
	GENERATED_BODY()

public:
	USomaLiquidComponent();

	/**
	 * Makes a pool on Owner: its surface at InMiddle, turned Yaw degrees about the upright, reaching InHalfSize to
	 * either side of the middle along its own two level axes, InDepth deep. Null if Owner is.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static USomaLiquidComponent* Pour(AActor* Owner, FVector InMiddle, float Yaw, FVector2D InHalfSize, float InDepth, UMaterialInterface* InMaterial = nullptr);

	/**
	 * Experimental. Spills a film of a liquid on a floor (bLies): about InMiddle, which is on the floor, reaching InHalfSize to either side along its own x and
	 * y, lying as Lies is turned (level: a yaw alone; on a floor that slopes: as the floor does), with an edge that wanders in by up to InWanders (cm; Shape: which of the
	 * outlines so made). A slick of oil: whoever sets foot on it has next to no grip there, and what lies in it comes out black with it. Of glue: what
	 * rests on it sticks. InThick: how thick it lies (cm). Null if Owner is.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static USomaLiquidComponent* Spill(AActor* Owner, FVector InMiddle, FRotator Lies, FVector2D InHalfSize, ESomaLiquidPreset Of = ESomaLiquidPreset::Oil, float InWanders = 24.f, int32 Shape = 0,
		float InThick = 1.f);

	/** How far the pool reaches to either side of its middle, along its own x and y (cm). The surface is level whatever way the component is tipped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "5"))
	FVector2D HalfSize = FVector2D(200.0, 200.0);

	/** Round, and not square: it is the circle (or the ellipse) that fits HalfSize. Waves are thrown back by its edge, and what is beside that is not in it. Any other shape: SetShape. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bRound = false;

	/**
	 * A pool of any other shape (C++), within HalfSize. Inside is asked for every point of its surface, once and again whenever that is laid
	 * out anew: how far within the pool the place is, seen from above, cm. Below 0: it is beside the pool, in whatever that is let into (how
	 * far beside says where between two points its edge is). At is in the world, on the surface at rest. With a shape, bRound is not
	 * read. Nothing (nullptr): it is square again, or round.
	 */
	void SetShape(TFunction<double(const FVector& At)> Inside);

	/** How deep it is (cm): from the surface down to its floor. What lies on the floor is in it; what is more than 12 cm under the floor is not (the room below). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1"))
	float Depth = 60.f;

	/**
	 * Experimental. A film on the ground, and no pool: it lies as the component is turned, so that on a floor that slopes its surface does too (nothing in it runs
	 * down), whatever stands on that floor has it under its soles, and loose liquid that falls on it lies on it and is not taken in. For a Depth of a
	 * cm or so. Off: a pool, level whatever way the component is tipped.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bLies = false;

	/**
	 * Experimental. A film (bLies) takes in the loose liquid that comes down on it, as a pool does: a drop is gone as it touches the film, which rings there. Off, as it comes: the drops stay and lie on it. That shows them as pale lumps on a film of a dark liquid, where
	 * many come down in one place.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (EditCondition = "bLies"))
	bool bTakesIn = false;

	/** Experimental. So far its edge wanders in from HalfSize (cm), or from the edge of its circle or shape (bRound, SetShape), and thins out to nothing there: outside it is dry floor. 0: the straight edge of a pool with walls round it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "200"))
	float EdgeWanders = 0.f;

	/** Which of the outlines so made it has: any number. A film (bLies) also has the patches of its sheen in other places by it, so that several that lie side by side don't all look the same. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	int32 EdgeShape = 0;

	/**
	 * Experimental. A film looks so thick (cm), whatever its Depth is: the thinner, the further one sees into it, and the less its own colour hides of the floor under
	 * it. A film lies a cm over its floor at the least, or that would come through it; and oil a cm thick is black, like a hole in the floor. 0: as thick as it lies.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float LooksThick = 0.f;

	/** Experimental. The shimmer on a film (bLies) that shows some metres away, however thin the film looks. As it comes there is none but that of the liquid's own look. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaFilmSheen Sheen;

	/** How far apart the points of its surface are (cm). Made larger if the pool would need more than 256 either way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "50"))
	float CellSize = 5.f;

	/**
	 * How fast waves cross it (cm/s): one pace for all of them, whatever their length. 0: as fast as real ones go that a body stirs up in liquid of this Depth (GetWaveSpeed), 91 to 97 cm/s from 14 cm on. In a liquid as thick as oil, glue or honey no
	 * wave runs, and this says how fast a dent closes, by its square; there 0 comes to 150 cm/s, and to less in a layer less than 23 cm deep. A number of your own goes for any liquid. Two or three times as fast as real ones waves still look like water,
	 * but like less of it than there is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "600"))
	float WaveSpeed = 0.f;

	/** How fast waves cross it now (cm/s): WaveSpeed, or where that is 0 what it comes to in a liquid so deep and so thick. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetWaveSpeedNow() const;

	/**
	 * How fast waves of such a length go over water so deep (both in cm), in cm/s. The deeper, the faster, but no more so once it is half as deep as they are long: 60 cm long they go at 67 cm/s in 5 cm of water, at 86 in 10, and at 97 in half a
	 * meter as in ten. (The square root of 981 times the depth, which stands in many books, goes for waves that are some twenty times as long as the water is deep: 440 cm/s over 2 m, for a wave of 40 m.)
	 */
	UFUNCTION(BlueprintPure, Category = "Soma")
	static float GetWaveSpeed(float Deep, float Long = 60.f);

	/** How fast waves die away (per second). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "10"))
	float Calms = 0.6f;

	/** How far the surface is moved where something comes into it or leaves it (cm). 0: bodies do not stir it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "20"))
	float Stirs = 4.5f;

	/**
	 * How thick the liquid is: 0, like water; 1, like thick honey. A thick liquid
	 * - holds back what moves through it much harder (Drag times 1 + 7 Thick) and bears a little more of it;
	 * - carries no waves: a ripple dies at once, and what a body has heaped up or drawn down levels slowly
	 *   (a hollow half a metre across in a second or two at 1), and it is drawn up after a part that leaves it;
	 * - clings: skin that has been in it stays wet, and goes on shedding, 1 + 5 Thick times as long;
	 * - comes off the skin in fewer, larger drops that creep (a tenth as fast at 1), hang for seconds, and let
	 *   themselves down on a thread before they fall.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Thick = 0.f;

	/**
	 * Which liquid it holds: one of the plugin's (Water, Pearl, Oil, Syrup, Honey, Glue, Iridescent, Slime, Cheese, Alabaster, Quicksilver), Custom
	 * for the description in Liquid, or ByThickness for a liquid as thick as Thick says, drawn in the materials set here (as
	 * a pool was before liquids had descriptions), and with no Material set, as clear as water. With a preset or a description:
	 * - the pool is as thick as a liquid that hard to shear (USomaLiquids::ThicknessOf), for all that Thick does;
	 * - what leaves it as loose liquid moves by the description's numbers;
	 * - and every material below that is not set is the plugin's, with the liquid's look: the surface, the loose
	 *   liquid, the film on wet skin and the coat over a head, the drops. A material that is set is used as it is.
	 *   (To have no film on wet skin, turn bLeavesFilm off in the description.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	ESomaLiquidPreset Preset = ESomaLiquidPreset::ByThickness;

	/** The liquid, when Preset is Custom. Numbers changed here while the game runs show at once. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaLiquid Liquid;

	/** Experimental. A liquid saved as a file, picked from the list of them. While one is set here the pool holds that one, whatever Preset and Liquid say. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<USomaLiquidAsset> LiquidAsset;

	/** The liquid it holds as it is now: the preset's, the description's, or what its thickness makes it. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	FSomaLiquid GetLiquid() const;

	/** Draws the surface. Off: the game draws its own, from GetSurfaceHeight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bDraws = true;

	/**
	 * What the surface is drawn with. It is seen from above, and should be two-sided. Each point's colour says:
	 * red, how fast the surface is moving there (foam); green, how high it stands (0.5 at rest); blue, how much of
	 * that point something is standing in. Its texture coordinates go by the metre.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> Material;

	/**
	 * What comes up out of it brings liquid along, which is then the world's loose liquid (USomaFluidComponent;
	 * one is made if the world has none). Off: nothing leaves the pool but the old drops (bDrips).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bLoose = true;

	/**
	 * How thick a coat skin brings up out of it at the most (cm). A thin liquid brings far less than this (water a
	 * few hundredths of a cm, by how fast the skin comes up); a thick one brings this much. A whole body's skin is
	 * about 1.6 m2: 0.25 cm of that is four litres, and three quarters of what the world's loose liquid may be as
	 * it comes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "2"))
	float CoatsAtMost = 0.25f;

	/** What the loose liquid is drawn with. None: with DropMaterial. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> LooseMaterial;

	/** What the drops are drawn with. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> DropMaterial;

	/**
	 * What wet skin is drawn over with: a film a hair's breadth off the skin, drawn while any of the skin is wet.
	 * The red of each point's colour says how wet the skin is there (0 dry, 1 just out): the material shows itself
	 * by that (a see-through, glossy one: its opacity from the red). None: no film is drawn.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> WetMaterial;

	/**
	 * What the other meshes of a body are drawn over with where they are wet: those that follow the body's pose
	 * and have bones of their own (a head whose skin is its own mesh's, which the body's skin model does not
	 * cover). Each is given an instance of it as an overlay material, on the sections it draws solid (not on
	 * lashes and other cards cut out of their faces), with one scalar parameter, `Wet`: how wet that mesh is, 0
	 * to 1, the whole of it alike (found from where its own bones are). It must be usable on skeletal meshes.
	 * None: such meshes show no wetness, and a film on the body's skin ends where they begin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TObjectPtr<UMaterialInterface> WetOverMaterial;

	/**
	 * Experimental. A mesh of the body that is wetted under a coat over the whole of it (a head that is a mesh of
	 * its own) is shown wet where it has been under, and dry where it has not. Off: the whole of it is shown
	 * alike, as wet as the share of it that has been under, as it was.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bWetByPlace = true;

	/** Experimental. How readily it freezes when cold reaches it (FSomaCold): 1, as its liquid does (FSomaLiquidBehaviour::Freezes, Hardens and SlipsCold: whether to slippery ice, to something that bears as a floor does, or no further than to a thicker liquid); 2, twice as fast; 0, not at all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "10"))
	float Freezes = 1.f;

	/** Experimental. The ice that it gets: how that stands, how long before it gives way it cracks, what it is drawn in. None: USomaPoolIceComponent, as it comes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	TSubclassOf<USomaPoolIceComponent> IceClass;

	/** Its ice; none while there is none on it. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	USomaPoolIceComponent* GetIce() const { return Ice; }

	/** How far it is frozen at a place, seen from above: 0, liquid; 1, as cold as can be, and so solid if its liquid hardens. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetFrozen(FVector At) const;

	/** Whether there is solid ice on it at a place, seen from above. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool IsSolid(FVector At) const;

	/** Cold reaches it (ISomaChills): what of its surface is in there freezes. */
	virtual bool Chill_Implementation(const FSomaCold& Cold) override;

	/** Whether a place is within its edges, seen from above. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool IsOver(FVector At) const;

	/** How high its surface stands at a place (world z), waves and all. Its level at rest where the place is not over it. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetSurfaceHeight(FVector At) const;

	/** Whether a place is in the liquid: within its edges, under its surface, over its floor. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool IsUnder(FVector At) const;
	/** Whether any place in the box may be in the liquid, going by its sides and its bottom: if not, IsUnder says no to every one of them. For whoever has thousands of places to ask about. */
	bool MayHold(const FBox& Box) const;

	/** What is drawn of its surface, and a count that goes up each time its shape changes: for whatever shows it a second time (USomaLiquidMirrors). None before it is first drawn. */
	UProceduralMeshComponent* GetDrawnSurface() const { return Surface; }
	uint32 GetSurfaceStamp() const { return SurfaceStamp; }

	/** What a world's loose liquid calls this pool's, for whatever takes some of it out of the pool (its number there: USomaFluidComponent::AddParticle, Pour). */
	int32 GetLooseLiquid(USomaFluidComponent* Fluid) { return LooseKindIn(Fluid); }

	/**
	 * Moves its surface by Height (cm; below 0 down) at a place, falling off to nothing Radius away, and the other
	 * way in a ring round that, so that as much goes up as down: a game's own splash.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Disturb(FVector At, float Height, float Radius);

	/**
	 * Experimental. A place in the world draws the liquid to itself, as the moon draws a tide: the surface rises into a low dome on that side of the pool, by up to Height (cm, 30 at the most) at its top and Across (cm) wide, and sinks
	 * everywhere else by what that takes. The dome lies within the edge, so nothing runs over. It follows the place as that moves. Waves run on it as before, so the liquid takes its own time for each change:
	 * raise Height slowly for a creep. Said once it holds until it is said otherwise; Height 0 lets the surface go level again. Ice isn't drawn anywhere.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void DrawTo(FVector Toward, float Height, float Across = 110.f);
	/** How high that dome is asked to be (cm; 0: the liquid is drawn nowhere). */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetDrawnTo() const { return DrawnHeight; }

	/**
	 * A drop of loose liquid falls into it there, so fast (cm/s): it pushes the surface down a little, the further the faster it comes. Where the liquid is too thick to flow back as fast as a stream of drops comes down
	 * on it (glue, or water that is about to freeze), those lie down on what is there already: the thicker it is, the less deep they dig. In water the pit under a stream is 15 cm deep at the most.
	 */
	void FallsIn(FVector At, float Fast);
	/** Whether loose liquid is in the pool: under its surface, or, with bTakesIn, a drop with a radius of Wide (cm) that touches the film. */
	bool HasTaken(const FVector& At, double Wide) const;

	/**
	 * Something goes through its surface that it doesn't find by itself, such as a creature that is no pawn: a rod with round ends, from A to B, so wide from its middle, which goes up at so much (cm/s;
	 * below 0: down) where the surface cuts it. Told anew in each frame, for as long as it does. It stirs the surface as whoever the pool finds does, and telling of one of those as well changes nothing of that.
	 * And if it is fast it takes the liquid beside it along, which heaps up round what goes in and sinks round what comes out. (With Stirs at 0: nothing.) USomaSplashComponent tells of all that it sees.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void GoesThrough(FVector A, FVector B, float Radius, float Rises);

	/** How much liquid has left it on what came up out of it, in all (cm3). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetLoosed() const { return Loosed; }

	/** How far from its level the surface stands at the most now (cm). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetSwell() const { return Swell; }

	/**
	 * Experimental. Who and what is at its surface: within a metre of it, or further off where frames are long, so that nobody comes to it from beyond that before the next one. Of all that physics moves, of whoever walks
	 * (a pawn, by what it moves as) and of every character's mesh, but nothing of the pool's own actor. It looks for them in every frame. So whoever goes by this knows of something in the frame in which it goes in at the
	 * latest, however fast it comes and however close by it was let go, and not half a second later. Nobody is at the surface of a film (bLies).
	 */
	const TSet<TWeakObjectPtr<UPrimitiveComponent>>& GetAtSurface() const { return AtSurface; }

	/**
	 * How long its work took in the last frame, on the game thread (ms). Not counted: the body working out its
	 * skin, which it does once a frame in any case and does when the pool asks for it if the pool asks first.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetCostMs() const { return float(CostMs); }

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

	/** Which class Pour and Spill make one of (none: this one): for a plugin, or a game, whose pools do more than this. */
	static void SetClassToMake(TSubclassOf<USomaLiquidComponent> Class);
	static TSubclassOf<USomaLiquidComponent> ClassToMake();

protected:
	/**
	 * What follows is for a class made on top of this one, in a plugin or a game that has bodies of its own.
	 *
	 * Looks for who and what may come into it: twice a second, and at once when somebody comes to its surface who wasn't there when it last looked. Here: every pawn that is near, and what physics moves.
	 */
	virtual void FindBodies();
	/** In each frame, before its waves are worked out: how much of its surface each of them covers now (Covers). Here that is all; whoever walks in it is wet with it as far up as they are under. */
	virtual void TendBodies(double Dt);
	/** After its waves: what of them is wet, what drips off them, and (once it has been drawn) how that looks. Here: nothing. */
	virtual void SoakBodies(double Dt) {}
	virtual void DripBodies(double Dt) {}
	virtual void DrawBodies() {}
	/** It is no more than a film (Spill): what comes into it is neither borne up nor held back by it. */
	virtual void LiesFlat() {}
	/** How many are known to be near it, and how many drops hang on them: for saying so. */
	virtual FIntPoint HowMany() const { return FIntPoint(Stands.Num(), 0); }
	/** So much of its surface is covered by what stands in it: a round about a place of its own (cm; Locate). */
	void Covers(double U, double V, double Round);

	struct FStands
	{
		TWeakObjectPtr<UPrimitiveComponent> Is;
		bool bPawn = false;
	};
	TArray<FStands> Stands;
	/** Every pawn that is near, by what it moves as: ice leaves that much room round whoever stands in the liquid. */
	TArray<TWeakObjectPtr<UPrimitiveComponent>> Walkers;
	double WettedAt = -1.e9;

	struct FGoes
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		double Radius = 0.0;
		double Rises = 0.0;
	};
	/** What it has been told of since its last frame (GoesThrough): how much of its surface that covers; and what comes of how fast it goes. */
	TArray<FGoes> Goes;
	void TendGoes();
	void Heave(double Dt);

	/** Looks who is at its surface in this frame (GetAtSurface). Whether somebody is who wasn't when it last looked round itself (Met). */
	bool LooksAtSurface(double Dt);
	TSet<TWeakObjectPtr<UPrimitiveComponent>> AtSurface;
	TSet<TWeakObjectPtr<UPrimitiveComponent>> Met;

	bool Prepare();
	void Place();
	void Stir();
	void Wave(double Dt);
	void Draw();
	/**
	 * What comes up out of the liquid brings a coat of it along: so much skin (cm2) at a place, facing a way, that comes
	 * at a pace (cm/s). It is owed to the loose liquid, and let go as a particle of it whenever a particle's worth is.
	 * On and Vertex: the mesh whose skin that is, and the vertex at the place, on which the particle is then laid
	 * (USomaFluidComponent::AddLying).
	 */
	void BringsUp(float& Owes, float Area, const FVector& Where, const FVector& Faces, const FVector& Going, const USkinnedMeshComponent* On = nullptr, int32 Vertex = INDEX_NONE);
	/** Whether what it wets is shown by a map of that mesh (in the plugin's own look, with no material of the game's for it). */
	bool ShowsByMap(const UMaterialInterface* Own) const;
	/**
	 * The lowest that anything is still in the pool: a little way under its bottom. (What lies on the bottom is
	 * pressed a little way into it, and skin there is no less under the liquid for that. What is further under
	 * is somewhere else: the room below.)
	 */
	double LowestIn() const { return Middle.Z - Falls - double(Depth) - 12.0; }

	/** Where a place is on it, seen from above, in its own two axes from its middle (cm). Whether that is over (or in) the pool. */
	bool Locate(const FVector& At, double& OutU, double& OutV) const;
	/** How far over (or under) its middle at rest its surface is at a place of its own (cm): its waves, how it lies, and that it ends where its edge does. */
	double SurfaceAt(double U, double V) const;
	/** The same, for whoever asks what is in it: nothing is in a film that is frozen there. */
	double HeightAt(double U, double V) const;
	/** How far over (or under) its middle its surface comes to rest at a place of its own (cm): without its waves, and without what anybody has heaped up or drawn along. */
	double RestsAt(double U, double V) const;
	/** Whether there is solid ice on it at a place of its own (cm from its middle); how far it is frozen there; and whether something that high there (world z) is on top of that ice, and so not in the liquid. */
	bool IsSolidAt(double U, double V) const;
	float FrozenAt(double U, double V) const;
	bool IsOnIce(double U, double V, double Z) const { return Ice && IsSolidAt(U, V) && (bLies || Z > Middle.Z + SurfaceAt(U, V) - 3.5); }
	/** What its liquid does; and how thick that is at a place of its own (0 to 1, as ThickNow), which cold changes. */
	FSomaLiquidBehaviour Behaves() const;
	float ThickAt(double U, double V) const;
	/** Where its edge is, once, for the points of its surface. */
	void DrawEdge();
	/** What so many values, one for each point of the surface, come to at a place between those. */
	double Between(const TArray<float>& Of, double U, double V) const;
	/** Whether a point of its surface is pool, and not what the pool is let into. */
	bool IsPool(int32 Point) const { return Within.Num() == 0 || Within[Point] > 0.f; }
	/** Works out which of its points are pool (bRound, SetShape). */
	void LayOut();

	/** Its ice (GetIce), made when cold first reaches it and gone soon after the last of it has thawed. */
	friend class USomaPoolIceComponent;
	UPROPERTY(Transient)
	TObjectPtr<USomaPoolIceComponent> Ice;
	int32 IceLook = -1;
	/** The look with which the world's loose liquid has heard of this one, if that leaves a coat with a thickness. */
	int32 CoatLook = -1;
	void DropIce();

	bool bReady = false;
	/** Nothing is stirred in the first frame: what stands in it then has not come into it. */
	bool bSettled = false;
	FVector2D PreparedHalf = FVector2D::ZeroVector;
	float PreparedCell = 0.f;
	bool bPreparedRound = false;
	/** The shape it was given (SetShape), if any. */
	TFunction<double(const FVector& At)> ShapedBy;
	double HalfX = 200.0;
	double HalfY = 200.0;
	/** Where it is: its middle (on the surface at rest), its two level axes. */
	FVector Middle = FVector::ZeroVector;
	FVector AxisX = FVector::ForwardVector;
	FVector AxisY = FVector::RightVector;
	/** How it lies (bLies): by how much its surface rises for each cm along the one and the other; and how much higher than its middle its highest corner so is. */
	double SlopeX = 0.0;
	double SlopeY = 0.0;
	double Falls = 0.0;
	/** Its surface: so many points either way, so far apart; how high each stands over the level and how fast it is rising; how much of each something stands in, now and a frame ago. */
	int32 NumX = 0;
	int32 NumY = 0;
	double StepX = 5.0;
	double StepY = 5.0;
	TArray<float> High;
	/** How far under the level each point is because its edge is there (none: it has a straight one). */
	TArray<float> Edge;
	FVector4 PreparedEdge = FVector4(0.0, 0.0, 0.0, 0.0);
	FVector2D DrawnSlope = FVector2D::ZeroVector;
	TArray<float> Rising;
	TArray<float> In;
	TArray<float> InBefore;
	TArray<float> Scratch;
	TArray<float> Scratch2;
	/** How far within the pool each of those points is, cm; below 0: beside it. None at all: every one of them is pool, which is as square as they are. */
	TArray<float> Within;
	float Swell = 0.f;
	/** (DrawTo) What draws its liquid, how high and how wide; the place of its own where the top of that is by now; and how high each point would rest for it. */
	FVector DrawnToward = FVector::ZeroVector;
	float DrawnHeight = 0.f;
	float DrawnAcross = 110.f;
	TOptional<FVector2D> DrawnAt;
	TArray<float> Leans;
	/** Works that out for this frame. False: nothing draws it, and it rests level. */
	bool LeansNow(double Dt);
	double CostMs = 0.0;
	/** For soma.LiquidTrace: what each part of the work took since it was last said, over how many frames. */
	double PartMs[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
	double PartMost = 0.0;
	/** How long the bodies took to work out their skin when asked for it, this frame and since it was last said. */
	double SkinMs = 0.0;
	double PartSkinMs = 0.0;
	double PartSaidAt = 0.0;
	int32 PartFrames = 0;
	/** Its surface is flat and at rest, and was drawn so. */
	bool bStill = true;
	bool bDrawnStill = false;
	double FoundAt = -1.e9;
	float Loosed = 0.f;

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Surface;

	/**
	 * The liquid as it was last found to be (Preset, Liquid), a count that goes up each time that changes, how
	 * thick it is to the pool, and what the pool is drawn in this frame: the materials set on it, or the plugin's
	 * with the liquid's look.
	 */
	void Resolve();
	/** The look that its surface is drawn with: a film's, by how thick that is to look, and with its sheen. */
	FSomaLiquidLook ShownLook() const;
	/** Where on the material's pattern of ripples and sheen a point of its surface lies (m): the texture coordinates of it, and of the ice on it. */
	FVector2D PatternAt(int32 I, int32 J) const;
	int32 LooseKindIn(USomaFluidComponent* Fluid);
	/** Preset; Custom while the liquid is a file's, or no more than a thickness, with no material to draw it in. */
	ESomaLiquidPreset Which() const;

	UPROPERTY(Transient)
	FSomaLiquid Told;

	bool bTold = false;
	bool bToldShallow = false;
	float ToldThin = 1.f;
	FSomaFilmSheen ToldSheen;
	int32 LookStamp = 0;
	float ThickNow = 0.f;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> UsedSurface;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> UsedDrop;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> UsedWet;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> UsedWetOver;

	TWeakObjectPtr<USomaFluidComponent> LooseTo;
	int32 LooseNumber = INDEX_NONE;
	int32 LooseStamp = -1;

	bool bSurfaceMade = false;
	uint32 SurfaceStamp = 0;
	TArray<FVector> Corners;
	TArray<FVector> Normals;
	TArray<FColor> Colours;

#if WITH_EDITORONLY_DATA
	/** What it shows of itself while the world is edited, and nothing plays: its surface, and how deep it is. */
	UPROPERTY(Transient)
	TObjectPtr<USomaLiquidOutlineComponent> Outline;
#endif
};
