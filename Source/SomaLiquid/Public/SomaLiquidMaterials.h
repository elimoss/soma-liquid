#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "SomaLiquids.h"
#include "SomaLiquidMaterials.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;
class USceneComponent;

/** Which of a liquid's surfaces a material is for. */
UENUM(BlueprintType)
enum class ESomaLiquidSurface : uint8
{
	/** The liquid itself, where it runs, pours and lies (M_SomaLiquidLoose). */
	Loose,
	/** The film it leaves on a body's skin (M_SomaLiquidFilm: how wet, as the red of the vertex colour). */
	Film,
	/** The coat over a mesh that is wetted whole, such as a head that is a mesh of its own (M_SomaLiquidFilmOver: how wet, as the scalar parameter "Wet"). */
	FilmOver,
	/** The surface of a pool (M_SomaLiquidPool). */
	Pool,
	/** A bead: a ball drawn in instances (M_SomaLiquidBead). */
	Bead,
	/** The films of up to four liquids on a mesh, by a map over its texture space (M_SomaLiquidFilmMap: "WetMap", how much of each there is; "Film0Colour" to "Film3Colour" and "Film0Coat" to "Film3Coat", their looks; "WetPage", "WetPageMirrored" and "WetTexel", where in the map a place of the texture is). What the plugin draws its own liquids' films in; not one to give a liquid. */
	FilmMap,
	/** Several liquids drawn as one (M_SomaLiquidMixed): each point of the skin says how much of what is there is of each of up to eight liquids, and "Looks", a small texture, holds the looks of those (USomaLiquids::LooksOf). */
	Mixed,
	/** The liquid itself, several drawn as one, and a pool, as mirrors have them where they are traced by rays: solid (M_SomaLiquidTwin, M_SomaLiquidTwinMixed, M_SomaLiquidTwinPool). USomaLiquidMirrors dresses its twins in them; not ones to give a liquid. */
	Twin,
	TwinMixed,
	TwinPool,
	/** The liquid that something solid has melted into, which looks as that did (M_SomaLiquidMelted, by photographs of it: USomaMeltComponent). Not one to give a liquid. */
	Melted,
	/** The ice on a pool (M_SomaLiquidIce; what each point's colour says: USomaPoolIceComponent::Material). */
	Ice,
	/**
	 * Experimental. A layer of it on a mesh of the game's own (M_SomaLiquidLayer), drawn as an overlay on that (UMeshComponent::SetOverlayMaterial), as deep at each place as a map over the mesh's pattern says, with a round edge where it ends:
	 * "LayerMap", a texture with how many cm deep it is as its red, and "LayerSize", how many places that has along and across. (What else can be set: SomaLiquidLayer.ush.)
	 */
	Layer,
	/** The liquid itself, as the skin of a creature that is made of it (M_SomaLiquidWorn): for a mesh with bones, and no other. It looks as Loose does. Whoever is inside pushes it out (USomaLiquidMaterials::PushWorn), and what of it is behind a wall can be laid flat on that (CutWorn). Where the plugin's content has no such material: Loose, which knows of neither. */
	Worn,
	/**
	 * Experimental. Rime on a creature that is cold all through (M_SomaLiquidRime): drawn as an overlay on its mesh (UMeshComponent::SetOverlayMaterial), whatever that wears, for a mesh with bones. The number "Frozen" says how cold it is (0 to 1). It doesn't go by a
	 * liquid's look. (On a mesh that wears Worn: USomaLiquidMaterials::GoesWithWorn.)
	 */
	Rime,
	/**
	 * Experimental. The liquid itself, and the surface of a pool, for one that is a metal (M_SomaLiquidMetal, M_SomaLiquidMetalPool): solid, so that it shows what is round it however near behind its skin something is. MakeMaterial takes them by itself in place of Loose and Pool
	 * for a look whose Metal is over 0.5 (USomaLiquidMaterials::MaterialFor). Where the plugin's content has none: Loose and Pool.
	 */
	Metal,
	MetalPool,
	/** Experimental. The same for the skin of a creature (M_SomaLiquidWornMetal): Worn, solid, and pushed out and cut as that is. MakeMaterial takes it in place of Worn. Where the plugin's content has none: Worn. */
	WornMetal,
	/**
	 * Experimental. The surface of a column (M_SomaLiquidColumn; USomaLiquidColumnComponent): Loose with short waves and foam, for a mesh that says where on the column its points are (SomaLiquidColumn.ush). The numbers "ColumnRuns" (speed of the flow, cm/s),
	 * "ColumnRipples" and "ColumnFoams" set the waves and the foam, and "ColumnWide" is the radius of a column whose mesh bulges (cm; 0: by the mesh). A wide straight column (USomaLiquidPillarComponent) also says by "ColumnAt", "ColumnUp" and "ColumnSize" where the middle of its foot
	 * is, which way its axis goes, and its radius, height and the height of its rounded top (cm); and by "LitEnds" how many times as bright its own light ("LitIn", "LitDeep") is at its foot and at its top, and over what height that is lost (cm). Where the plugin's content has none: Loose.
	 */
	Column,
	/**
	 * Experimental. An air bubble in a column that glows by itself (M_SomaLiquidBubble; USomaLiquidPillarComponent): solid, for whatever is in the engine's water is seen through its surface only if it is. "BubbleLit" and "BubbleDeep": the column's own light, colour and depth;
	 * "BubbleAt", "BubbleUp", "BubbleSize" and "BubbleEnds": the same as a column's "ColumnAt", "ColumnUp", "ColumnSize" and "LitEnds", by which a bubble's middle looks as the liquid behind it does. Not one to give a liquid.
	 */
	Bubble,
	/**
	 * Experimental. What a camera sees that is inside a wide column (M_SomaLiquidWithin; USomaLiquidPillarComponent): for the picture as a whole (a blendable of a post process volume), since the engine draws its water from outside only. It takes the same numbers
	 * as Column does ("ColumnAt", "ColumnUp", "ColumnSize", "LitEnds", "LitIn", "LitDeep", "ColumnRuns", "ColumnRipples"), and changes nothing in a picture whose camera is outside the column. Not one to give a liquid.
	 */
	Within,
	/**
	 * Experimental. The films of up to four liquids on a mesh, as FilmMap draws them, and on top of them the thick coat that a viscous liquid leaves (M_SomaLiquidThick; FSomaLiquidLook::CoatThick): "ThickMap", a volume texture with the thickness of the coat (red, cm) over the mesh's
	 * reference pose, "ThickFrom" and "ThickSize", where that volume begins and how large it is (cm), and "Thick0Colour" to "Thick3Coat", how a thick coat of each of the four looks. "ThickCreases" is a table of the places at hard edges of the mesh, with the direction in which the coat
	 * stands out there, "ThickCreaseSlots" the size of that table (0: the mesh has no hard edges), and "ThickTurns" how each bone has turned since the reference pose. "ThickSides" is 1 for a mesh whose own material is two-sided: the coat is then drawn on both of its sides, and "ThickNears" (cm) nearer to the camera.
	 * The plugin draws its own liquids' coats in it. Not one to give a liquid.
	 */
	Thick,
	/**
	 * Experimental. The surface of a column that goes over from one look into another (M_SomaLiquidColumnTwoLooks; USomaLiquidColumnComponent::bSecondLook): Column, with each number of the second look as the parameter of its name with "Second" before it (ApplySecondLook), and between the two by the red of
	 * the vertex colour (1: the first look). Where the plugin's content has none: Column.
	 */
	ColumnTwoLooks,
	/**
	 * Experimental. A current in a wide column (M_SomaLiquidCurrent; USomaLiquidPillarComponent::MakeCurrent, which says what its mesh tells it), and that once it has set into ice (M_SomaLiquidCurrentIce): solid, as whatever is in the engine's water has to be, but for the pixels that they leave out so that what is
	 * behind them is seen dimly. Both read where the column stands and its light as Column does ("ColumnAt", "ColumnUp", "ColumnSize", "LitEnds", "LitIn", "LitDeep"), "ColumnRuns" is how fast the current runs, and "Hides" how much of what is behind them they hide (1: as it comes, 0: they aren't seen). Not ones to give a liquid.
	 */
	Current,
	CurrentIce,
};

