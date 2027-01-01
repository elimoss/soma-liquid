#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "SomaCold.h"
#include "SomaFluidPatch.h"
#include "SomaLiquidWash.h"
#include "SomaLiquids.h"
#include "Templates/SubclassOf.h"
#include "SomaFluidComponent.generated.h"

class UInstancedStaticMeshComponent;
class USomaFluidSurfaceComponent;
class USomaLiquidComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UTexture2D;
class USkinnedMeshComponent;

/** What the loose liquid has pushed somebody or something with in a frame (USomaFluidComponent::OnPushed). */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaLiquidPush
{
	GENERATED_BODY()

	/** Whose body it is, or whose thing; and the mesh that has its physics. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TObjectPtr<AActor> Body = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TObjectPtr<UPrimitiveComponent> Mesh = nullptr;

	/** Of a mesh of many instances: which of them (-1: it is no such mesh). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Item = INDEX_NONE;

	/** The parts of it that were pushed, each by the bone of its physics body (no name: it is all of one piece), the one pushed hardest first; and in the same order what each of them got (kg cm/s, as physics takes an impulse). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TArray<FName> Bones;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TArray<FVector> Impulses;

	/** All of those together. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector Impulse = FVector::ZeroVector;

	/** How much of that came quicker than somebody can take a step against it (kg cm/s): all of what a thrown orb brings, and the beginning of a jet. The rest is a push that goes on. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector Blow = FVector::ZeroVector;

	/** Of the part that was pushed hardest: where (the world), and about how fast the liquid came at it (cm/s). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector At = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Came = 0.f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSomaPushEvent, const FSomaLiquidPush&, Push);

/** What a thrown orb has struck (USomaFluidComponent::Throw): a body, or what is solid about it. */
USTRUCT(BlueprintType)
struct FSomaOrbStruck
{
	GENERATED_BODY()

	/** The orb: its number, as Throw gave it, the name it was thrown under, the number of its liquid, and who threw it. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Orb = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FName Kind;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	int32 Liquid = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TObjectPtr<AActor> By = nullptr;

	/** The actor whose body it struck: its skin, what it wears, or a sheet drawn close over it. None: the level, or a thing. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TObjectPtr<AActor> Body = nullptr;

	/** What most of it struck: a mesh of that body, or a thing or a piece of the level, a floor as well as a door. None: liquid, a pool or another orb; or a sheet that is drawn afresh in each frame. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TObjectPtr<UPrimitiveComponent> Mesh = nullptr;

	/** The part of the body that most of it struck, by the bone of its physics body; and every part it struck, that one first. */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FName Bone;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	TArray<FName> Bones;

	/** Where (the middle of the places where it touched, in the world), which way the surface faces there, and how the orb came (cm/s). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector At = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector Faces = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	FVector Going = FVector::ZeroVector;

	/** How much of it was stopped there so far, by what it struck or behind what of it was: as a share of the orb (1: all of it), and in cm3. (How much of that stays there is the liquid's own affair: most of a glue, half of an oil.) */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Share = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Volume = 0.f;

	/** How long it had flown when it struck, and how long ago that was (s, by the liquid's own clock). */
	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Flew = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Soma")
	float Since = 0.f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSomaOrbEvent, const FSomaOrbStruck&, Struck);

/** Where some of the liquid lies against something solid (USomaFluidComponent::FindTouch). */
struct FSomaLiquidTouch
{
	/** The place on it, which way it faces there and how it goes (the world; cm/s); and how far that is from the place that was asked about (cm). */
	FVector At = FVector::ZeroVector;
	FVector Faces = FVector::UpVector;
	FVector Going = FVector::ZeroVector;
	float Off = 0.f;
	/** The actor whose body it is: its skin, what it wears, or a sheet drawn close over it. None: the level, or a thing. */
	TWeakObjectPtr<AActor> Body;
};

struct FSomaFluidState;

/** Which of somebody's skin is about a place that goes with them, as a sole or a palm: as it was found the first time that it was looked at (USomaFluidComponent::GetWetOn). */
struct FSomaSkinAbout
{
	struct FOn
	{
		TWeakObjectPtr<const USkinnedMeshComponent> Mesh;
		/** As many vertices as the mesh had then; INDEX_NONE: it has yet to be gone through. */
		int32 Of = INDEX_NONE;
		TArray<int32> Vertices;
	};
	TArray<FOn, TInlineAllocator<2>> On;
};

/**
 * Experimental. The loose liquid of a world: all of it that is not lying in a pool. A real simulation of the
 * liquid's volume, as particles of one size that each stand for their share of it, by the equations a liquid goes by:
 * its weight, its pressure (which holds it together as hard as it keeps it from being pressed together), how hard it is
 * to shear, and the pull of its surface. Nothing in it is a drop, a stream, a sheet or a thread: liquid that is
 * poured runs, spatters, gathers, hangs, draws out into strands and falls by what its particles do, water quickly
 * and honey slowly. It is worked out on the graphics chip (soma.FluidGpu), and on the processor where there is none
 * to do it.
 *
 * What is solid to it is found by itself, every frame, round where the liquid is:
 * - the skinned meshes of whoever walks about (every pawn's, and those that are tagged LiesOnTag), posed here on the CPU at
 *   a coarse level of detail, the parts of them that are drawn solid. A plugin with bodies of its own brings those as they
 *   are, with flesh that swings and clothes that are fitted (FindSkins);
 * - everything else by its collision, as the engine has it: boxes, balls, capsules and hulls of any component
 *   that stops a physics body (static meshes, the bodies of other skeletal meshes), and the triangles of a mesh
 *   that is solid as it is drawn. Things that move carry the liquid on them along.
 *
 * Liquid comes into it from a pool, off what leaves the pool (USomaLiquidComponent, bLoose), from a spout
 * (USomaSpoutComponent), or from a game (Pour). It goes out of it into any pool it falls into. There is only so
 * much of it at a time (MostParticles): when room is needed, liquid that has lain still on the ground longest
 * goes first.
 *
 * One of these serves a world: Of() finds it, or makes it on an actor of its own, and a pool or a spout does that
 * by itself. Put one in a level to set its properties there.
 *
 * Ticks last in the frame, after the bodies' poses are final and after the pools.
 */
UCLASS(ClassGroup = (Soma), Blueprintable, meta = (BlueprintSpawnableComponent, DisplayName = "Soma Loose Liquid"))
class SOMALIQUID_API USomaFluidComponent : public UActorComponent, public ISomaChills
{
	GENERATED_BODY()

public:
	USomaFluidComponent();

	/** The loose liquid of a world: the one there is in it, or (bMake) one made on an actor of its own. */
	UFUNCTION(BlueprintCallable, Category = "Soma", meta = (WorldContext = "WorldContext"))
	static USomaFluidComponent* Of(const UObject* WorldContext, bool bMake = true);

	/** Which class Of makes one of (none: this one), and any part of this plugin that makes one: for a plugin, or a game, whose liquid does more than this. */
	static void SetClassToMake(TSubclassOf<USomaFluidComponent> Class);
	static TSubclassOf<USomaFluidComponent> ClassToMake();

	/** Every loose liquid of a world: that one, and those that are by themselves (bByItself). For whoever goes by what lies on somebody, whichever it has come from. */
	static TArray<USomaFluidComponent*, TInlineAllocator<4>> AllOf(const UObject* WorldContext);

	/**
	 * How far apart its particles lie at rest (cm): each stands for that much liquid cubed, and nothing finer than
	 * that is in it. Smaller is finer and costs more: half the size is eight times the particles for the same
	 * liquid. Read when the first liquid comes into it. (0.4 is fine enough to be looked at from near. Under 0.3 is for
	 * looking at a little liquid closely: finer liquid needs more steps for the same time, so MostSteps has to be
	 * raised with it, or it runs slow. 3 and more are for what comes by the bucketful: a jet as thick as an arm.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.05", ClampMax = "6"))
	float ParticleSize = 0.6f;

	/** No more particles than this at a time (and, of those at rest, MostAtRest besides). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "100", ClampMax = "200000"))
	int32 MostParticles = 24000;

	/**
	 * Experimental. So many particles may lie at rest besides (bRestsUnseen, bRestsSeen), and cost next to nothing: up to so many don't count toward MostParticles, and puddles stay where they are
	 * while new liquid comes. When somebody comes to some of it that is worked out again, and there may be as many as both together until it is at rest once more: nothing goes to
	 * make room for that, so none vanishes from under anybody. 0, as it comes: what rests counts as what moves does.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "200000"))
	int32 MostAtRest = 0;

	/**
	 * Experimental. This is not the world's loose liquid but some of its own: a creature's, whose particles may be larger than those of what is poured and
	 * thrown about it. Of() passes it over, so no pool and no spout lets its liquid into it. Set it before the component is registered.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bByItself = false;

	/**
	 * The most steps the liquid takes in a frame. It takes as many as it needs for none of it to go further in one than
	 * four of its particles are wide, one or two while it is slow, and more where it falls or is thrown; they are most
	 * of what it costs. Fewer are cheaper, and quick liquid is worked out more coarsely (thick liquid thrown at a wall
	 * spreads a tenth less at six widths a step, a fifth less at eight): in play two, four and eight look nearly the same.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "16"))
	int32 MostSteps = 4;

	/**
	 * Experimental. While no more than so large a share of the particles would go too far in one step, all of the liquid takes no more of them than slow liquid: a
	 * few that drip, run off or are struck about beside thousands that lie still would make it cost twice as much. What lies on something that moves counts
	 * there by how it goes on that, not by how that goes: a coat on somebody who runs is slow liquid. If more are as quick, or a single one is so
	 * quick that it could pass through a hand or a sheet in such a step, the quickest decides for all of it, as it always does with 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float MayBeQuick = 0.005f;

	/**
	 * Experimental, for a game that is meant to run at 60 frames a second and doesn't always. A frame a little longer than one step of slow liquid may be (21.5 ms at a ParticleSize of 0.63 cm)
	 * takes two of them, just when there is too much to do as it is. With 0.2 it takes one until the frame is a quarter longer than that: what creeps or lies goes on for less time than the
	 * frame took, and is up to a fifth slower for as long as the game is that slow, and pushes as much less. What is thrown or poured takes the steps that it needs. (Leave it at 0 where such
	 * frames are the rule, at that size 37 to 46 a second, and with a ParticleSize under 0.38 cm, which takes two steps at 60 a second already: slow liquid would be slower all the time.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Soma", meta = (ClampMin = "0", ClampMax = "0.5"))
	float MayLag = 0.f;

	/**
	 * Experimental. As MostSteps, while a thrown orb strikes (Throw): from the frame that it comes to something until it has
	 * burst, about a tenth of a second. At 12 m/s and sixty frames a second it goes 5 cm in each of four steps, deep into an
	 * arm or out at its other side, before it is stopped; in each of eight 2.5 cm, and it bursts on it. While it flies with nothing
	 * in its way, MostSteps are enough. All of the liquid takes the steps.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "16"))
	int32 OrbSteps = 8;

	/**
	 * Experimental. The most rounds in which a step looks for the pressure, by which the liquid keeps its room. It takes as many as it needs, and leaves off here if it has not
	 * found it yet: a stream, a string or a drop needs a few, and what stands on itself the more the deeper it is. With too few, deep liquid is pressed together a little and swings. 60 will
	 * do for all that has been tried; 15 for whatever is no deeper than some 5 cm, and for a creature that a pull holds together.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "1", ClampMax = "400"))
	int32 MostPressRounds = 60;

	/**
	 * Liquid that has lain still on the ground for this long (s) may go when room is needed for more. It sinks away in under a second. Room is needed when all but a
	 * tenth of MostParticles are out, or when an orb as large as the largest so far (Throw) would find none. What is poured or thrown all at once and is larger still
	 * gets its room at once.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float LiesFor = 4.f;

	/**
	 * Experimental. When room is needed and nothing on the ground has lain still for LiesFor, what has been out longest
	 * goes: thick liquid creeps for minutes, and a jet that is held on somebody would run dry. What lies on a body goes last of all, and only
	 * if there is no room else. Off, as it comes: only what lies still goes, and what there is no room for does not come out.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bOldestMakesRoom = false;

	/**
	 * Experimental. For the liquid that a creature is made of, which leaves some of itself wherever it goes: liquid that no pull holds (AddPull) dries up once it
	 * has been out for so long (s), or so long after a pull last held it. It sinks away wherever it lies or hangs, and is gone half as long again after that. Else
	 * what a creature has lost lies about, and is worked out in every frame, until there is no more room. 0, as it comes: nothing dries up by itself. (All the
	 * loose liquid of a level is looked after by USomaFluidBudgetComponent, where a game has one.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float DriesIn = 0.f;

	/**
	 * How deep (cm) a drop may have to fall. One that falls as fast as liquid goes, which it does after some eleven metres, and has nothing in its way for this
	 * much further, is out of the world, as one below the world's KillZ is. Else a few drops that got out over a wall fall for as long as it takes to whatever lies under
	 * the level, with a frame's work for each frame of it. 0: only KillZ counts.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float DeepestFall = 10000.f;

	/**
	 * Experimental. Liquid that nobody sees and nothing is near is put away: it stands still, and costs nothing. What goes is what lies still, or pours on as it has poured for
	 * a while, once it has been well out of every player's view for a second, with nobody within three quarters of a metre. It goes and comes by whole pieces, all that lies or hangs together,
	 * to half a metre. No time passes for it, and a spout that pours into it waits with it. It is back, as it was, in the frame in which the view comes within a metre and a half of it, or in which
	 * somebody or something would come to it: a body, or whoever asks what liquid there is, that is within half a metre of it or will be in a fifth of a second; other
	 * liquid on its way there; anything else that stands beside it and moves, or has come. For anything else of a game's that is to find it awake: Wake.
	 * What is behind a wall counts as seen if it would be in the picture without the wall, unless the game says that it can't be (OnMaySee). With reflections that are traced by
	 * rays nothing is put away.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bRestsUnseen = true;

	/**
	 * Experimental. Liquid that lies still is put away where it can be seen as well: it is drawn on as it lies, and costs only that. It lies still if for two seconds its outline has
	 * nowhere gone faster than three millimetres a second, nor any of it flowed faster than a centimetre a second. (A splash of water gets there in about six seconds, honey in seven, oil in
	 * twelve; a pool as soon as its ripples are gone, however its water turns over inside.) What somebody or something is about to come to is back before they are there, as with
	 * bRestsUnseen: so it holds, slows and wets whoever steps into it from the first touch.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bRestsSeen = true;

	/**
	 * Experimental. Off, as it comes: the game's thread doesn't wait until the skin of a body that liquid is on, and all that the body wears there, have been worked
	 * out for this frame. The liquid has them as they were a frame ago, each place taken along to where the bones have it now. What it is off by then is
	 * what has changed besides in that one frame: flesh that swings, cloth that is fitted anew. The same goes for a body that something is washed off, or that a ball of
	 * liquid bursts on. On: it waits for them, and has them as they are drawn.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bWaitsForSkin = false;

	/**
	 * Experimental. How readily it freezes when cold reaches it (USomaColds::Chill): 1, as each of its liquids does (FSomaLiquidBehaviour::Freezes and Hardens); 0, not at all. Cold makes it harder to shear, holds back
	 * what flies through it, and sets what comes to rest in it: that is solid then, stays where it is for a while, and thaws.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Freezes = 1.f;

	/** Draws the liquid. Off: nothing is drawn (a game draws its own from GetParticles). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bDraws = true;

	/**
	 * Experimental. How finely its skin is worked out: the size of the cells for that, as a share of how far apart its particles lie (ParticleSize). 1, as it comes, is fine enough for
	 * liquid of half a centimetre. What a liquid costs goes for the most part by how many particles it has, and what it looks like by this: at 1.4 cm there are a third of the particles that
	 * there are at 1, and with 0.7 here the skin is as fine as it was. A stream of coarse liquid, two or three centimetres, is drawn with steps and twists by 1, which 0.6 smooths out: its skin
	 * is a good twice the work then. (What soma.FluidCell says goes for all the liquid there is, on top of this.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.25", ClampMax = "2"))
	float SkinCell = 1.f;

	/**
	 * Experimental. Draws all of the liquid as one body: where two liquids meet, the look of the one goes over into that
	 * of the other, and there is no edge between them. It tells apart the first eight liquids with a look of their own, and
	 * any number that lie between two of those (AddBetween). All are drawn in the plugin's material then. Off, as it
	 * comes: each liquid has a skin of its own, and closes itself off from the next.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bDrawnAsOne = false;

	/**
	 * Experimental. A UProceduralMeshComponent that carries this component tag ("SomaLiquidLiesOn") is solid to the
	 * loose liquid as it is drawn each frame: liquid lands on it, runs on it and falls from it, and what is under
	 * it stays dry. A game marks a mesh of its own that it shapes each frame, such as a cloth (Mesh->ComponentTags.Add(
	 * USomaFluidComponent::LiesOnTag)). It is solid from the side its normals face and has to be given normals: a
	 * sheet drawn from both sides cannot be marked. Found twice a second, while there is
	 * liquid. If the mesh is shaped by a component of the same actor that ticks, that component carries the tag too, and the
	 * liquid waits for it each frame. A mesh that is hidden in the game (SetHiddenInGame) is solid all the same: for one that a
	 * game draws in another way.
	 */
	static const FName LiesOnTag;
	/**
	 * Experimental. A piece of the level that carries this tag ("SomaLiquidPoursThrough") lets liquid through, and is as solid to bodies as
	 * ever: bars, a grating, a fence, whose collision is a plain box with no gaps in it.
	 */
	static const FName PoursThroughTag;
	/** Experimental. What is nothing to this one liquid, and as solid as ever to every other: the thing that it has taken the place of, say (USomaMeltComponent). */
	UPROPERTY(Transient, BlueprintReadWrite, Category = "Soma")
	TArray<TObjectPtr<UPrimitiveComponent>> Passes;

	/** Experimental. Off: meshes marked with LiesOnTag are nothing to the liquid, which falls through them as it did. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bLiesOnDrawn = true;

	/**
	 * Experimental. A mesh that is wetted under a coat over the whole of it (a head that is a mesh of its own) is
	 * shown wet where liquid has lain on it, and dry where none has. Off: the whole of it is shown alike, as wet
	 * as the share of it that has been wetted, as it was.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bWetByPlace = true;

	/**
	 * How hard something solid holds back liquid that runs fast along it, for each cm/s of its speed (per cm): the
	 * friction of a thin fast film, whatever the liquid. At 0.1 a jet's water is down to a tenth of its speed a
	 * hand's breadth from where it struck, and water runs down a wall at some 70 cm a second. Slow, thick liquid
	 * is held by its own thickness and feels next to nothing of this.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "2"))
	float Rubs = 0.1f;

	/**
	 * Experimental. Which way it falls, and how hard (cm/s2, in the world). For liquid whose gravity is turned: the drops of a pool that stands on its side, which fall back into that (USomaUprightPoolComponent::bKeepsDrops). It may change from one frame to the
	 * next. All of this component's liquid falls by it, so such drops want one of their own (bByItself).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FVector Gravity = FVector(0.0, 0.0, -980.0);

	/**
	 * Experimental. Of a liquid that springs back (FSomaLiquidBehaviour::Springs: melted cheese, slime): how hard it draws
	 * together where it lies loosely. It stands for the air, which presses on a string from all sides and keeps it whole
	 * as it gets thinner. At 0 there is none of that, and strings part sooner: a fist lifted out of melted cheese draws
	 * one of 4 cm, not of 14.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float StrandsShut = 1.f;

	/**
	 * Experimental. What the loose liquid loses at a body or a thing is worked out, for each part of it by itself: that is what it pushes
	 * it with. An orb of something heavy knocks a body over, a jet drives it back, a trickle does nothing to it, all by how much of
	 * the liquid there is, how heavy it is and how fast it comes (and FSomaLiquidBehaviour::Hits, for one that is to hit harder than that). It goes to
	 * bodies (bPushesBodies), to things (bPushesThings) and to whoever listens (OnPushed). Off, or with none of the three: it is
	 * not worked out, and costs nothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pushing")
	bool bPushes = true;

	/**
	 * Experimental. Gives it to the parts of a body, as physics has them, and tells its balance, where a plugin with bodies of its own has given it one: of what comes
	 * at once as a blow, which fells it if it is hard enough, of what goes on as a push that its legs stand against. Off: a
	 * game does what it likes with what it hears (OnPushed).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pushing", meta = (EditCondition = "bPushes"))
	bool bPushesBodies = true;

	/** Experimental. Gives it to things that physics moves: a ball, a crate, a chair, somebody limp. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pushing", meta = (EditCondition = "bPushes"))
	bool bPushesThings = true;

	/** Experimental. It is not worked out while none of the liquid goes faster than this (cm/s), so what lies about or trickles costs nothing for it. (A litre a second that comes at 100 cm/s pushes with one newton.) 0: always. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pushing", meta = (ClampMin = "0", EditCondition = "bPushes"))
	float PushesFrom = 100.f;

	/** Experimental. How much of the weight of what lies on a body it has to carry: none of it (0), so that it feels only what comes at it or is dragged along it, or all of it (1). Above 0 it is worked out whenever there is liquid, whatever PushesFrom says. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pushing", meta = (ClampMin = "0", ClampMax = "1", EditCondition = "bPushes"))
	float CoatWeighs = 0.f;

	/**
	 * Experimental. The liquid pushes somebody or something, with more than five newtons: said in each frame that it does, once for each body or thing, with what each of its
	 * parts got (bPushes). For a game that answers it itself: characters with a system of their own, a door or a wheel that a jet turns, a sound. As
	 * long as anybody listens, whatever can move is told of, whether physics moves it or its game does.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Soma|Pushing")
	FSomaPushEvent OnPushed;

	/**
	 * Experimental. An orb (Throw) has struck something just now: said once for each body it strikes, and once for the level and all that is not a body (liquid that lies
	 * there, too); for those again, if what flew on after some of it had burst strikes somewhere else.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaOrbEvent OnOrbStruck;

	/**
	 * Experimental. The same a tenth of a second later, when the orb has burst and what of it was to fly past has flown past: how much of it
	 * struck that body or the level (Share), and on which parts (Bones). Whatever the game itself does to a body that is struck is
	 * best hung on this.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Soma")
	FSomaOrbEvent OnOrbBurst;

	/**
	 * A liquid by its description: how it moves and how it looks (FSomaLiquid; USomaLiquids::Preset gives the
	 * plugin's own). Gives its number, for Pour. Liquid of one name is one liquid: a description of a name that is
	 * out already, with other numbers, changes all the liquid of that name (as SetLiquid does). With no name, the
	 * same number again for a description that is the same in everything.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 AddLiquidOf(const FSomaLiquid& Liquid);

	/**
	 * A liquid that isn't made of drops itself, such as a column or a waterfall of a game's own, runs over a body where By says. It takes off what By.Off lists, or everything that this liquid dissolves if that is empty
	 * (FSomaLiquidBehaviour::bRinses), and leaves the skin wet with its own film. By.With is filled in here. For a steady flow, call it some 20 times a second with By.Takes = FSomaLiquidWash::OfRate.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static void RunsOver(AActor* Body, const FSomaLiquid& Liquid, FSomaLiquidWash By);

	/**
	 * Experimental. A liquid part way from one there is to another (Part: 0, the one; 1, the other), in how it moves
	 * and how it looks: USomaLiquids::Between. Gives its number, for Pour; the same number again for the same two and the
	 * same part, which goes by steps of a thirty-second. So what is poured can change as it is poured, and what is out
	 * already stays as it was (USomaSpoutComponent::PartInto). See bDrawnAsOne for having no edges between the steps.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 AddBetween(int32 One, int32 Other, float Part);

	/**
	 * Experimental. A number of its own for some of a liquid there is (Of), for as long as that is to be told from the rest of it: some that a pull of its own holds (AddPull), or that lies on things in another
	 * way for a while. It moves and looks as As says (as SetLiquid may change it later), and leaves no film on anybody. No name finds it, and none of it is put away. INDEX_NONE: as many liquids are told
	 * apart already as can be, 250. It waits for nothing.
	 */
	int32 AddApart(int32 Of, const FSomaLiquid& As);
	/** Experimental. It is the rest's again: all there is of it, wherever that lies, is Of from the next steps on; and its number is free, and may be the next one's. */
	void RemoveApart(int32 Apart);

	/**
	 * Changes a liquid while the game runs: all of it that is out moves and looks by the new description from the
	 * next frame on, and so does what is poured after. False if there is no liquid of that number.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool SetLiquid(int32 Liquid, const FSomaLiquid& To);

	/** A liquid's description as it is now. False if there is no liquid of that number. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool GetLiquid(int32 Liquid, FSomaLiquid& OutLiquid) const;

	/** The number of the liquid of a name; under 0 if there is none. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 FindLiquid(FName Name) const;

	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 GetNumLiquids() const;

	/**
	 * A kind of liquid by its thickness alone (0, like water; 1, like thick honey: USomaLiquids::
	 * BehaviourOfThickness) and what it is drawn with. Gives its number, for Pour; the same number again for the
	 * same two. As it was before liquids had descriptions: AddLiquidOf is the fuller way.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 AddLiquid(float Thick, UMaterialInterface* Material);

	/**
	 * What a liquid leaves on skin it has lain on: a film drawn over the skin of a body in WetMaterial (as
	 * USomaLiquidComponent::WetMaterial: it is given how wet the skin is as the red of its vertex colour), and a
	 * coat over a head that is a mesh of its own in WetOverMaterial (as USomaLiquidComponent::WetOverMaterial: a
	 * scalar parameter "Wet"). Skin stays wet until it is dried off (DryOff). With neither set, nothing is drawn
	 * on skin but the liquid itself.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void SetLiquidFilm(int32 Liquid, UMaterialInterface* WetMaterial, UMaterialInterface* WetOverMaterial = nullptr);

	/** Whether a liquid leaves a film of its own on skin (SetLiquidFilm). */
	bool HasFilm(int32 Liquid) const;

	/** Dries the skin of an actor's body of what loose liquid left on it: of every body if none is named. The liquid itself stays. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	virtual void DryOff(const AActor* Of = nullptr);

	/**
	 * Experimental. The same, and what still lies loose on them goes with it, out of the world: left there it has them wet, and sticky, again within a frame. Never what a pull holds, for that is a creature's
	 * own body. Gives how much it was (cm3), for whoever is to have it back. (All liquids at once: USomaLiquids::CleanBody.)
	 * Without bDries only what lies loose on them goes, and they stay as wet as they are.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float TakeOff(const AActor* Of, bool bDries = true);

	/** How much of a body's skin loose liquid has left wet (0 to 1). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetWetShare(const AActor* Of) const;

	/**
	 * Experimental. How wet somebody is about a place in the world, on their skin and on what they wear: the share (0 to 1) of what there is of that so near to it (cm) that
	 * loose liquid has left wet, the name of the liquid that most of it is wet with, and how sticky that has left it (0 to 1, on the average): whether a hand is oily, or a knee
	 * is glued over. (It goes through all of their skin: some times a second, not for every limb in every frame.)
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetWetAt(const AActor* Of, FVector Place, float Within, FName& OutLiquid, float& OutSticky);

	/**
	 * Experimental, C++ only. The same of a place that goes with them: a sole, a palm. Their skin is gone through for it once, and again when they have other meshes on; from then on a look costs
	 * next to nothing. Keep one Known for each such place, which begins empty.
	 */
	float GetWetOn(const AActor* Of, const FVector& Place, float Within, FSomaSkinAbout& Known, FName& OutLiquid, float& OutSticky);

	/**
	 * Experimental. The film that loose liquid has left on a skinned mesh, for each vertex: how wet it is (0 to 1), and with which of the liquids last (GetLiquid); and the vertices that liquid
	 * lay on in the last frame, with which. Where somebody says where the mesh's places are (ISomaFluidSkinSource) those are its own vertices. Of any other, as a head that is a mesh of its own,
	 * OutWet and OutBy are for the vertices that are read of it here (FSomaOwnMesh: at a level of detail that has no more than some thousands, without what is seen through), and OutTouched has
	 * the numbers that the mesh itself gives them, as GetTouched does. What is given is good for this frame. False if none has come to that mesh. (What a pool has
	 * left on it is not among that.)
	 */
	bool GetFilm(const USkinnedMeshComponent* On, TConstArrayView<float>& OutWet, TConstArrayView<uint8>& OutBy, TConstArrayView<int32>& OutTouched, TConstArrayView<uint8>& OutTouchedBy) const;
	/** Experimental. How wet by GetFilm a place has to be for a liquid's film to be seen there: whoever counts from that on counts what is seen (FSomaLiquidLook::CoatSpreads). */
	float GetFilmSeenFrom(int32 Liquid) const;
	/**
	 * Experimental. The film of liquids of these names goes from places on a skinned mesh: from each of those vertices (as GetFilm has them) so much of what is there (0 to 1).
	 * What lies there loose stays. It is for what comes off a body by itself, here a bit and there a bit, as what has set does. What runs over a body: USomaLiquids::WashBody.
	 */
	void TakeFilm(const USkinnedMeshComponent* On, TConstArrayView<TPair<int32, float>> From, TConstArrayView<FName> Names);
	/**
	 * Experimental. So much (0 to 1) of what lies loose of liquids of these names on the skinned meshes of an actor dries up there with the next tick, one drop here and one there: never what a pull holds, nor
	 * what came out no more than Fresh seconds ago. The film that it has left there stays (TakeFilm). Told again every now and then, for as long as that is to go on; with a share of 0 it only looks.
	 * Returns how much of what was as fresh as that lay there when it did so last (cm3): whether more of it is still coming.
	 */
	float DryOn(const AActor* Of, TConstArrayView<FName> Names, float Share, float Fresh);

	/** Puts so much liquid (cm3) into the world as a gob about a place, moving so (cm/s). Gives how much of it there was room for. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float Pour(int32 Liquid, FVector At, FVector Velocity, float Volume);

	/**
	 * Experimental. Puts a shape of a game's own there, all at once: a particle at each of these places (each stands for GetParticleVolume, so they lie as far apart as a cube of that is wide), going so (cm/s; one
	 * for all of them, one for each, or none: they are at rest). Gives for how many there was room; with bAllOrNone nothing is put there unless there is room for all.
	 */
	int32 PourAt(int32 Liquid, TConstArrayView<FVector> At, TConstArrayView<FVector> Velocity = {}, bool bAllOrNone = false);

	/**
	 * Experimental. The same for a liquid that something solid melts into: each particle keeps where it was in that thing (From: cm, along the world's axes, from a place of the caller's own; and a number beside it, for
	 * whatever the caller likes), and the skin of that liquid says at each point where that would have been itself. Its material has it as the last two pairs of texture coordinates (with the plugin's own the first pair is
	 * how much liquid is behind the point), and can go on looking there as the thing did, wherever the liquid has carried it. All or nothing. The liquid should be one of its own: AddApart, or a component by itself.
	 */
	int32 PourCut(int32 Liquid, TConstArrayView<FVector> At, TConstArrayView<FVector4f> From, const FVector& Velocity = FVector::ZeroVector);
	/**
	 * Experimental. What of such a liquid is inside something else that is solid when it takes its next step is left out then, and not pushed out of that all at once. PourCut sees to it by itself; this is for one that has
	 * waited since, set (SetAll), while somebody sat down on it.
	 */
	void LeaveOutWhatIsIn(int32 Liquid);
	/**
	 * Experimental. Of such a liquid: each of its particles was where it is now, from here on, told from that place (Middle). For what has been let come to rest in a hollow, before any of it is seen. And how far they have gone
	 * from where they were (cm), on the average and the one that went farthest: 0 for any other liquid.
	 */
	void CutAnew(int32 Liquid, const FVector& Middle);
	float GetGone(int32 Liquid, const FVector& Middle, float* OutMost = nullptr) const;

	/** Experimental. Whether a skin of that liquid is in the picture (bDraws): it was when the last frame was drawn, and is from then on. One or two frames after it was poured. */
	bool IsDrawn(int32 Liquid) const;
	/** Experimental. Whether there is a skin of that liquid to be drawn, in the picture or kept back (KeepBack). */
	bool HasSkin(int32 Liquid) const;
	/**
	 * Experimental. Keeps all that it draws out of the picture, or has it in it again. Its skins are made all the same: so it is seen in the very frame in which it is to be, as liquid that takes the place of
	 * something solid from one moment to the next.
	 */
	void KeepBack(bool bBack);

	/**
	 * Experimental. Throws an orb: so much liquid (cm3) as a ball with its middle at a place, all of it going so (cm/s). It holds together until it strikes
	 * something. What it does there comes of the liquid it is: glue stays where it bursts and sticks, oil runs off and leaves the floor slippery.
	 * What more it is to do is the game's: Kind is any name of the game's own, which it is told again with whom the orb struck, where, and how much of
	 * it (OnOrbStruck, OnOrbBurst). Nothing solid may be where the ball is put, nor in its way as it leaves (see GetOrbRadius). By: who throws it, for the game's own
	 * use. Gives the orb's number. 0: there was no room for any of it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 Throw(int32 Liquid, FVector From, FVector Velocity, float Volume, FName Kind = NAME_None, AActor* By = nullptr);

	/** How far across from its middle an orb of so much liquid (cm3) is (cm): what is drawn as it swells before it is thrown grows to this. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	static float GetOrbRadius(float Volume);

	/**
	 * One particle of a liquid, at a place, moving so. False if there is no room for it, or if no particle can be there or go like that: a place or a speed that is no number, a place more than a hundred kilometres from where the
	 * liquid began, or a speed of more than that a second.
	 * With LeavesIn (seconds, on the liquid's own clock: GetClock) it is put in before it comes out: that long before it
	 * is at the mouth of the pipe it comes from, on its way there. In the pipe it goes straight on as it was sent,
	 * whatever pushes or pulls at it, and is not drawn; what is out already lies next to it as next to any liquid. So a
	 * stream has liquid behind it at the mouth, and holds together (USomaSpoutComponent lets its liquid out so).
	 */
	bool AddParticle(int32 Liquid, const FVector& At, const FVector& Velocity, float LeavesIn = 0.f);

	/**
	 * Experimental. The same, but as cold as this (0 to 1, as with FSomaCold), and for so long (s): it is as thick as its liquid gets by that. What is as cold as can be sets once it has come to
	 * rest on something, if its liquid gets solid at all; with bSet it is set from the start, for as long as it rests on something or on what has set there: so something solid can be put into a level as
	 * frozen liquid, and thaws.
	 */
	bool AddFrozen(int32 Liquid, const FVector& At, const FVector& Velocity, float Cold, float StaysFor, bool bSet = false, float LeavesIn = 0.f);

	/**
	 * The same for a particle that skin, or something else solid that moves, brings along on it: it lies on that surface, which is so far from the particle's middle (Off: cm) and goes as fast as the
	 * particle does. The solid takes it along from its first step on. A particle that is only put beside something solid, with its velocity, is left behind or thrown off if the solid jerks in that very frame.
	 * Mesh and Vertex: the surface is that of a skinned mesh, at this vertex of it. The particle is then put where that vertex is as the step begins, whether At was told by the mesh's pose of this frame or by
	 * an earlier one. Without them the surface is looked for near At + Off, where a limb that is quick enough no longer is.
	 */
	bool AddLying(int32 Liquid, const FVector& At, const FVector& Velocity, const FVector& Off, const USkinnedMeshComponent* Mesh = nullptr, int32 Vertex = INDEX_NONE);

	/**
	 * The liquid's own clock (s): how long it has been stepped through in all, by the end of the step last asked for. It
	 * goes with the game's, but in frames too long for the liquid's steps, when the liquid runs slower than the game.
	 */
	double GetClock() const;

	/**
	 * How long this liquid goes on for in a frame of so long (s): no longer than MostSteps of its steps cover, nor than a tenth of a second. What leads
	 * liquid by a pull (AddPull) goes by this and not by the frame. In a long frame the liquid goes on for less than the frame took, and a heart that went for
	 * all of it would run ahead of its body, and leave a part of that behind every time.
	 */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GoesFor(float DeltaTime) const;

	/** How much liquid a particle stands for (cm3). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetParticleVolume() const;

	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 GetNumParticles() const;

	/** How many of those are put away now (bRestsUnseen, bRestsSeen), and are not worked out: what the rest costs goes by the others. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	int32 GetNumAway() const;

	/**
	 * Experimental. Somebody is in this box (world) whom the liquid cannot know of, neither a body nor anything solid, and for whom it is to be awake: what of it is put away within a metre of
	 * it is back at the next tick, and none of what is there goes for a second. Say it again while they are there.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Wake(FBox In);

	/** Experimental. Cold reaches it: USomaColds tells it by itself. */
	virtual bool Chill_Implementation(const FSomaCold& Cold) override;

	/**
	 * Experimental. For this frame: what of the liquid is frozen within so far of a place (cm) holds on to that, as if something stood there that keeps still. For a spout that has frozen up, whose stream hangs from it (a
	 * USomaSpoutComponent says it by itself), or a wire mesh or a thread that is nothing solid to the liquid.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void HoldFrozen(FVector At, float Round);

	/** Experimental. How far the liquid within so far of a place (cm) is frozen: 0, none of it; 1, all of it is as cold as can be. And how much of it is set there, and solid (0 to 1). -1: there is none. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetFrozen(FVector At, float Round, float& OutSet) const;

	/** Experimental. Where what has set of it is now, put away or not: the middle of each such particle (the world), and how many they are. And whether there is any. For what bears somebody on it: USomaFluidFootingComponent. */
	int32 GetSet(TArray<FVector>& OutAt) const;
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool HasSet() const;
	/** Experimental. Whether any of it that isn't put away is cold just now, or about to be: it thaws while this ticks, and not otherwise. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	bool HasCold() const;

	/** Experimental. All there is of one of its liquids sets where it is, cold or not, for so long (s; below 0: until it is told otherwise). 0: it lets go of all of that. What is set is solid to other liquid, and nothing moves it. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void SetAll(int32 InLiquid, float For);
	/** Experimental. The same for that of it which Which picks, by where it is (the world): something set that lets go from one end on. How many particles that changed. C++ only. */
	int32 SetWhere(int32 InLiquid, float For, TFunctionRef<bool(const FVector& At)> Which);
	/** Experimental. That of one of its liquids which Which picks, by where it is (the world), goes out of it, whatever it lies on and whether it has set or not: what had run up something that is gone. Never what a pull holds. How many particles went. C++ only. */
	int32 ClearWhere(int32 InLiquid, TFunctionRef<bool(const FVector& At)> Which);
	/**
	 * Experimental. The same of all of its liquids, by which one it is, by how it goes as well (cm/s, in the world), and by whether it lies on somebody: drops that fall into something else, which takes them in, or that are to leave nothing
	 * on anybody. OutFor: only that is asked about which has been out of its spout for so long at the least (s); what is still in its pipe has been for less than none. Asked where OnBeforeSteps is said, it waits for nothing. C++ only.
	 */
	int32 TakeWhere(TFunctionRef<bool(int32 InLiquid, const FVector& At, const FVector& Going, bool bOnBody)> Which, float OutFor = -MAX_flt);

	/** How far apart its particles lie (cm). 0: there are none yet. */
	UFUNCTION(BlueprintPure, Category = "Soma")
	float GetSpacing() const;

	/** Whether what comes out of a mouth is put away, up to what is in the pipe behind it (bRestsUnseen): then let no more out until it is back. Round: from the mouth's middle to its rim (cm). A USomaSpoutComponent asks by itself. */
	bool IsPourAway(const FVector& Mouth, float Round) const;

	/** How much liquid is loose now (cm3). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetLooseVolume() const;

	/** How many particles touch a body or what it wears, how many touch other things, and how many touch neither: those in the air, and those that lie on other liquid. As the last steps left it; none of it is in what has been put away (GetNumAway). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void GetWhere(int32& OnBodies, int32& OnThings, int32& InAir) const;

	/** How many have gone out of it since it began: into pools, and to make room. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void GetGone(int32& IntoPools, int32& ForRoom) const;

	/**
	 * A drain: loose liquid that comes into this box is taken out of the world (a grating in the floor, a gutter
	 * under a fall), so that liquid that keeps coming, a stream or a curtain, does not fill the world up and leave
	 * no room for more. Middle: the box's middle, in the world; HalfSize: half its length, width and height (cm);
	 * Yaw: how it is turned about the upright (degrees). Gives a number to take it away again by.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 AddDrain(FVector Middle, FVector HalfSize, float Yaw = 0.f);

	UFUNCTION(BlueprintCallable, Category = "Soma")
	void RemoveDrain(int32 Drain);

	/** Experimental. Puts a drain somewhere else, as often as you like: one that goes with something that moves. False if there is none of that number. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	bool SetDrain(int32 Drain, FVector Middle, FVector HalfSize, float Yaw = 0.f);

	/** How many particles have gone down drains since it began. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 GetDrained() const;

	/**
	 * Experimental. The pool in a floor that its liquid is seen before, as what a splash has struck up out of that one is: the middle of its surface as that lies still, half its length and width (cm), and how it is turned about the upright (degrees). The engine draws its water without any other
	 * water behind it: through a clear drop one saw the dry stone on the pool's bottom, and a sheet of water before a dark pool was a flat grey board. Told of the pool, a drop shows what is behind it with as much of that pool's water before it as there is (PoolTakes, PoolScatters and
	 * PoolSeenInto of its own look). One pool for all of it, the last that it was told of; one without a size: none. For what is drawn in the plugin's own materials. Whoever strikes the drops out says it: USomaSplashComponent does.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void SetSeenBefore(FVector Middle, FVector2D HalfSize, float Yaw = 0.f);

	/**
	 * Experimental. A basin: loose liquid in this box is there to stay. None of it is cleared away (ClearLoose), dries up (Dry), or makes room for more, for as long as it is
	 * in it: what a game has put into a tub or a gutter, and what a spout pours there. (A pool, USomaLiquidComponent, is no loose liquid, and needs none.) The box is told
	 * as a drain's is. Gives a number to take it away again by.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 AddBasin(FVector Middle, FVector HalfSize, float Yaw = 0.f);

	UFUNCTION(BlueprintCallable, Category = "Soma")
	void RemoveBasin(int32 Basin);

	/**
	 * Experimental. A pull on some of the liquid toward a set of rods, as magnets have on a magnetic liquid: what a creature made of liquid is held together
	 * and moved by (FSomaFluidPull, in SomaFluidPull.h, says what its numbers do). Its rods are told in the world, where they are at the end of the frame
	 * and how each end of them goes; which liquids it pulls on, by their numbers here (FSomaFluidPull::SetOn). Gives a number to change it by, each
	 * frame that it moves (SetPull, before this component ticks), and to take it away by: what it held is loose liquid then.
	 * What a pull holds does not dry up, is not cleared away to make room, goes into no pool it lies in, and down no drain it passes. One with FSomaFluidPull::bHolds off holds nothing, and is a force alone.
	 */
	int32 AddPull(const struct FSomaFluidPull& Pull);
	bool SetPull(int32 Pull, const FSomaFluidPull& To);
	void RemovePull(int32 Pull);
	/** How much liquid a pull holds (cm3), where the middle of that is (world) and how that goes (cm/s): as the last steps left it. */
	float GetPulled(int32 Pull, FVector* OutMiddle = nullptr, FVector* OutGoing = nullptr) const;
	/** How many pulls there are. */
	int32 GetNumPulls() const;
	/** Takes so much of what a pull holds out of the world (cm3), what lies nearest to its rods first: what a creature spits, or takes with it down a drain. It is gone at the next tick. */
	void TakePulled(int32 Pull, float Volume);

	/**
	 * Experimental. Said in each tick while there is liquid that is worked out, once it is known how the last steps left it and before the next are asked for: what is done to the liquid there, and to what
	 * pulls on it, counts for those. For whatever goes by what some of it does, frame by frame (USomaBlobComponent bursts there). With how long the frame is (s). Whoever hears it leaves this component alive.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FBeforeSteps, float);
	FBeforeSteps OnBeforeSteps;

	/**
	 * Experimental. The nearest place to another (To, in the world) at which some of a liquid lies against something solid, no further off than Within (cm): as the last steps left it. False: there is none.
	 * Asked where OnBeforeSteps is said, it waits for nothing; at other times it may have to wait for the graphics chip.
	 */
	bool FindTouch(int32 Liquid, const FVector& To, float Within, FSomaLiquidTouch& OutTouch) const;

	/** Experimental. Whether any liquid that goes faster than so (cm/s) is in a box (world), or will be within so long (s) as it goes now. But: this one is not asked after. (Nor is what lies still and is put away.) It waits for nothing. */
	bool Stirs(const FBox& In, float Speed, float Within = 0.f, int32 But = INDEX_NONE) const;

	/**
	 * Experimental. What there is of it, cube by cube of the world, so far across (cm; for one world's liquids at one time, always the same): where it is, how much, whether
	 * anybody sees it, how long it has lain still, and how much of it is in use. For whoever looks after all of a level's (USomaFluidBudgetComponent). Doesn't wait for the
	 * graphics chip: it is as the last steps left it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void GetPatches(TArray<FSomaFluidPatch>& OutPatches, float Across = 50.f) const;

	/**
	 * Experimental. What is loose in those of GetPatches dries up: there is less and less of it to be seen, first where it is barest and from the top down, and it is gone
	 * after so many seconds. Until then it is liquid like any other. Never what something has hold of, what lies on a body, or what is in a basin; and what comes onto a
	 * body meanwhile grows whole again. What is put away (bRestsUnseen) is gone at once. Most: no more than so many particles, if it isn't 0. Returns how many it is.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 Dry(const TArray<FSomaFluidPatch>& Of, float Seconds = 2.f, int32 Most = 0);

	/** How many particles have dried up since it began (Dry, DriesIn, the drops of a liquid whose film dries: FSomaLiquid::FilmDriesIn, and what made room for more). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	int32 GetDried() const;

	/** Takes all of it away. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void Clear();

	/** Takes all of one liquid away, by its number here: whatever a creature was made of, with all that it has left lying about. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	void ClearLiquid(int32 Liquid);

	/** Where any of it lies on a body just now (world), itself or on more of it that does. Added to what the array has. */
	void GetOnBodies(TArray<FVector>& OutAt) const;

	/**
	 * Takes away what lies loose, in this very frame, but where it is to stay: Stays is asked of each place (world). Never what lies
	 * on a body, what a pull holds (AddPull), what is in a basin (AddBasin), or what came out less than two seconds ago and is still in the air: a stream, a
	 * jet and an orb on its way are not cut off. Returns how many particles went. For all the loose liquid of a level in one call:
	 * USomaFluidBudgetComponent::DryLoose.
	 */
	int32 ClearLoose(TFunctionRef<bool(const FVector& At)> Stays);

	/** Where each particle is (world), and which liquid each is: for a game that draws them itself. Waits for the steps that are on the graphics chip. */
	void GetParticles(TArray<FVector>& OutAt, TArray<uint8>& OutLiquid) const;

	/**
	 * Each particle in a box (world): where it is, and which liquid. As they were when the liquid's last steps began, a frame ago at most: those may still be under way
	 * on the graphics chip, and are not waited for, which can take most of a frame. For whoever looks for liquid round itself every so often.
	 */
	void ForEachIn(const FBox& In, TFunctionRef<void(const FVector& At, uint8 Liquid)> Each) const;

	/**
	 * For looking into the liquid while working on it, in the order of GetParticles: per particle 2 if it lies
	 * bare nearly all round, and in its upper four bits how much lies round it, in tenths of what lies round one
	 * in liquid at rest. Not for a game to go by: what these mean changes with the liquid's workings.
	 */
	void GetParticleMarks(TArray<uint8>& OutMarks) const;

	/**
	 * The vertices of a skinned mesh that liquid lay on in the last frame (of a body's skin mesh, or of what it
	 * wears: each vertex once, in the mesh's own numbering at its finest level of detail), and which liquid lay on
	 * each. Null if none did.
	 */
	const TArray<int32>* GetTouched(const USkinnedMeshComponent* Mesh, const TArray<uint8>** OutLiquid = nullptr) const;
	/** Whether the game's thread waits for this frame's skins: as bWaitsForSkin says, or soma.FluidSkinWaits for all of them. */
	bool WaitsForSkin() const;

	/** How long its work took in the last frame, on the game thread (ms). */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	float GetCostMs() const { return CostMs; }

	/**
	 * An actor has been put somewhere else all of a piece since the liquid last looked: what was at T is at T * By (in the world). What lay on it goes along, and
	 * none of that counts as its movement. For whoever does so while liquid may lie on somebody (a body whose physics lost some of the frame's time, a lift).
	 */
	void Carried(const AActor* Of, const FTransform& By);

	/** Whether anybody may see into a box: for a game that knows of walls and doors. Unset: by the players' views alone. */
	DECLARE_DELEGATE_RetVal_OneParam(bool, FMaySee, const FBox&);
	FMaySee OnMaySee;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;

	/**
	 * What follows is for a class made on top of this one, in a plugin or a game that has bodies of its own. Here each of them
	 * does what can be done with any skinned mesh of any actor, or nothing. (FSomaFluidSkinned, and what else they are handed, is in this plugin's Private folder: such a plugin has that
	 * among the paths it includes from.)
	 */

	/**
	 * Looks twice a second for whom the liquid can lie on, and adds a skin for each mesh that it hasn't yet (State->Skinned). Here: every mesh that it may lie on (MayLieOn), each posed by its
	 * bones, at a coarse level of detail. A class that finds bodies of its own calls this as well: everybody else is found here.
	 */
	virtual void FindSkins();
	/**
	 * Whether FindSkins takes a mesh for a character's like any other. Here: the skinned meshes that show of every pawn, and those that have LiesOnTag, or whose actor has. One that has
	 * PoursThroughTag is left out. A class that finds bodies of its own says no to theirs. Asked twice a second: a mesh that it is no longer true of is let go of, and dry if it comes back.
	 */
	virtual bool MayLieOn(const class USkeletalMeshComponent& Mesh) const;
	/** Reads a mesh that is to be posed here by its bones, and adds it. Of: whose it is said to be. */
	void AddOwnSkin(class USkeletalMeshComponent* Mesh, const AActor* Of, const TSharedPtr<class FSomaFluidSkinOwner>& Owner = nullptr);
	/** For how long (s) a skin has moved, to come from where it was a frame ago to where it is: by which goes how fast it moves. Here: for as long as the frame was. */
	virtual float MovedFor(struct FSomaFluidSkinned& Each, float FrameSeconds) { return FrameSeconds; }
	// The next six, but for BoneAt, may be asked on another thread than the game's, while other liquids ask theirs the same. The game's thread waits for all of them, so whatever the engine has may be
	// read there; but nothing of it may be made or changed, nor a delegate bound. (MovedFor is asked on the game's thread before that, for whoever has to look something up.)
	/** The parts that whoever has this skin is pushed by. None: they aren't pushed by what comes at the skin. Here: the bodies that the mesh its bones go by has in physics. */
	virtual TSharedPtr<class FSomaFluidLimbs> LimbsOf(struct FSomaFluidSkinned& Each);
	/** Which of those parts each corner of a skin is of. Asked once for each. */
	virtual void PartsOf(struct FSomaFluidSkinned& Each, const class FSomaFluidLimbs& Limbs, TArray<int32>& Out);
	/** The bone at a place on a skin that an orb has struck. Corner: which of its corners that is at, if it's at one. */
	virtual FName BoneAt(struct FSomaFluidSkinned& Each, int32 Corner, const FVector& At);
	/** What is drawn afresh each frame (LiesOnTag), as whoever draws it has laid it out last, if they keep that. False: it is read from the mesh. */
	virtual bool GetLaidOut(const class UProceduralMeshComponent& Mesh, int32 Piece, TConstArrayView<FVector3f>& OutAt, TConstArrayView<FVector3f>& OutFaces) const { return false; }
	/** Of those corners, the ones that another section of the same mesh lies over, so that no liquid comes to them: 1 for each. None: nobody knows of any. They are no solid to it. */
	virtual TConstArrayView<uint8> GetUnder(const class UProceduralMeshComponent& Mesh, int32 Piece) const { return {}; }
	/** And the vertices of a skin that something drawn, which is solid to the liquid itself just now, lies close over: 1 for each (Out; left empty: none). The same for those. */
	virtual void SkinUnder(const struct FSomaFluidSkinned& Each, TArray<uint8>& Out) const {}
	/** A wash of everything that is on somebody, for a liquid that was thrown over them or that runs over them (RunsOver). Here: by USomaLiquids::WashBody. */
	virtual void WashOver(AActor* Of, const FSomaLiquidWash& By);
	/** Shows a skin wet in a way of its own. True: it has, and there is no more to do. */
	virtual bool ShowsWetOn(struct FSomaFluidSkinned& Each, bool bByMap) { return false; }
	/** Whom to ask whether anybody may see into a box. None: it goes by the players' views. Here: OnMaySee, if a game has set that. */
	virtual TFunction<bool(const FBox&)> MaySee() const;
	/** How sticky a liquid leaves what it has wetted. Here nothing sticks to anything. */
	virtual float LeavesSticky(int32 Liquid) const { return 0.f; }
	/** Whether what sticks is to be seen to though there is no liquid about. */
	virtual bool IsSticking() const { return false; }
	/** In each frame, once what the liquid lies on has been marked: how slippery it makes what is under it; what sticks; whose eyes it is on. */
	virtual void TellGrip() {}
	virtual void Stick(double Now) {}
	virtual void TellEyes(double Now, float Dt) {}
	/** Somebody has been washed, and that was with something as sticky as this (0: it doesn't stick). */
	virtual void HasWashed(const AActor* Of, float Sticky) {}
	/**
	 * The tick is over. While it lasts, those above go through what the liquid has in it, and call nobody who might take the liquid away meanwhile, or somebody off it: no event of a game's,
	 * nothing that has a body fall or lets go of it. Whatever they find that calls for one is kept until here, where all of that may happen.
	 */
	virtual void HasTicked() {}

	/** Somebody is to be clean (USomaLiquids::CleanBody): dry, and nothing of this lies on them any more. */
	void CleanOff(AActor* Of);
	FDelegateHandle Cleans;
	/** Something runs over somebody (USomaLiquids::WashBody): kept till the next tick, which goes through all of them (Washes) and sees to the films that dry (DryFilms). */
	void WashOff(AActor* Of, const FSomaLiquidWash& By);
	FDelegateHandle Washers;
	void Washes(double Now);
	/** (what TakeFilm was told since the last tick) */
	void TakesFilms();
	/** (and what DryOn was) */
	void DriesOn();
	void DryFilms(float DeltaTime, double Now);
	void FindThings();
	/** Has the coats with a thickness laid out on the skins that are known by now, where there is a liquid that leaves such a coat, before any of it comes to them. */
	void PreparesCoats();
	/**
	 * What is solid to the liquid is found again, in four parts: all but the first may be done on any thread, as long as the game's thread does nothing else meanwhile.
	 * Together: so for this one and for every other of the world that is to tick yet in this frame and has steps on the graphics chip, those parts side by side; what the chip
	 * has made of the steps is then taken up, and what that leaves marked is found. (OutWaited, OutMarked: how long the chip was waited for, and how long the last took, in ms.)
	 */
	void Gather(float DeltaTime);
	void GatherBegins(float DeltaTime);
	void GatherBodies();
	void GatherStands();
	void GatherEnds();
	/** The same, and packed for the graphics chip, on another thread: this one goes on (soma.FluidBeside). Whoever wants what is solid asks for it by FSomaFluidState::SolidsReady. */
	void SortsBeside();
	void GathersTogether(float DeltaTime, double& OutWaited, double& OutMarked);
	/** Whether it could tick now as well, if it has not done so in this frame yet: all that it waits for has. */
	bool MayTickNow() const;
	/** What comes before that in each tick. */
	void TickBegins(float DeltaTime);
	void NoteSkins(const FBox3f& Round, float Ahead, float Draws, float Dt);
	void GatherSkins(float Dt);
	void GatherLevel(const FBox& Round, float Dt);
	void KeepPulls(float Dt);
	void KeepCold(float Dt);
	void LooksAtOrbs(const class FSomaFluidSolids& Lay);
	/** What there is to tell of the tick: once that is done, for whoever hears it may do anything to the liquid, and take this out of the world too. */
	void TellsOfPushes();
	void TellsOfOrbs();
	void TellsOfCold();
	void Splats(const FSomaOrbStruck& Orb);
	bool IsInWay(const FVector& From, const FVector& To, double Radius) const;
	void MakeRoom();
	void MakeRoomFor(int32 Many);
	/** How many more may come in, when so many are worked out (MostParticles, MostAtRest). */
	int32 HasRoomFor(int32 Awake) const;
	void TakeBack();
	/** Liquid that is put away (bRestsUnseen, bRestsSeen): what is about it, and of that only who sees what; and whether any may be away now that nobody sees, and that lies still. */
	void LooksAbout(struct FSomaFluidAbout& Out) const;
	void LooksWhoSees(struct FSomaFluidAbout& Out) const;
	bool MayRestUnseen() const;
	bool MayRestSeen() const;
	/** The skins of what lies still (bRestsSeen): those of what is awake again are let go of, and what the graphics chip has said of the others is taken up; and, once the rest is drawn, those there are not yet are made. */
	void TendRested();
	void DrawRested();
	/** What is solid to the liquid in a box: a number for each, and where it stands. */
	void Stands(const FBox& In, TMap<uint64, struct FSomaFluidBeside>& Out) const;
	void Mark();
	void ShowWet();
	void PaintWet();
	bool FilmByMap(int32 Liquid) const;
	/** How sticky a place is that is wet with that liquid (0: it holds nothing). */
	void Draw();
	/** Hands a skin to what draws one of the liquids (making that if there is none yet): a mesh in the liquid's own space, a box round it, and where that space was in the world. */
	void HandSkin(int32 Kind, const TSharedPtr<struct FSomaFluidSurfaceMesh, ESPMode::ThreadSafe>& Mesh, const FBox& Box, const FVector& OriginWas);
	/** The same for one that the graphics chip has made and keeps (none: there is nothing of it to draw). */
	void HandChipSkin(int32 Kind, const TSharedPtr<class FSomaFluidGpuSkin, ESPMode::ThreadSafe>& Skin, const FBox& Box, const FVector& OriginWas);
	/** What draws the skin of a liquid: made when it is first asked for. */
	USomaFluidSurfaceComponent* DrawnBy(int32 Kind);
	/** Another component to draw a skin of it: none, if this one has no owner. */
	USomaFluidSurfaceComponent* MakesSurface();
	/** Which skins the chip is to make with the coming steps, and where; and after them, larger ones where there was too little room. */
	void AskChipSkins();
	void MendChipSkins();
	int32 Register(const FSomaLiquid& Liquid, float Thick);
	/** What RemoveApart was told of becomes the rest's again, unless steps are being worked out. */
	void Rejoins();
	/** For bDrawnAsOne: what the liquids are drawn in, with the looks as they are now. */
	UMaterialInterface* DressAsOne();
	void Dress(int32 Liquid);
	/** Whether the skin of a liquid (INDEX_NONE: the one over all of them) is to say where each point of it lies among the liquid's veins. */
	bool IsVeined(int32 Liquid) const;
	/** And where each point of it was in what the liquid was cut out of (PourCut). */
	bool IsCutOut(int32 Liquid) const;
	FSomaFluidState& Has();

	TSharedPtr<FSomaFluidState> State;

	/** Each liquid as it was described, and what it is drawn in. */
	UPROPERTY(Transient)
	TArray<FSomaLiquid> Liquids;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	/** For bDrawnAsOne: the one material, and the looks it reads. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> AsOne;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Looks;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> Blobs;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USomaFluidSurfaceComponent>> Skins;
	/** Nothing of it is to be seen for now (KeepBack). */
	bool bKeptBack = false;

	/** What draws the skins of what lies still (bRestsSeen): each for one liquid of one piece, and used again when that is awake. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<USomaFluidSurfaceComponent>> Rested;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> WetMaterials;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> WetOverMaterials;

	float CostMs = 0.f;
};
