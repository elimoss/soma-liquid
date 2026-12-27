#pragma once

#include "CoreMinimal.h"

/**
 * The room about something scattered: all that is within reach of any of so many places, or of the way that each is going, in blocks of
 * a centimetre or a few. The loose liquid's particles are put into one each frame, and whatever has many points (a skin,
 * what is worn) is asked what of it comes into that: the rest is nothing to the liquid, and is not brought over, sorted, or even
 * worked out.
 * (One box round all of the liquid says little of that: with a few drops on somebody's hair and a few by their feet the whole of a body is
 * in it, with all that it wears; and with a pool in the next room it is so without a drop on it.)
 */
class FSomaFluidRoom
{
public:
	/**
	 * Begins one with nothing in it. Within: nothing outside of this will be asked about, and what is put in counts as far as it reaches
	 * into it (not valid: there is nothing to ask about). Num: about how many places will be put in: the more, the larger the blocks.
	 * Least: no block is to be smaller than this (cm).
	 */
	void Begins(const FBox3f& Within, int32 Num, float Least = 1.f);
	/** Puts in all that is within Reach of the straight way from one place to another. */
	void Add(const FVector3f& From, const FVector3f& To, float Reach);
	/** Instead of all that: whatever lies in this box is in it. */
	void Whole(const FBox3f& Round);
	bool IsWhole() const { return Box.IsValid != 0; }

	/** Whether a place is in it. (By blocks: what is up to two of them further off than was asked for may count as well, and nothing that is nearer is missed.) */
	FORCEINLINE bool Has(const FVector3f& Place) const
	{
		if (Box.IsValid)
		{
			return Box.IsInside(Place);
		}
		const FVector3f In = (Place - Low) * Over;
		if (!(In.X >= 0.f && In.Y >= 0.f && In.Z >= 0.f && In.X < Top.X && In.Y < Top.Y && In.Z < Top.Z))
		{
			return false;
		}
		const int32 X = int32(In.X);
		return ((Fine.Bits[(int32(In.Z) * Fine.Blocks.Y + int32(In.Y)) * Fine.Words + (X >> 6)] >> (X & 63)) & 1) != 0;
	}
	/** Whether any of a box is. */
	bool Meets(const FBox3f& With) const;

	/** How far across a block is (cm). */
	float GetWide() const { return Wide; }

private:
	/** Blocks side by side, a bit each: along X in words of sixty-four, those in rows along Y, and the rows in layers along Z. */
	struct FBlocks
	{
		FIntVector Blocks = FIntVector::ZeroValue;
		int32 Words = 0;
		TArray<uint64> Bits;

		void Begins(const FIntVector& Num);
		/** Those from First to Last of a row (both within it): all of them put in; and whether any is in. */
		void Fills(int32 Y, int32 Z, int32 First, int32 Last);
		bool Any(int32 Y, int32 Z, int32 First, int32 Last) const;
	};
	/** (Whole) */
	FBox3f Box = FBox3f(ForceInit);
	FBlocks Fine;
	/** The same in blocks four times as far across, for telling at once where there is nothing. */
	FBlocks Coarse;
	FVector3f Low = FVector3f::ZeroVector;
	FVector3f Top = FVector3f::ZeroVector;
	float Wide = 1.f;
	float Over = 1.f;
	/** The blocks that something was put round last, and how far (in half blocks): of many places in one block the first does for all. */
	struct FDid
	{
		FIntVector Block;
		int32 Reaches;
	};
	static constexpr int32 Lately = 1024;
	TArray<FDid> Did;

	void Ball(const FVector3f& At, int32 Reaches);
};