/** Experimental. A joint of somebody who is inside a creature made of liquid, for the skin that its mesh wears (USomaLiquidMaterials::PushWorn). All of it in the mesh's own space, as its bones are in it. */
USTRUCT(BlueprintType)
struct SOMALIQUID_API FSomaWornJoint
{
	GENERATED_BODY()

	/** Where it is for as long as it pushes nothing (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FVector Is = FVector::ZeroVector;

	/** By how much it is somewhere else now (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	FVector Goes = FVector::ZeroVector;

	/** How thick they are there: half of that (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid", meta = (ClampMin = "0"))
	float Radius = 5.f;

	/** A limb goes on from it to the next joint in the list. Off: it is the last one of its row. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soma|Liquid")
	bool bGoesOn = true;
};

/** Experimental. The plugin's materials for a liquid's surfaces, and a liquid's look on them. (What a liquid is, and the presets: USomaLiquids.) */
UCLASS()
class SOMALIQUID_API USomaLiquidMaterials : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The plugin's material for a surface of a liquid (Plugins/SomaLiquid/Content/Liquid). Null, with a warning once, if the plugin's content is not there. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static UMaterialInterface* BaseMaterial(ESomaLiquidSurface Surface);

	/**
	 * Experimental. The plugin's material that a liquid of a look has on a surface: BaseMaterial, but for a metal (its Metal over 0.5) the solid ones, Metal in place of Loose and MetalPool in place of Pool. MakeMaterial goes by it. Whoever gives an instance another look
	 * (ApplyLook) asks first whether what it was made of is still the one for that, and makes a new one where it isn't.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static UMaterialInterface* MaterialFor(ESomaLiquidSurface Surface, const FSomaLiquidLook& Look);

	/**
	 * An instance of the plugin's material for a surface, with a look's numbers set on it. bLeft, for a film: the
	 * coat left where loose liquid has run (CoatShowsLeft), not a pool's. bShallow, for a pool: one that barely
	 * covers a floor. Null if the plugin's content is not there.
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static UMaterialInstanceDynamic* MakeMaterial(UObject* Outer, ESomaLiquidSurface Surface, const FSomaLiquidLook& Look, bool bLeft = false, bool bShallow = false);

	/**
	 * For a loading screen, or a look round in the dark before play: loose liquid with nothing in it, hung on On (at At, in its space), so that what draws such liquid is drawn once and the graphics chip has the programs for it.
	 * Where they aren't made beforehand (the editor's program doesn't do it), they are made as the first drop comes into sight, and that frame waits: 1 ms each if the chip has them in its store, 20 to 50 where it hasn't.
	 * It has to be before the camera for a frame or two, and goes with On's actor. (The programs that move the liquid and shape its skin: FSomaFluidGpu::MakesReady.)
	 * bMelted: and what something solid melts into, for a level that has that (USomaMeltComponent). Melts: things that can, and their Neighbours, one in each look: each is photographed once, small, as it is before one melts, for that
	 * is drawn in a way of its own too.
	 */
	static void MakesReady(USceneComponent* On, const FVector& At, bool bMelted = false, TConstArrayView<UPrimitiveComponent*> Melts = {});

