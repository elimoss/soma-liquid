#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class FRHITexture;
class FSomaThickCoat;
class FSomaWetMapGpu;
class UMaterialInstanceDynamic;
class USomaFilmCopy;
class USkinnedAsset;
class USkinnedMeshComponent;
class UMaterialInterface;
class UTextureRenderTarget2D;
class UWorld;
struct FSomaLiquidLook;
struct FSomaWetFeet;
struct FSomaWetMapMesh;

/**
 * The film that liquid leaves on a skinned mesh: how wet each place is, and with which of up to four liquids, in a map
 * over the mesh's own texture space (about a millimetre and a half to a texel), painted on the graphics chip from where
 * the liquid lies in the world (SomaWetMap.usf) and drawn as an overlay on the mesh itself (M_SomaLiquidFilmMap). A
 * body and a head that is a mesh of its own are painted by the same rule from the same liquid, so that what lies
 * across the line where they meet is one film; and which liquid lies where is kept at each texel, so that what lies on
 * the chest does not change what is seen on the brow. One map for a mesh, whatever wets it.
 *
 * It is laid out beside the game, once. Where the mesh's materials have the same places in the texture, each for something else, or its left and right have one texture
 * between them, mirrored (Epic's mannequins: both), the map has a page for each, and each material of the mesh is drawn with an instance that says which are its own.
 * A mesh that has different places at one place of its texture all the same can have none (Fails). A component that is given another mesh to draw has another map
 * from then on, and the one it had fails.
 *
 * A liquid whose look says so (FSomaLiquidLook::CoatThick) leaves a coat with a thickness on top of its film, that runs down the mesh (FSomaThickCoat). While there is any on the mesh, film and coat are drawn by one material (M_SomaLiquidThick) in place of the film's.
 */
class FSomaWetMap : public TSharedFromThis<FSomaWetMap>
{
public:
	/** The mesh's map, or none yet: that of the mesh the component draws now. */
	static TSharedPtr<FSomaWetMap> Find(const USkinnedMeshComponent* Mesh);
	/**
	 * The mesh's map: the one it has, or a new one. Lod: the level of detail that has the vertices the map is painted by.
	 * Rest, Faces: where they are at rest and how they face; Triangles: of those; VertexOf: which of the mesh's own
	 * vertices each is (none: the same). It is laid out from copies of these. bCloth: it is a cloth, whose weave most
	 * films do not level. Null if the mesh cannot be read.
	 */
	SOMALIQUID_API static TSharedPtr<FSomaWetMap> Of(USkinnedMeshComponent* Mesh, int32 Lod, TConstArrayView<FVector3f> Rest, TConstArrayView<FVector3f> Faces, TConstArrayView<uint32> Triangles, TConstArrayView<int32> VertexOf,
		bool bCloth = false);
	/**
	 * The map of something that another plugin fits on a body: a cloth, laid out as it is made, by the vertices of its first level of detail, which the
	 * frames it is fitted in have in their order. Num: how many those are. Null if it cannot be read, or has another number of them.
	 */
	SOMALIQUID_API static TSharedPtr<FSomaWetMap> OfWorn(USkinnedMeshComponent* Mesh, int32 Num);
	/** Whether maps can be painted at all here. */
	SOMALIQUID_API static bool CanBe();
	~FSomaWetMap();

	/** Laid out, so that it can be painted. From the first time that it says so the map has its memory on the graphics chip. */
	SOMALIQUID_API bool IsReady();
	/** It cannot be: the film has to be shown some other way. */
	SOMALIQUID_API bool Fails();
	/** How far from the midst of a tile of the map its other texels lie (cm: FSomaWetFeet::Sort). */
	float Reaches() const;
	float TexelWide() const;
	SOMALIQUID_API int32 NumVertices() const;
	/** Whether what lies at one of its vertices is seen by the map (it is of a material that shows it: a head's skin, and not its teeth). */
	SOMALIQUID_API bool Shows(int32 Vertex) const;

