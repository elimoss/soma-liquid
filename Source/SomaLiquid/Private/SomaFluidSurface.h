#pragma once

#include "CoreMinimal.h"
#include "SomaFluidCut.h"

struct FSomaFluidBlob;
struct FSomaFluidLayer;

/**
 * The surface of a liquid that is made of particles (FSomaFluidSolver): one smooth skin over all of them, worked
 * out anew each frame from where they are.
 *
 * Liquid in the air, or deep in a body of it: each particle counts for something round it, most at a middle and
 * nothing beyond a reach; the liquid is where the counts of all of them come to half of what they come to in the
 * midst of it. What a particle counts for is spread by how the liquid lies round it (FSomaFluidSolver::Shape): flat
 * at the liquid's surface, long in a string, small and round on its own.
 *
 * Liquid that lies on something solid is a layer on it: each particle's volume is spread over the solid's surface
 * round the place under it, and the skin stands as far off the solid as the volumes spread there come to. So a
 * coat, a puddle or a cap is one smooth sheet of the thickness the liquid has there, however thin it is and however
 * its particles happen to lie; it thins out to nothing at its edge; and where the two kinds of liquid meet (a
 * stream coming down on a puddle) they run into one another.
 *
 * It is worked out on a grid of points a cell apart, kept only in blocks of 8 by 8 by 8 cells where particles are,
 * and the skin is laid through the cells the surface crosses, a corner in each (surface nets), which the blocks
 * share along their faces. The way it faces at each corner is the way the counts fall off fastest there. No skin
 * is made inside what the liquid lies on.
 */
struct FSomaFluidSurface
{
	/** How far apart the points of the grid are (cm). About half the particles' spacing. */
	float CellSize = 0.3f;
	/** For looking at how it is made: 1, only the liquid that lies on something; 2, only the liquid in the air; else both. */
	int32 Parts = 0;
	/** A layer's skin is drawn at its thickness evened out over the particles round each place (as it comes). Not: at what the particles' volumes add up to there, which shows how they happen to lie. */
	bool bEvenLayers = true;
	/** How many times over the ways its corners face are evened out between neighbours: the shine then does not show how the particles happen to lie. */
	int32 EvenFacing = 2;
	/** What making it has taken in all (s), part by part, since this was last set to nothing: taking in the particles, sorting them into blocks, what they count for at each point, corners and squares, evening out how the corners face. */
	double Spent[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };

	/** The skin: its corners (in the space the particles are given in), the way it faces at each, and its triangles. */
	TArray<FVector3f> Corners;
	TArray<FVector3f> Facing;
	TArray<uint32> Indices;
	/**
	 * At each corner: how much liquid there is behind it, straight in from the way it faces (cm; no more than 4 is
	 * looked for), and whether what is behind that is something solid the liquid lies on (1) or the liquid's own far
	 * side (0). For a material that takes of the light by how much liquid it has come through: a thin body of it
	 * in the air is as deep as it is thick, whatever is far behind it.
	 */
	TArray<float> Behind;
	TArray<float> Backed;
	/** A box round it. */
	FBox3f Around = FBox3f(ForceInit);
	/** How many blocks of the grid it took. */
	int32 BlocksUsed = 0;

	/** Of Build: particles of every kind, drawn as one body. */
	static constexpr uint8 AnyKind = 255;
	/** How many looks can be told apart in one skin. */
	static constexpr int32 MostLooks = 8;
	/** For a skin over every kind, given before Build: how much of each look there is in each kind of liquid (MostLooks numbers to a kind, one in all). */
	TArray<float> KindLooks;
	/** And what it says of its corners: how much of what is there has each look (MostLooks numbers to a corner, one in all). Empty for a skin over one kind. */
	TArray<float> CornerLooks;
	/** Where each corner lies among the veins of the liquid (SomaFluidVeins.h). Empty where Build was not given any. */
	TArray<FVector2f> CornerVeins;
	/** Where each corner was in what the liquid was cut out of (SomaFluidCut.h). Empty where Build was not told. */
	TArray<FVector4f> CornerCuts;
	/** How cold the liquid is at each corner, and how far it is set solid there (0 to 1 each). Empty where Build was not told of any that is cold. */
	TArray<FVector2f> CornerCold;

