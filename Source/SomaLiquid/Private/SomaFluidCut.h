#pragma once

#include "CoreMinimal.h"

/**
 * Where a liquid was cut out of: for one that something solid has melted into (FSomaFluidSolver::CutFrom). Each particle keeps where it was in that thing (cm, along the world's axes
 * as they were then) and a number of its own beside, and each point of the skin says where it would have been itself: by what the particles round it say, and by how they lie round it now.
 * So the liquid's material can look there as the thing did, and its pattern is carried off, drawn out and folded with the liquid.
 *
 * The plain mean of what they say would be a smeared picture, for a point of the skin lies to one side of the middle of those that reach it. So how what they say goes along with where
 * they are is found as well, and followed from their middle to the point: as long as all of them have only been moved, turned or drawn out together (and before it melts, when none has
 * gone anywhere) the point has its own true place, to the last digit. Where too few reach a point to say how it goes on in some direction, as in a drop by itself, it goes on as it did in the thing.
 */
struct FSomaFluidCut
{
	/** What is said at the place that it was found for, and how much more a centimetre further along each axis. */
	FVector4f Here = FVector4f(ForceInitToZero);
	FVector4f Per[3] = { FVector4f(ForceInitToZero), FVector4f(ForceInitToZero), FVector4f(ForceInitToZero) };

	FORCEINLINE FVector4f At(const FVector3f& Off) const
	{
		return Here + Off.X * Per[0] + Off.Y * Per[1] + Off.Z * Per[2];
	}

	/** What a particle by itself says at a place so far from it. */
	static FVector4f Alone(const FVector4f& What, const FVector3f& Off)
	{
		return FVector4f(What.X + Off.X, What.Y + Off.Y, What.Z + Off.Z, What.W);
	}

	/** Along a direction in which the particles lie closer together than this (cm, squared), what they say does not count for how it goes on there. Spacing: how far apart they are at rest. */
	static float Firm(float Spacing)
	{
		return 0.0225f * Spacing * Spacing;
	}
};

/** What a skin is told of the particles that it is laid round, to say where each point of it was. Nothing: they weren't cut out of anything. */
struct FSomaFluidCutOut
{
	/**
	 * Where each particle was (FSomaFluidSolver::CutFrom), and where it is. That is not the middle of what it is drawn as, which is evened out among its neighbours' and so lies up to
	 * half a particle further in at the liquid's surface: by that, what has not moved at all would seem to have.
	 */
	TConstArrayView<FVector4f> From;
	TConstArrayView<FVector3f> At;
	/** How far apart they are at rest (cm). */
	float Spacing = 0.f;
};

/** What the particles round a place say, summed up. (SkinLooksCS in SomaFluidSkin.usf has the same.) */
struct FSomaFluidCutSum
{
	/** How much says so; and by that, summed: where they are, seen from the place (cm), and what they say. */
	float Says = 0.f;
	FVector3f Off = FVector3f::ZeroVector;
	FVector4f Told = FVector4f(ForceInitToZero);
	/** Where they are times itself (xx, yy, zz, xy, xz, yz), and what they say times how far along each axis they are. */
	float OffOff[6] = {};
	FVector4f ToldOff[3] = { FVector4f(ForceInitToZero), FVector4f(ForceInitToZero), FVector4f(ForceInitToZero) };

	/** One of them: by how much it says, where it is (seen from the place) and what it says (better less what any one of them says: the sums then keep to small numbers). */
	FORCEINLINE void Add(float By, const FVector3f& Where, const FVector4f& What)
	{
		const FVector3f Moved = By * Where;
		Says += By;
		Off += Moved;
		Told += By * What;
		OffOff[0] += Moved.X * Where.X;
		OffOff[1] += Moved.Y * Where.Y;
		OffOff[2] += Moved.Z * Where.Z;
		OffOff[3] += Moved.X * Where.Y;
		OffOff[4] += Moved.X * Where.Z;
		OffOff[5] += Moved.Y * Where.Z;
		ToldOff[0] += Moved.X * What;
		ToldOff[1] += Moved.Y * What;
		ToldOff[2] += Moved.Z * What;
	}

	/** What they come to at the place and round it: the straight way through what they say that fits it best. */
	FSomaFluidCut Fit(float Firm) const
	{
		const float Over = 1.f / FMath::Max(Says, 1.e-20f);
		const FVector3f Middle = Over * Off;
		const FVector4f Mean = Over * Told;
		const FVector4f Goes[3] = { Over * ToldOff[0] - Middle.X * Mean, Over * ToldOff[1] - Middle.Y * Mean, Over * ToldOff[2] - Middle.Z * Mean };
		const float Xx = Over * OffOff[0] - Middle.X * Middle.X + Firm, Yy = Over * OffOff[1] - Middle.Y * Middle.Y + Firm, Zz = Over * OffOff[2] - Middle.Z * Middle.Z + Firm;
		const float Xy = Over * OffOff[3] - Middle.X * Middle.Y, Xz = Over * OffOff[4] - Middle.X * Middle.Z, Yz = Over * OffOff[5] - Middle.Y * Middle.Z;
		// (how they lie, turned round; and what they say through that)
		const float A = Yy * Zz - Yz * Yz, B = Xz * Yz - Xy * Zz, C = Xy * Yz - Xz * Yy;
		const float OverAll = 1.f / FMath::Max(Xx * A + Xy * B + Xz * C, 1.e-20f);
		const float Back[3][3] = { { OverAll * A, OverAll * B, OverAll * C }, { OverAll * B, OverAll * (Xx * Zz - Xz * Xz), OverAll * (Xy * Xz - Xx * Yz) }, { OverAll * C, OverAll * (Xy * Xz - Xx * Yz), OverAll * (Xx * Yy - Xy * Xy) } };
		FSomaFluidCut Out;
		for (int32 k = 0; k < 3; ++k)
		{
			Out.Per[k] = Back[0][k] * Goes[0] + Back[1][k] * Goes[1] + Back[2][k] * Goes[2] + FVector4f(Firm * Back[0][k], Firm * Back[1][k], Firm * Back[2][k], 0.f);
		}
		Out.Here = Mean - Middle.X * Out.Per[0] - Middle.Y * Out.Per[1] - Middle.Z * Out.Per[2];
		return Out;
	}
};