	/**
	 * Which of the four a liquid of Who's has, with its look as that is now: the same on every mesh of an actor's skin. A fifth goes with the one it looks most like.
	 * bLeft: a film left by loose liquid, not by a pool. DriesIn: how long that takes to dry, for a copy of it (s; 0: it does not).
	 */
	SOMALIQUID_API uint32 ChannelOf(const void* Who, int32 Liquid, const FSomaLiquidLook& Look, bool bLeft, float DriesIn = 0.f);
	/**
	 * For whoever has liquid about that leaves a thick coat (FSomaLiquidLook::CoatThick): begins to lay one out for this mesh, once its film is laid out, so that the coat is there with the first of the liquid that comes to it.
	 * Called now and then. True if it was begun just now: the mesh is read for it on the game's thread, which takes some milliseconds. Nothing is taken of the graphics chip's memory. Without soma.ThickCoatAhead it does nothing.
	 */
	SOMALIQUID_API bool Prepares();
	/** Whether that is over with: the coat is laid out, or there will be none on this mesh. */
	SOMALIQUID_API bool IsPrepared();
	/** Sees to it that what is painted is drawn on the mesh: called each frame while there is liquid about, of a mesh that has any on it, whether more comes to it or not. */
	SOMALIQUID_API void Show();
	/** Paints what lies on it: where each of its vertices is now, in the space of the feet (the drawing thread waits for that, if it is still being worked out), and which of the four each liquid is (four bits each). */
	void Paint(UE::Tasks::TTask<TArray<FVector3f>>&& Places, const TSharedRef<const FSomaWetFeet, ESPMode::ThreadSafe>& Feet, const FUintVector2& Channels);
	/** Wets it with one of its four as wet as each of its vertices is said to be (0 to 1). Not until it is ready. NoChannel: with none of them, so that each place is only so much drier. */
	SOMALIQUID_API void PaintVertices(TArray<float>&& HowWet, uint32 Channel);
	static constexpr uint32 NoChannel = 15;
	/**
	 * Takes what Who has wetted it with off again at some places: by so much at each of its vertices (0 to 1), once and for all. What others have wetted it with stays there, unless it looks the same (they have one of the four between
	 * them). For a film that goes piece by piece: dried as a whole (Dry) and painted anew, the rest of it would be out of the picture, or show what is under it, until all who paint the map have done so again.
	 */
	SOMALIQUID_API void Bares(const void* Who, TArray<float>&& HowMuch);
	/** The mesh is in a pool now whose liquid wets this map: at what height in the world its surface is (cm). Called each frame while it is. For the thick coat, which is a fresh one again on whatever comes out. */
	SOMALIQUID_API void Dips(double Surface);
	/** For whoever checks what is drawn (SomaWetSeams): the map itself, and how the four look by it, as the material has them. None until it is ready. */
	UTextureRenderTarget2D* GetPicture() const { return Map.Get(); }
	void GetLooks(TArray<FLinearColor>& Out) const;
	/** Where in the map (0 to 1) a place of the texture is, on one of the mesh's materials, and where that lies on the mesh as it is or mirrored. */
	FVector2f PlaceOf(int32 Slot, bool bMirrored, const FVector2f& UV) const;
	/** Lets what Who has wetted it with dry by so much (1: wholly): all of it, or one liquid of theirs. True if there is less of it to be seen now. */
	SOMALIQUID_API bool Dries(const void* Who, float Much, int32 Liquid = INDEX_NONE);
	/**
	 * Dry again of what Who has wetted it with: of all of it, or of one liquid of theirs. bButShared: not where another has wetted it with
	 * what looks the same (they have one of the four between them), for that is still there.
	 */
	SOMALIQUID_API void Dry(const void* Who, int32 Liquid = INDEX_NONE, bool bButShared = false);
	/** What lies on it, as it is now. Null: nothing has wetted it, or it isn't ready. */
	USomaFilmCopy* Copies() const;
	/** What was copied of one of the same mesh lies on it from now on, whatever did before, and is Who's: each of the copy's four has the same of this one's. It dries by Dries. False: it isn't ready, or is laid out otherwise. */
	SOMALIQUID_API bool TakesOver(const void* Who, const USomaFilmCopy& Is);

private:
	/** The look by which a thick coat of a liquid is drawn and moved: Had, if that is the same still. Null for a liquid that leaves a film only. */
	static TSharedPtr<const FSomaLiquidLook> ThickLook(const FSomaLiquidLook& Look, const TSharedPtr<const FSomaLiquidLook>& Had);