	/**
	 * Works the skin out for the particles of one kind, or of all (AnyKind). Blobs: what each particle counts for and where, as liquid in
	 * the air (FSomaFluidSolver::Shaped); Layers: what of each lies on something solid (FSomaFluidSolver::Layered);
	 * Kind: which liquid each is of. Veins: for a liquid with veins, where each particle lies among them (FSomaFluidSolver::Veins).
	 * Cold: where some of it is cold, how cold each particle is (FSomaFluidSolver::ColdnessOf, and SetInCold more for one that is set solid).
	 * CutOut: for one that something has melted into, where each particle was in that.
	 */
	void Build(TConstArrayView<FSomaFluidBlob> Blobs, TConstArrayView<FSomaFluidLayer> Layers, TConstArrayView<uint8> Kind, uint8 Which, TConstArrayView<uint16> Veins = {}, TConstArrayView<uint16> Cold = {},
		const FSomaFluidCutOut& CutOut = FSomaFluidCutOut());
	static constexpr uint16 SetInCold = 256;

private:
	struct FKernel
	{
		FVector3f Middle;
		/** Half the box round what it counts for. */
		FVector3f Half;
		/** How far off a place is, as a share of its reach, squared: Xx dx dx + Yy dy dy + Zz dz dz + 2 (Xy dx dy + Xz dx dz + Yz dy dz). */
		float Xx, Yy, Zz, Xy, Xz, Yz;
		/** What it counts for at its middle. */
		float Counts;
		uint8 Kind;
		uint16 Veins;
		uint16 Cold;
		/** Which of the particles it is. */
		int32 Of;
	};
	struct FLain
	{
		/** Where the particle itself is. */
		FVector3f At;
		uint8 Kind;
		uint16 Veins;
		uint16 Cold;
		int32 Of;
		/** The place under the particle on the solid's surface, and the way the surface faces there. */
		FVector3f On;
		FVector3f Faces;
		/** The box round what it counts for: its middle and half its size. */
		FVector3f Middle;
		FVector3f Half;
		/** One over how far its volume is spread, squared; how thick that makes the layer at its middle; and how much of a particle it is. */
		float OverReach;
		float Thick;
		float Share;
		/** How thick the layer is there, evened out, and how far the particle is part of a film. */
		float Deep;
		float Film;
		/** From how far over the solid (under it, if that is less than nothing) to how far it counts. */
		float Low;
		float Top;
	};
	TArray<FKernel> Kernels;
	TArray<FLain> Lains;
	/** The blocks in use, by where they are: an open table (a key, and which block), and the blocks' places. */
	TArray<uint64> TableKey;
	TArray<int32> TableBlock;
	TArray<FIntVector> BlockAt;
	/** Which particles reach into each block: (particle, block) pairs as found, then the particles block by block. Those in the air first, then those that lie on something. */
	TArray<int32> PairBlock;
	TArray<int32> PairParticle;
	TArray<int32> BlockFirst;
	TArray<int32> BlockParticle;
	/** What the particles count for at each point of each block, and which corner of the skin each cell holds. */
	TArray<float> Field;
	TArray<int16> CellCorner;
	/**
	 * For the blocks liquid lies in on something solid (BlockLies), at each point: how thick the layer is there, how
	 * far the point is over the solid, and how much says so.
	 */
	TArray<float> Under;
	TArray<uint8> BlockLies;
	/** How many corners and how many crossed edges each block has, and then where its corners and triangles begin. */
	TArray<int32> BlockCorners;
	TArray<int32> BlockEdges;
	TArray<FVector3f> FacingNext;

	/**
	 * For a skin over every kind: how much of what is round each place has each look, at every other point of a block's
	 * grid (five a side: as fine as a particle's reach is even); and what that comes to at a corner between them.
	 * And so for the veins: the sums of where the particles round each place lie among them, and of how much says so. And for the cold: of how cold they are, how many of them are set, and how much says so.
	 * And for where the liquid was cut out of: what they say of that, less what the first of the block says (CutBase), summed, and what those sums come to.
	 */
	static constexpr int32 LooksSide = 5;
	struct FLooksRound
	{
		alignas(16) float Much[LooksSide * LooksSide * LooksSide][MostLooks];
		alignas(16) float Among[LooksSide * LooksSide * LooksSide][4];
		float Chill[LooksSide * LooksSide * LooksSide][3];
		TArray<FSomaFluidCutSum> CutSums;
		TArray<FSomaFluidCut> Cuts;
		FVector4f CutBase = FVector4f(ForceInitToZero);
		/** All that is there is of this one kind: nothing has to be blended (INDEX_NONE: there are several). */
		int32 Only = INDEX_NONE;
	};
	void LooksRound(int32 Block, bool bLooks, bool bVeined, const FSomaFluidCutOut& CutOut, FLooksRound& Out) const;
	void LooksAt(int32 Block, const FLooksRound& Round, const FVector3f& Corner, float* Out) const;
	FVector2f VeinsAt(int32 Block, const FLooksRound& Round, const FVector3f& Corner) const;
	FVector2f ColdAt(int32 Block, const FLooksRound& Round, const FVector3f& Corner) const;
	FVector4f CutAt(int32 Block, const FLooksRound& Round, const FSomaFluidCutOut& CutOut, const FVector3f& Corner) const;
	int32 FindBlock(const FIntVector& Where) const;
	int32 FindOrAddBlock(const FIntVector& Where);
};
