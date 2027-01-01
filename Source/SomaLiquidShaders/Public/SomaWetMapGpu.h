#pragma once

#include "Containers/StaticArray.h"
#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "Templates/RefCounting.h"

class FRDGPooledBuffer;
class FRHITexture;
class FSomaThickCoatGpu;

/** What wets surfaces in a frame: the places under what lies on something, sorted for the chip to look through (SomaWetMap.usf). */
struct SOMALIQUIDSHADERS_API FSomaWetFeet
{
	/** Each place (w: which liquid) and the way the surface faces there (w: for how much it counts); as they come, and sorted by Sort(). */
	TArray<FVector4f> At;
	TArray<FVector4f> Faces;
	/** How far round it each wets (cm). */
	float Radius = 1.f;

	TArray<FVector4f> SortedAt;
	TArray<FVector4f> SortedFaces;
	TArray<uint32> Start;
	TArray<uint32> WideBits;
	float WideCell = 4.f;

	void Reset();
	void Add(const FVector3f& Where, const FVector3f& Facing, float Much, uint32 Liquid);
	/** Puts them in the buckets of a grid. Reaches: how far from the midst of a tile of a map its other texels lie at the most (cm). */
	void Sort(float Reaches);
};

/** A mesh, for its map to be laid out from. */
struct SOMALIQUIDSHADERS_API FSomaWetMapMesh
{
	/** Its vertices as it stands at rest: where each is, the way it faces, its place in the texture, and whether that lies mirrored there (empty: nowhere). */
	TArray<FVector3f> Rest;
	TArray<FVector3f> Faces;
	TArray<FVector2f> UV;
	TArray<bool> Mirrored;
	/** Its triangles, and which of its materials each is drawn in. */
	TArray<uint32> Triangles;
	TArray<int32> SlotOf;
	/** Some of its vertices at each level of detail it is drawn at: these say which materials show the map (below). */
	struct FPlace
	{
		int32 Slot;
		bool bMirrored;
		FVector2f UV;
		FVector3f Rest;
	};
	TArray<FPlace> Places;
};

/**
 * A map of what a mesh has been wetted with. Laid out once for the mesh (Lay), from where its texture has each of its
 * triangles; then painted, each frame that anything lies on it, from where its vertices are. The painting is asked
 * for and not waited for.
 */
class SOMALIQUIDSHADERS_API FSomaWetMapGpu : public TSharedFromThis<FSomaWetMapGpu, ESPMode::ThreadSafe>
{
public:
	FSomaWetMapGpu();
	~FSomaWetMapGpu();
	FSomaWetMapGpu(const FSomaWetMapGpu&) = delete;
	FSomaWetMapGpu& operator=(const FSomaWetMapGpu&) = delete;

	/**
	 * Lays the map out: which texels lie on which triangle. On any thread, once. It is as the mesh's texture is, and one page, if each place of the
	 * mesh has a place of its own there. A material that finds its place taken by one with more of the mesh gets a page to itself beside the first; and one
	 * whose texture lies on two places of the mesh, on the one mirrored (a body's left and right), one for each way round. Not one that is a small part
	 * of the mesh (teeth, that have the face's texture space over again): that is left out. TexelCm: how much of the mesh a texel is to be, about. bPages: off, it
	 * is one page whatever the mesh is like. False if there are different places of the mesh at one place of a page all the same, so that it can have no map
	 * (or if its pages are too many for one).
	 */
	bool Lay(const FSomaWetMapMesh& Mesh, float TexelCm, bool bPages = true);
	/** The materials that show the map: those that have, at their places in the texture, the places of the mesh that the map has there. */
	const TArray<int32>& Slots() const { return SlotsIn; }
	FIntPoint Size() const { return Across; }
	int32 NumPages() const { return Pages; }
	/** The page that one of the materials has, for where its texture lies on the mesh as it is or mirrored: where in the map it begins (x, y), and how much of the map it is across and down. All of it: 0, 0, 1, 1. */
	FVector4f PageOf(int32 Slot, bool bMirrored) const;
	/** Where in a map of so many texels a place in the texture is that has this page. M_SomaLiquidFilmMap reads it there. */
	static FVector2f PlaceOn(const FVector4f& Page, const FIntPoint& Size, const FVector2f& UV);
	/** For whoever checks how it is laid out: three numbers for each texel (SomaWetMap.usf). */
	const TArray<uint32>& Lies() const { return Texels; }
	int32 NumTexels() const { return Texels.Num() / 3; }
	int32 NumTiles() const { return Tiles.Num(); }
	int32 NumVertices() const { return Vertices; }
	/** How wide a texel is on the mesh (cm), and how much of what it has is there twice (0 to 1). */
	float TexelWide() const { return Wide; }
	float Doubled() const { return Twice; }
	/** How far from the midst of a tile its other texels lie, but for the few widest (cm). */
	float Reaches() const { return TileReaches; }