	/**
	 * Which liquid has which of the four, and how it looks. One for all the skin of an actor, of however many meshes that is (a body, and a head that is a mesh of its own): so a liquid looks the same on both
	 * sides of where two of them meet, also where there are more than four, and one has to go as another. A cloth has one to itself, for on that a film looks otherwise.
	 */
	struct FFour
	{
		/** One of them: whose liquids have it, and on which of the maps (the first says how it looks; with none it is free). */
		struct FUser
		{
			const void* Who = nullptr;
			int32 Liquid = INDEX_NONE;
			const FSomaWetMap* On = nullptr;
		};
		struct FChannel
		{
			TArray<FUser, TInlineAllocator<4>> Users;
			FLinearColor Colour = FLinearColor::Transparent;
			FLinearColor Coat = FLinearColor::Transparent;
			FLinearColor Tint = FLinearColor::Transparent;
			float DriesIn = 0.f;
			/** The look of a liquid that leaves a thick coat as well. */
			TSharedPtr<const FSomaLiquidLook> Thick;
		};
		TArray<FChannel, TInlineAllocator<4>> Each;
		/** The maps that go by it. */
		TArray<FSomaWetMap*, TInlineAllocator<2>> Maps;
	};
	/** Its places are laid out: it can be painted once it has its memory. If it can't be, it fails from then on. */
	bool IsLaid();
	/** One of the four looks as is said there now. */
	void Dresses(int32 Channel);
	/** It has no part in the four any more. */
	void Leaves();
	/** Nothing of it is drawn any more. */
	void TakeOff();
	/** Tells the coats their pages, as its actor's scale is now. */
	void Turns();
	TFunction<FRHITexture*()> Target() const;
	static TFunction<FRHITexture*()> TextureOf(const UTextureRenderTarget2D* Is);

	TWeakObjectPtr<USkinnedMeshComponent> Mesh;
	/** Which mesh that drew as it was laid out. */
	TWeakObjectPtr<const USkinnedAsset> Drew;
	TSharedPtr<FSomaWetMapGpu, ESPMode::ThreadSafe> Gpu;
	UE::Tasks::TTask<bool> Laying;
	bool bAsked = false;
	bool bLaid = false;
	bool bReady = false;
	bool bFailed = false;
	bool bOnCloth = false;
	TStrongObjectPtr<UTextureRenderTarget2D> Map;
	/** What it is drawn with, over the mesh's own materials: one for all of these that have the same pages of the map (where their texture lies as it is, and where mirrored). */
	struct FCoat
	{
		FVector4f Pages[2];
		TStrongObjectPtr<UMaterialInstanceDynamic> Is;
		/** With the thick coat on top of the film, while there is one. */
		TStrongObjectPtr<UMaterialInstanceDynamic> Thick;

		UMaterialInstanceDynamic* Drawn() const { return Thick.IsValid() ? Thick.Get() : Is.Get(); }
		bool Has(const UMaterialInterface* Material) const;
	};
	TArray<FCoat, TInlineAllocator<1>> Coats;
	/** What one of the mesh's materials is drawn over with now. */
	UMaterialInstanceDynamic* CoatOf(int32 Slot) const;
	/** Its actor is mirrored itself, by a scale below zero: then what lies as it is is mirrored, and the other way round. */
	bool bTurned = false;
	TSharedPtr<FFour> Four;
	/** What is still to dry off this map of each of the four (out of 255). */
	float Owes[4] = { 0.f, 0.f, 0.f, 0.f };
	TArray<int32> SlotAt;
	TArray<int32> On;
	double ShownAt = -1.e9;

	/** The thick coat, from when the first liquid that leaves one has come to the mesh, or may (Prepares). It lets go of its memory on the graphics chip some time after the last of the liquid has gone. And what it is laid out from. */
	TSharedPtr<FSomaThickCoat> Thick;
	TSharedPtr<const FSomaWetMapMesh, ESPMode::ThreadSafe> Read;
	int32 LodOf = 0;
	TArray<int32> VertexIs;
	/** Nothing with a thick coat lies on it, and for how long now (s). */
	bool bThin = true;
	float ThinFor = 0.f;
	/** How thick a fresh coat of each of the four is that lies on this mesh (cm). */
	FVector4f Thicks() const;
	/** Makes the thick coat, moves it, draws it and lets go of it again, as what lies on the mesh asks for. */
	void Thickens(float DeltaTime);
	/** Every map of a world, once a tick, after whatever wets them. */
	static void ThickenAll(const UWorld* World, float DeltaTime);
};
