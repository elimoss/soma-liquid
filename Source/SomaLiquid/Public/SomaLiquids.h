#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "SomaLiquidWash.h"
#include "SomaLiquids.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;

/** The liquids the plugin comes with: each a behaviour and a look (USomaLiquids::Preset). */
UENUM(BlueprintType)
enum class ESomaLiquidPreset : uint8
{
	/** Not a preset: the liquid is as thick as Thick says where this is set, and drawn in the materials set there (none: as clear as water). */
	ByThickness,
	/** Clear water: runs off fast, spatters, leaves skin wet. */
	Water,
	/** White water with a sheen of colours ("magic water"): water to move in, milk to look at. */
	Pearl,
	/** Black oil: thicker than water, coats what it has been on, with a film of colours on it. */
	Oil,
	/** Pale golden syrup: runs where honey creeps (a quarter as thick). */
	Syrup,
	/** Thick honey: creeps down a body, stays on it as a coat, and lets itself down in strands that thin out to a thread. */
	Honey,
	/** Yellow glue, cloudy: about as thick as syrup, and it holds harder to what it lies on. */
	Glue,
	/** Clear water with a sheen of colours on it, as petrol on a puddle has: hardly any seen straight on, and the more the more slantwise it is seen. */
	Iridescent,
	/** Clear slime: water to look at, and a seventh as thick as honey. It holds together, stays where it comes down, and is somewhat sticky. */
	Slime,
	/** Melted cheese, yellow: half as thick as honey, and it springs back. What is drawn out of it hangs in strands and sheets, thins out to strings and draws together again. */
	Cheese,
	/** Melted stone, white marble with grey veins and as heavy as stone: a thick jet of it drives somebody back, or knocks them over. It falls fast and in strands, and springs back a little, as the cheese does. */
	Alabaster,
	/** Quicksilver, a metal that runs: as thin as water, and so heavy that a litre of it knocks somebody over. It wets nothing: it draws itself into beads, rolls off, and leaves no film on skin. */
	Quicksilver,
	/** The description set beside this (Liquid): any numbers at all. */
	Custom,
};