	/**
	 * Paints what lies on it into a texture that shaders can write to (Target, asked for on the drawing thread).
	 * Places: where each vertex is now; the drawing thread waits for that, if it is still being worked out. ChannelOf: which of the map's four each liquid is (four bits each; 15: none).
	 * bTurned: the mesh is mirrored where it stands (scaled by a number below zero), so that its triangles go round the other way.
	 * Coat: a thick coat on the same mesh, which what lies there feeds as well; Thick: how thick a fresh coat of each of the four is (cm; 0: a film only).
	 */
	void Paint(TFunction<FRHITexture*()>&& Target, UE::Tasks::TTask<TArray<FVector3f>>&& Places, const TSharedRef<const FSomaWetFeet, ESPMode::ThreadSafe>& Feet, const FUintVector2& ChannelOf, bool bTurned,
		const TSharedPtr<FSomaThickCoatGpu, ESPMode::ThreadSafe>& Coat = nullptr, const FVector4f& Thick = FVector4f(0.f, 0.f, 0.f, 0.f));
	/** Hands its lay over to the chip and sets aside there what it keeps for each texel: 16 bytes a texel, 40 MB for all of a body's skin. Left until something is painted, the chip stands still for that in the very frame that the first drop lies on it. */
	void MakesReady(TFunction<FRHITexture*()>&& Target);
	/**
	 * Wets it with one of its four (Channel) as wet as each vertex is said to be (0 to 1). Bares, if it isn't 0: a bit for each of the four that are taken off each vertex by so much instead (1: wholly). The others stay as they
	 * are, and Channel is not looked at.
	 */
	void PaintVertices(TFunction<FRHITexture*()>&& Target, TArray<float>&& HowWet, uint32 Channel, uint32 Bares = 0);
	/** Dries it by so much of each of the four (out of 255). */
	void Dries(TFunction<FRHITexture*()>&& Target, const FUintVector4& Less);
	/** It has what that one has from now on, whatever it had: one that was copied of a map of the same lay (Copies). */
	void TakesOver(TFunction<FRHITexture*()>&& Target, TFunction<FRHITexture*()>&& From);
	/** The one texture as it is now into the other, which is as large and of the same kind. */
	static void Copies(TFunction<FRHITexture*()>&& From, TFunction<FRHITexture*()>&& To);

private:
	struct FPass;
	FIntPoint Across = FIntPoint::ZeroValue;
	int32 Pages = 0;
	/** Which page each material has, for either way round. */
	TMap<int32, TStaticArray<FVector4f, 2>> PagesOf;
	int32 Vertices = 0;
	float Wide = 0.f;
	float Twice = 0.f;
	float Side = 1.f;
	float TileReaches = 1.f;
	TArray<uint32> Texels;
	TArray<FUintVector4> Tiles;
	TArray<uint32> Corners;
	TArray<int32> SlotsIn;
	/** On the chip: the lay of the map, and what it has at each texel. */
	TRefCountPtr<FRDGPooledBuffer> TexelsThere;
	TRefCountPtr<FRDGPooledBuffer> TilesThere;
	TRefCountPtr<FRDGPooledBuffer> CornersThere;
	TRefCountPtr<FRDGPooledBuffer> KeptThere;
};