	/**
	 * An instance of the plugin's material for several looks in one (ESomaLiquidSurface::Mixed), with these in its table, eight at the most: each point
	 * of the mesh that it is drawn on says with its second to fifth texture coordinates how much of each there is. Null if the plugin's content is not there.
	 */
	static UMaterialInstanceDynamic* MakeMixed(UObject* Outer, TConstArrayView<FSomaLiquidLook> Looks);

	/** Sets a look's numbers on an instance of one of the plugin's liquid materials (each as the parameter of its name). */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void ApplyLook(UMaterialInstanceDynamic* To, const FSomaLiquidLook& Look, bool bLeft = false, bool bShallow = false);

	/** Experimental. Sets the numbers of the second look on an instance of the material for a column of two looks (ESomaLiquidSurface::ColumnTwoLooks). */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void ApplySecondLook(UMaterialInstanceDynamic* To, const FSomaLiquidLook& Look);

	/**
	 * Somebody inside a creature pushes against the skin that its mesh wears (an instance of the plugin's material for that, ESomaLiquidSurface::Worn): each of their limbs, given as rows of joints, takes along the part of it that it pushes against, by
	 * as much as it is away from its place, and the skin is drawn out round that. Of those that are away from theirs so many joints at the most as WornJoints says; the rest is left out. None, or none that is away from its place: the skin is as the mesh has it, and that costs nothing.
	 * (What it costs otherwise goes by the corners of the mesh, for it is worked out at each of them several times a frame: one that is seen from near does well with a lighter level of detail meanwhile.) Told in each frame in which anything moves. The red of the mesh's vertex colours says how much of that each part of its skin does: 0 of it stays where it is whatever pushes. (A mesh without any: all of it goes along.)
	 */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void PushWorn(UMaterialInstanceDynamic* To, const TArray<FSomaWornJoint>& Joints);
	static constexpr int32 WornJoints = 20;

	/** What of such a skin is further behind a plane than a finger is wide (2 cm) is laid flat there: for a creature that comes out of a wall, and is not to be seen behind it. In the world; the plane's normal points out of the wall. Told once. CutWornNothing: all of it is as the mesh has it. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void CutWorn(UMaterialInstanceDynamic* To, const FPlane& Wall);
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void CutWornNothing(UMaterialInstanceDynamic* To);

	/** What lies over such a skin in the plugin's material for that (ESomaLiquidSurface::Rime) is pushed out and cut as the skin (Worn) is right now: told in each frame for as long as it lies there. No skin of that kind: it lies on the mesh as that is. */
	UFUNCTION(BlueprintCallable, Category = "Soma|Liquid")
	static void GoesWithWorn(UMaterialInstanceDynamic* Over, UMaterialInstanceDynamic* Worn);

	/**
	 * Looks as the material of several liquids reads them (ESomaLiquidSurface::Mixed): a row for each, every number of it
	 * at its place in the row. Row: how many of its four-number texels there are in a row; PlaceOf: which texel a number of
	 * FSomaLiquidLook is in, and at which of its four places it begins (a colour is at the first three). False if a look has none of that name.
	 */
	static int32 LooksRow();
	static bool PlaceOf(FName Number, int32& OutTexel, int32& OutPart);
	static void LooksOf(const FSomaLiquidLook& Look, TArrayView<FLinearColor> OutRow);
};