/**
 * Experimental. How a liquid moves: every number the world's loose liquid (USomaFluidComponent) goes by for it.
 * A preset fills these in (USomaLiquids::Preset); change any of them after.
 */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaLiquidBehaviour
{
	GENERATED_BODY()

	/**
	 * How hard it is to shear (cm2 a second): water 0.01, oil 2.5, syrup 50, thick honey 200. What makes a liquid
	 * slow: a coat of it runs down a wall at 330 cm/s times its depth (cm) squared over this number, so honey half a cm
	 * deep at 4 mm a second, and four times as fast at twice the depth. That is the true number: honey out of a jar
	 * has 50 to 100, thicker when it is cold.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.001", ClampMax = "1000"))
	float Viscosity = 0.01f;

	/**
	 * The pull of its surface: 1 is a surface tension of 109 cm3/s2 (surface tension over density; real water has 72,
	 * which would be 0.66, and honey about 50). What draws it into drops, rounds its edges, and lets a bulge grow heavy
	 * before it hangs down and a strand neck before it parts. Honey comes with about what it really has (0.55),
	 * water with a quarter of it (0.16).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "4"))
	float Coheres = 0.16f;

	/** How hard it is drawn to a solid it lies on (0 to 1; water 0.3, honey 0.5): what lets it hang under one, and run on round a curve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Clings = 0.3f;

	/**
	 * How hard the edge of a wetted patch holds back liquid that runs along a solid (per second; water 6, honey 0):
	 * what makes thin liquid stop as beads and trickles on skin, where thick liquid is stopped by its own thickness.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "60"))
	float Drags = 6.f;

	/** What a drop of it on its own has to be pulled with before it runs at all (cm/s2; water 60, honey 0; gravity is 980). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "980"))
	float Pins = 60.f;

	/**
	 * How far what lies thin on a solid is drawn as a film (0: each particle a drop of its own; 1: a film, however
	 * few particles are left of it, each spread as wide as it takes to meet the next). Water 0.85, honey 1.
	 * Less than nothing (down to -1): it is not even drawn as a layer of what it lies on, but stands on it as a ball does, with its edge drawn
	 * in under it: what is in a skin of its own (USomaBlobComponent).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "-1", ClampMax = "1"))
	float Wets = 0.85f;

	/**
	 * How much of it stays where it comes down on a solid (0: it comes off again with a quarter of the speed it
	 * struck with and a little over, and spatters; 1: none of it does). Water 0, oil 0.65, honey 1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Stays = 0.f;

	/**
	 * Experimental. How hard it springs back when it is drawn out, bent or slid: how stiff the long strands in it are, over how dense it is
	 * (cm2/s2; melted cheese 400, a stringy slime 1000, a skin round something 150000). 0: it has none, as water, oil and honey have none,
	 * and the four numbers below count for nothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "300000"))
	float Springs = 0.f;

	/** For how long it remembers how it was drawn out (s; cheese 0.5, a stringy slime 1, a jelly or a skin 1000000). Longer: longer strings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.01"))
	float Remembers = 1.f;

	/** To how many times its length it can be drawn out until its strands are taut (cheese and slime 9; 0: however far). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "100"))
	float Stretches = 0.f;

	/** To how many times its length it can be drawn out until its strands break (a skin 2; 0: they never do). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "100"))
	float Tears = 0.f;

	/** How long what has broken takes to hold together again (s; 0: it never does). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0"))
	float Knits = 0.f;

	/** How heavy it is (g a cm3): water 1, honey 1.4, stone 2.7, quicksilver 13.5. What it pushes a body with goes by it (USomaFluidComponent::bPushes). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0.2", ClampMax = "20"))
	float Density = 1.f;

	/**
	 * Experimental. How much harder it hits than a liquid as heavy as that does: 1 is as hard as it really would, 2 as if there were twice as
	 * much of it. Only what it pushes a body or a thing with goes by it (USomaFluidComponent::bPushes): it moves and lies as it did.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "10"))
	float Hits = 1.f;

	/**
	 * Experimental. How slippery it makes what it lies on: the share of its grip that a part of a body loses on
	 * ground that is covered with it (water 0.2, oil 0.95, honey 0.25; glue 0). A plugin whose bodies stand on their
	 * own feet hears of it (USomaFluidComponent::TellGrip), and has them slide when they are asked for more
	 * than is left.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Slips = 0.2f;

	/**
	 * Experimental. How sticky it is (glue 1, honey 0.0125, syrup 0.007; water and oil 0). The liquid
	 * keeps how sticky it has left each place of a skin, or of what is worn, and tells it. What comes of that is
	 * for whoever has the bodies (AGENTS.md, "Bodies of your own").
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Sticks = 0.f;

	/**
	 * Experimental. Whether this liquid rinses away the film of a stickier one that it runs over, as water rinses away glue. On: where this liquid lies squarely on a place, the film there is this liquid's from then on. Off: a
	 * film that sticks more than this liquid does (Sticks) stays where it is, so honey or a slime that runs over glue leaves the glue on the skin. USomaLiquids::BehaviourOfThickness turns it on for liquids about as thin
	 * as water, and off for thicker ones.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bRinses = true;
	/** Whether this liquid takes the film of another one along where it runs over it: it rinses, or the other one sticks no more than this one does. */
	bool TakesAlong(const FSomaLiquidBehaviour& Other) const { return bRinses || Other.Sticks <= Sticks; }

	/** Experimental. How readily cold goes into it (FSomaCold, which a freezing breath is made of): 1, as into water; 2, twice as readily; 0, not at all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "10"))
	float Freezes = 1.f;

	/**
	 * Experimental. What it comes to when it is as cold as can be. 1: it is solid, and bears whoever treads on it (water, glue, honey). Less: it
	 * only gets thicker, by so much of the way from its own Viscosity to 1000 cm2 a second, and bears nobody (oil 0.6, which makes it thicker than
	 * syrup and thinner than honey).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Hardens = 1.f;

	/** Experimental. How slippery it is when it is as cold as can be, as Slips is while it is liquid (ice on water 0.7, frozen slime 0.3, cold oil 0.2, hard honey 0.1, glue 0). Half as cold, it is half way between the two. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float SlipsCold = 0.7f;
};

/**
 * Experimental. How a liquid looks: every number its materials are given, for the liquid itself where it runs
 * and pours, for what it leaves on skin, for the surface of a pool of it, and for a bead of it. The plugin's own
 * liquid materials (Plugins/SomaLiquid/Content/Liquid) take each of these as a parameter of the same name; a preset fills
 * them in (USomaLiquids::Preset), USomaLiquids::Tinted gives a look another colour, and any of them can be changed
 * while the game runs (USomaFluidComponent::SetLiquid).
 *
 * As it comes: clear water.
 */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaLiquidLook
{
	GENERATED_BODY()

	// ---- Shared

	/**
	 * How much of a sheen of colours it has, as a film of oil on water has (0: none): on the liquid, on what it
	 * leaves on skin, on a pool of it and on its beads alike. The numbers named Sheen below say how the sheen lies
	 * on each; this is how much of it there is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Shared", meta = (ClampMin = "0", ClampMax = "2"))
	float Iridescence = 0.f;

	/** How much it glows, against what its kind does (1): only what has a sheen of colours, or a pool with a glow of its own, glows at all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Shared", meta = (ClampMin = "0", ClampMax = "20"))
	float Glows = 1.f;

	// ---- The liquid itself, where it runs, pours and lies

	/** Its own colour, seen straight on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FLinearColor Colour = FLinearColor(0.80f, 0.86f, 0.90f);

	/** Its own colour seen slantwise, and how much of that it takes on there (0: none). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FLinearColor RimColour = FLinearColor(0.80f, 0.86f, 0.90f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float RimBy = 0.f;

	/** What a cm of it takes of the light that comes through it, red, green and blue (0: clear as glass). Honey takes the blue first. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FLinearColor Takes = FLinearColor(0.03f, 0.012f, 0.009f);

	/** What a cm of it scatters of the light: what makes it cloudy. Milk scatters nearly all it stops, evenly. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FLinearColor Scatters = FLinearColor(0.02f, 0.03f, 0.035f);

	/**
	 * How much of its own colour shows over what is seen through it (0: only what the light it takes and scatters
	 * leaves; 1: paint): where it lies on something, where it is in the air, and where it is thin and round in the
	 * air (a thread, a drop). The engine lights that colour without any shadow, so a twentieth of a pale one is white
	 * paper in a dark room: water has 0.015 but for its drops.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float Shows = 0.06f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float ShowsInAir = 0.12f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float ShowsThin = 0.3f;

	/** How rough its surface is (0.02: a mirror; 0.1: dull). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0.01", ClampMax = "1"))
	float Roughness = 0.03f;

	/** How much it throws back of what is round it, where it lies, and where it is thin in the air (a thread is all rim to look at: less). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float Shine = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float ShineInAir = 0.3f;

	/** How the sheen of colours lies on it: how much seen straight on, how much seen slantwise, and how sharply it goes from the one to the other. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "2"))
	float SheenStraight = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "2"))
	float SheenSlant = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0.1", ClampMax = "8"))
	float SheenPower = 1.5f;

	/** How much of its sheen a thin body of it in the air keeps (a white liquid with all of it there is a grey strand). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float SheenInAir = 1.f;

	/** How much a thin body of it in the air deepens in colour (1 for a clear liquid of a colour: a thread of honey is as deep as the coat it runs from; 0 for a white one). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float DeepensInAir = 0.f;

	// ---- What it leaves on skin

	/** The colour of the coat it leaves (black: only wet, darker and glossy). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin")
	FLinearColor CoatColour = FLinearColor(0.f, 0.f, 0.f);

	/**
	 * How much a drop of it counts for in the coat that it leaves. 1: it wets skin about as wide as it is itself, as water does. What is thick and holds to what it lies on is pressed
	 * flat there and runs together: with 4 a drop of it wets one and three quarters as wide as that, with 10 twice as wide.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0.7", ClampMax = "50"))
	float CoatSpreads = 1.f;

	/**
	 * How thick what of an orb has burst on somebody lies there (cm; USomaFluidComponent::Throw): a splat about the place that it struck, as something thick makes that is pressed flat and
	 * stays. At 0.4 a litre covers what is within 28 cm of it, on the side that it came from; off the floor or a wall it splashes up on whoever stands so near; and one more on the same place
	 * goes as far beyond the first as it takes to cover as much again. 0: none, for its drops wet what they come to and no more.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "5"))
	float CoatSplat = 0.f;

	/** How much the coat hides of the skin under it where the skin is wettest: what a pool of it leaves, and what is left where loose liquid has run. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "1"))
	float CoatShows = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "1"))
	float CoatShowsLeft = 0.2f;

	/**
	 * How many cm of the liquid the skin under the coat is seen through: the coat takes and scatters of that light what
	 * Takes and Scatters say, and so tints the skin and does not only paint it (0: it only paints). For a clear liquid
	 * of a colour that leaves a real coat, as honey does; a layer of the liquid itself that thins out goes over into the
	 * same look.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "2"))
	float CoatTints = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0.02", ClampMax = "1"))
	float CoatRoughness = 0.05f;

	/**
	 * How rough it is on clothes, if that is more: what only wets a cloth fills its weave and does not level it, so that a lamp lies on it as a soft light place, where on skin it
	 * is a small bright one. (A liquid that leaves a real coat levels it: honey has 0.1.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0.02", ClampMax = "1"))
	float CoatRoughnessOnCloth = 0.35f;

	/** How much the coat throws back of the light. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "1"))
	float CoatShine = 0.9f;

	/** How much of the sheen of colours the coat has, and how much it glows with it (so that it is seen in a dim room). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "2"))
	float CoatSheen = 0.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "2"))
	float CoatGlow = 0.06f;

	// ---- The surface of a pool of it

	/** The colour of a pool's surface, and the colour it goes to where it is heaped up or seen slantwise, by so much for each. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool")
	FLinearColor PoolColour = FLinearColor(0.004f, 0.011f, 0.013f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool")
	FLinearColor PoolRimColour = FLinearColor(0.004f, 0.011f, 0.013f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "2"))
	float PoolRimByRides = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "2"))
	float PoolRimBySlant = 0.f;

	/** The colour it goes to where the surface is broken (a wave's crest, a ring), and by how much. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool")
	FLinearColor PoolBrokenColour = FLinearColor(0.22f, 0.30f, 0.33f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolBrokenBy = 0.55f;

	/** How the sheen of colours lies on a pool: straight on, slantwise, how sharply between, and how bright its colours are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "4"))
	float PoolSheenStraight = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "4"))
	float PoolSheenSlant = 0.62f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0.1", ClampMax = "8"))
	float PoolSheenPower = 1.4f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolSheenLevel = 1.f;

	/** 1: the sheen lies on the pool in patches that drift, and glows where the surface is disturbed (oil). 0: evenly. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolPatchy = 0.f;

	/** What a pool glows with besides its sheen, how much of the sheen's glow shows seen straight on, and how much it glows in all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool")
	FLinearColor PoolGlowColour = FLinearColor(0.f, 0.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolGlowStraight = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "4"))
	float PoolGlow = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0.01", ClampMax = "1"))
	float PoolRoughness = 0.06f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolShine = 0.255f;

	/**
	 * How much of the surface's own colour shows over what is seen down through it, where it is still and (added)
	 * where it is broken: in a pool deep enough to wade in, and in one that barely covers a floor (which has to be
	 * seen to be liquid by less).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolCovers = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolCoversShallow = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolCoversBroken = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1"))
	float PoolCoversBrokenShallow = 0.45f;

	/** How far one sees down into it (cm of it that leave a tenth of the light), deep and shallow; and in what proportions it takes and scatters red, green and blue on the way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0.1", ClampMax = "2000"))
	float PoolSeenInto = 70.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0.1", ClampMax = "2000"))
	float PoolSeenIntoShallow = 9.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool")
	FLinearColor PoolTakes = FLinearColor(1.35f, 0.95f, 0.85f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool")
	FLinearColor PoolScatters = FLinearColor(0.0024f, 0.0066f, 0.0078f);

	/** How much its surface shimmers with fine ripples when it is still (the white water's: 1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "4"))
	float PoolShimmer = 0.f;

	// ---- A bead of it (the pool's drops, and the particles drawn as they are)

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bead")
	FLinearColor BeadColour = FLinearColor(0.75f, 0.80f, 0.84f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bead", meta = (ClampMin = "0.01", ClampMax = "1"))
	float BeadRoughness = 0.03f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bead", meta = (ClampMin = "0", ClampMax = "2"))
	float BeadSheen = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Bead", meta = (ClampMin = "0", ClampMax = "2"))
	float BeadGlow = 0.08f;

	// ---- Veins, as in marble. (What is new here goes at the end: a texture with the looks of several liquids in it goes
	// by the order of these numbers.)

	/**
	 * Experimental. How much of its veins one sees (0 to 1; 0: it has none, and nothing is worked out for them). They are in the
	 * liquid and not on it: each particle leaves its mouth with a place among them and keeps that. So they are drawn out with
	 * its strands and strings, fold where it folds, and wind closer where it is stirred. What was out already as this was
	 * raised from 0 has none. A pool's surface has a pattern of its own that lies still.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Veins", meta = (ClampMin = "0", ClampMax = "1"))
	float Veins = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Veins")
	FLinearColor VeinColour = FLinearColor(0.16f, 0.18f, 0.20f);

	/** How far apart the veins are as it leaves its mouth, and how wide a bold one is there (cm). Particles can't show them finer than three of their own widths apart: there both are larger, by the same. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Veins", meta = (ClampMin = "0.5", ClampMax = "200"))
	float VeinsApart = 6.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Veins", meta = (ClampMin = "0.05", ClampMax = "100"))
	float VeinsWide = 1.4f;

	/**
	 * Experimental. How much of the light that it scatters goes on nearly the way it came (0: none, all of it is thrown well aside). It says how
	 * bright it glows in the air with a lamp behind it, and how much less so where it is thin: with 0 a splash of alabaster glows as brightly as a whole jet, and its veins are
	 * outshone; with 0.84 the jet half as brightly as that, and the splash half as brightly as the jet.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "0.99"))
	float ScattersOn = 0.f;

	/**
	 * Experimental. How much of a metal it is (0 to 1), loose, in a pool, as a bead, as the skin of a creature and as the film that it leaves on somebody: what it throws back is then tinted by its own colour and is all that is seen of that, as in a mirror, where a
	 * liquid that isn't one is a pale board. For quicksilver: 1, with Shows, ShowsInAir, ShowsThin and PoolCovers of 1 too, for nobody sees into it. With more than 0.5 it is drawn as a solid metal, loose, in a pool and as a creature's skin, in
	 * materials of their own (USomaLiquidMaterials::MaterialFor). (A bead, and what is drawn as one with other liquids, is seven tenths of a metal: the engine finds little round a drop that could be mirrored, and drops that
	 * were wholly a mirror were black specks.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float Metal = 0.f;

	/**
	 * Experimental. How much light a metal (Metal) finds to throw back where there is hardly any, loose, in a pool and as a creature's skin. A mirror in a dark hall is dark, for there is little to be seen in it. This puts a bright sky with a
	 * level edge and a few tall windows round it, which only it sees and which runs over it as it moves; what is truly round it is seen on top of that. 0: there is none, it is an honest mirror; 1: a polished metal in the dark that is as bright
	 * as white stone there, for the light that comes from all round (the level's sky light) is what this goes by. A puddle, a pool and whatever else of it lies level has none of that, and mirrors what is there. Where the level is bright leave it at 0. (Where the engine has no mirrors, a level that is a dark hall can have USomaLiquidHall in its place.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "8"))
	float Gleam = 0.f;

	/**
	 * Experimental. How much of its sheen keeps to its own colours, loose, in a pool and as a bead: 0: it goes through all those that a film of oil on water has; 1: in the same bands from Colour to RimColour and back (in a pool from PoolColour to
	 * PoolRimColour), as a pearl of that colour has it. For a clear liquid of a colour: with a lamp right beside it all the others are pink, yellow and green, and little is left of its own.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0", ClampMax = "1"))
	float SheenOwn = 0.f;

	// ---- Cold

	/** Experimental. How much frost lies on it where it is cold: 1, as on ice, white in some places and clear in others; 0, none, and it only gets dull. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Cold", meta = (ClampMin = "0", ClampMax = "1"))
	float Frosts = 1.f;

	// ---- A pool that is lit from within

	/**
	 * Experimental. So far behind its surface the light lies that a pool glows with (cm; PoolGlowColour, PoolGlow), as in a swimming pool at night with its lamps on: brightest in the middle, dark toward its walls, and seen through the surface, which bends it with every
	 * wave. Where the liquid is deeper it is darker, and whoever is in it stands dark before that light. 0, as it comes: the light lies in the surface itself, evenly. (For a pool that stands on its side, USomaUprightPoolComponent, and that is deeper than this. One in a floor doesn't
	 * say where its edges are, and glows evenly.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "1000"))
	float PoolGlowDeep = 0.f;

	/** Experimental. How much of a net of small ripples runs over a pool all the time, however still it lies (0: none; 1: as many as a light wind raises on a pond), and how far apart they are (cm). They are in its picture alone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "0", ClampMax = "4"))
	float PoolNet = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Pool", meta = (ClampMin = "1", ClampMax = "500"))
	float PoolNetWide = 22.f;

	// ---- A thick coat on skin

	/**
	 * Experimental. How thick a coat the liquid leaves on a skinned mesh, on top of its film (cm; 0: a film only). The coat runs down the mesh, gathers in runs with round ends, and gets thinner as the film dries. It is computed and drawn on the graphics chip
	 * alone: it takes no particles, and what a game reads of the film (how much of somebody is wet, GetFilm) is the same with and without it. For viscous liquids: 0.5 to 2. The number is a mean: between the runs the coat is thinner, in a run up to three times as thick.
	 * FSomaThickCoats tells which parts of a mesh are to have less of it or none. The console variable soma.FluidThickCoat switches all such coats off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "3"))
	float CoatThick = 0.f;

	/** Experimental. How fast a coat of 1 cm runs down an upright wall (cm/s). The speed goes with the square of the thickness. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "50"))
	float CoatRuns = 5.f;

	/** Experimental. Which part of the coat's thickness stays where it is and doesn't run off, on average: it lies in streaks that go along the limbs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "1"))
	float CoatRests = 0.3f;

	/**
	 * Experimental. How rough the surface of that coat is, and how much it throws back, in place of Roughness and Shine, by which loose liquid goes. A coat has ridges and runs one or two centimetres wide. On those the highlight of a lamp is narrower than a pixel at a
	 * roughness below 0.2: it isn't seen, and a glossy coat looks like dull wax.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0.02", ClampMax = "1"))
	float CoatRoughnessThick = 0.28f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|On skin", meta = (ClampMin = "0", ClampMax = "1"))
	float CoatShineThick = 0.9f;
};

/**
 * Experimental. The shimmer on a thin film of liquid on a floor (USomaLiquidComponent::Sheen): patches in two shades lie on its surface, as on a wet road that oil has dripped on. A film that is thin enough
 * for the floor to show through it can hardly be told from a dry floor without that, least of all in a dark room. The coat that the film leaves on skin isn't changed by it, nor how slippery it is.
 */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaFilmSheen
{
	GENERATED_BODY()

	/** How much of what is under the film the patches cover where they are strongest, 0 to 1. 0: there are none, and the film shimmers as its liquid's look says, but as faintly as so thin a layer of it does (LooksThick). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Covers = 0.f;

	/** The patches go from this colour */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FLinearColor Shade = FLinearColor(0.03f, 0.05f, 0.055f);

	/** to this one and back. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FLinearColor OtherShade = FLinearColor(0.13f, 0.075f, 0.035f);

	/** So much of all the colours that a film of oil on water has comes on top of those two, 0 to 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Rainbow = 0.03f;

	/**
	 * So strongly the patches give light of their own, in the same colours, 0 to 1, seen along the floor; and a quarter as strongly straight from above, for a film shines the more, the more slantwise it is seen. 0: they are only seen by the
	 * light that falls on them. A tenth is enough for a dark room. Three times that looks like a lamp under the film.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", ClampMax = "1"))
	float Glows = 0.1f;

	/** So long the patches are (cm), roughly: some are half as long, and some half as long again. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "10", ClampMax = "1000"))
	float Patches = 60.f;

	FSomaFilmSheen() = default;
	explicit FSomaFilmSheen(float InCovers) : Covers(InCovers) {}

	/** How many times as fine as it comes the plugin's pattern of ripples and sheen is with patches of that length: what the texture coordinates of the film's mesh, which go by the metre, are to be multiplied by. 1 with no sheen (Covers 0). */
	double Fineness() const;

	bool operator==(const FSomaFilmSheen& Other) const
	{
		return Covers == Other.Covers && Shade == Other.Shade && OtherShade == Other.OtherShade && Rainbow == Other.Rainbow && Glows == Other.Glows && Patches == Other.Patches;
	}
};

/**
 * Experimental. A liquid: how it moves and how it looks. What a spout pours, a pool holds and the world's loose
 * liquid is made of (USomaSpoutComponent, USomaLiquidComponent, USomaFluidComponent::AddLiquidOf).
 */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaLiquid
{
	GENERATED_BODY()

	/**
	 * Its name. Liquid of one name is one liquid to the world's loose liquid: what a second spout of the same name
	 * pours joins the first's, and a description of that name with other numbers changes all of it that is out
	 * already (so numbers changed on a spout while the game runs show at once). With no name, two descriptions are
	 * one liquid only if every number of them is the same.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaLiquidBehaviour Behaviour;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	FSomaLiquidLook Look;

	/** Off: it leaves nothing drawn on skin it has lain on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bLeavesFilm = true;

	/** The film that loose liquid leaves on skin dries off again, in so long (s), and so do the drops of it that stay on somebody or lie about. 0: it stays until something washes or wipes it off (USomaLiquids::WashBody, CleanBody). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma", meta = (ClampMin = "0", EditCondition = "bLeavesFilm"))
	float FilmDriesIn = 0.f;

	/**
	 * For one that leaves no film itself: what it lies on has its film already, shown by something else, as a pool shows
	 * that of what comes up out of it. It thins out to that film, and not to nothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma")
	bool bOnFilm = false;

	/**
	 * Materials of the game's own, in place of the plugin's with this look: for the liquid itself, for the film it
	 * leaves on a body's skin, and for the coat over a head that is a mesh of its own (as
	 * USomaFluidComponent::AddLiquid and SetLiquidFilm take them). None: the plugin's.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Materials")
	TObjectPtr<UMaterialInterface> Material;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Materials")
	TObjectPtr<UMaterialInterface> WetMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Materials")
	TObjectPtr<UMaterialInterface> WetOverMaterial;

	/** Experimental. It is drawn as something solid is: it casts shadows and takes decals. For one whose Material is opaque, such as what a chair melts into. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Materials")
	bool bLooksSolid = false;
};

/** Experimental. The liquids the plugin comes with, and what makes a liquid of the game's own. */
UCLASS()
class SOMALIQUID_API USomaLiquids : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Experimental. Something runs over somebody and takes off what liquid has left on them, and leaves its own there if it isn't clean: a shower, a bucket of water, a splash. All
	 * liquid of their world hears of it (OnBodyWashed), and so may a game.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static void WashBody(AActor* Body, const FSomaLiquidWash& By);
	/** Experimental. Somebody is clean and dry at once: no liquid lies on them any more, and nothing shows that any did. */
	UFUNCTION(BlueprintCallable, Category = "Soma")
	static void CleanBody(AActor* Body);

	DECLARE_MULTICAST_DELEGATE_TwoParams(FBodyWashed, AActor*, const FSomaLiquidWash&);
	DECLARE_MULTICAST_DELEGATE_OneParam(FBodyCleaned, AActor*);
	static FBodyWashed& OnBodyWashed();
	static FBodyCleaned& OnBodyCleaned();

	/** A preset: its behaviour and its look, under the preset's name. (ByThickness and Custom: water with no name.) */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquid Preset(ESomaLiquidPreset Which);

	/**
	 * A preset in a look of the game's own, wherever it is asked for from now on, by its preset or by its name: what a creature is made of, its pools, a
	 * stream, a jar. It moves as it did. What is there already keeps the look that it had, so say it before a level is built.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void SetPresetLook(ESomaLiquidPreset Which, const FSomaLiquidLook& Look);

	/** The same preset in its own look again. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void ForgetPresetLook(ESomaLiquidPreset Which);

	/** Whether that preset has a look of the game's own now (SetPresetLook). */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static bool HasPresetLook(ESomaLiquidPreset Which);

	/** A preset as it comes, whatever look a game has given it. */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquid PresetAsItComes(ESomaLiquidPreset Which);

	/** A preset by its name ("Water", "Pearl", "Oil", "Syrup", "Honey", "Glue", "Iridescent", "Slime", "Cheese", "Alabaster", "Quicksilver"; any case). False if there is none of that name. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static bool PresetByName(const FString& Name, FSomaLiquid& OutLiquid);

	/** How a liquid of a thickness moves: 0, water; 0.65, oil; 0.91, syrup; 1, thick honey; and everything between. What Thick means on a spout and a pool. */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquidBehaviour BehaviourOfThickness(float Thick);

	/**
	 * Experimental. A liquid part way from one to another (Part: 0, the one; 1, the other): every number of how it moves
	 * and how it looks lies between theirs, and how hard it is to shear goes by the same ratio for each step of the way.
	 * How long its strands remember, and how far they stretch, goes by the one that has any (Springs). It has no name, and
	 * leaves a film if either does. From a metal (Metal over 0.5) to a liquid that is none its look goes by way of black glass: the
	 * metal throws back less and less, up to half way, and from there on the other clears up.
	 */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquid Between(const FSomaLiquid& One, const FSomaLiquid& Other, float Part);

	/**
	 * Experimental. A look every number of which lies between those of two others (Part: 0, the one; 1, the other), whatever the
	 * two are. Between gives the same but from a metal to a liquid that is none. There this is for what is drawn in one material
	 * for both (USomaLiquidMaterials::MakeMixed), and for strands and drops too fine to show more than a colour, which would
	 * hardly be seen in the dark as black glass.
	 */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquidLook MixLooks(const FSomaLiquidLook& One, const FSomaLiquidLook& Other, float Part);

	/**
	 * Experimental. The look for a film of a liquid that lies so thick on something (Lies, cm), looks as if it lay LooksThick thick (cm; 0: as thick as it lies) and shimmers so. A film a few millimetres thick takes nearly all of the light
	 * that a strong liquid such as oil lets through, and looks black. For whoever draws a film with the plugin's material for a pool that barely covers a floor (USomaLiquidMaterials::MakeMaterial, ESomaLiquidSurface::Pool, bShallow).
	 * USomaLiquidComponent does so by itself (LooksThick, Sheen).
	 */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquidLook LookOfFilm(const FSomaLiquidLook& Look, float Lies, float LooksThick, const FSomaFilmSheen& Sheen);

	/** The thickness (0 to 1) of a liquid that is as hard to shear as this one: what a pool goes by for how it waves and how it slows a wader. */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static float ThicknessOf(const FSomaLiquidBehaviour& Behaviour);

	/** Experimental. How hard it is to shear once it is so cold (cm2 a second; Cold: 0, as warm as it comes; 1, as cold as can be): by the same ratio for each step of the way, as far as it Hardens. */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static float ViscosityWhenCold(const FSomaLiquidBehaviour& Behaviour, float Cold);

	/** Experimental. The share of its grip that whoever stands in it, or on it, loses once it is so cold (0 to 1): from Slips to SlipsCold. */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static float SlipsWhenCold(const FSomaLiquidBehaviour& Behaviour, float Cold);

	/**
	 * A look in another colour. Through: the colour of white light that has come through a cm of the liquid
	 * (each of red, green and blue from 0 to 1; honey as it comes is 0.80/0.31/0.008). The liquid, the coat it
	 * leaves, a pool of it and its beads all take the colour; how cloudy, glossy and iridescent it is stays.
	 */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquidLook Tinted(const FSomaLiquidLook& Look, FLinearColor Through);

	/**
	 * Experimental. A look as a polished metal: a mirror, in which whatever is round it is seen in a colour. Colour: what it throws back of white light
	 * (each of red, green and blue from 0 to 1; chrome is 0.55/0.56/0.55, silver 0.96/0.94/0.91); Rim: the same where it is seen at a slant, between two of
	 * which its sheen goes to and fro if it has one; Gloss, how sharp a mirror it is (0 to 1). A sheen stays as it is, and keeps to these two colours. Nobody
	 * sees into it any more, thick or thin.
	 */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquidLook InMetal(const FSomaLiquidLook& Look, FLinearColor Colour, FLinearColor Rim, float Gloss = 0.9f);

	/**
	 * A look from nothing, for a liquid of a colour (Through, as for Tinted): Milky, how cloudy (0: clear, like
	 * water or honey; 1: like milk); Iridescence, how much of a sheen of colours; Gloss, how glossy (0 to 1).
	 */
	UFUNCTION(BlueprintPure, Category = "Soma|Liquid")
	static FSomaLiquidLook MakeLook(FLinearColor Through, float Milky = 0.f, float Iridescence = 0.f, float Gloss = 0.8f);

	/**
	 * Sets a number of a liquid by its name, from text: any number of its behaviour or its look ("Viscosity",
	 * "Iridescence"); a colour as r/g/b or r;g;b ("Colour", "Takes"); "Tint", a colour as for Tinted; "InMetal", a colour of a polished metal; "Look", a
	 * look from nothing as MakeLook makes one (r/g/b, then if wanted how cloudy, how much of a sheen and how
	 * glossy: 0.2/0.8/0.3/1/0.5); "Thick", how it moves as a liquid of that thickness does (0 to 1). For a
	 * console, a command line or a table of a game's own. False if there is no number of that name.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static bool SetByName(UPARAM(ref) FSomaLiquid& Liquid, const FString& Field, const FString& Value);

	/** Whether two descriptions are the same in everything. */
	static bool Same(const FSomaLiquid& A, const FSomaLiquid& B);
	/** The names of what two descriptions differ in, with commas between them (for a log). Empty: they are the same. */
	static FString Differ(const FSomaLiquid& A, const FSomaLiquid& B);
};
