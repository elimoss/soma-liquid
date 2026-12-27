#pragma once

#include "CoreMinimal.h"

/**
 * The veins in a liquid that has some (FSomaLiquidLook::Veins), as molten stone has. The liquid is poured as if it had been cut out of a stone:
 * two fields that go up and down smoothly run through that stone, each particle keeps what the two were where and when it came
 * out, and the liquid's material draws a vein wherever the one or the other passes a certain value. So the veins lie in the liquid and go where it goes: they are
 * drawn out with its strings and folded where it folds, and are as sharp close up as from afar, however coarse the particles are.
 */
namespace SomaFluidVeins
{
	/** One of the fields at a place in it: mostly between -0.4 and 0.4, never beyond 1. A cell of it is 1 wide each way. */
	inline float Field(const FVector4d& At, uint32 Seed)
	{
		// (what every corner of the cell says of the place, by a slope of its own, each the more the nearer it is)
		int64 Corner[4];
		float In[4], Eased[4];
		for (int32 n = 0; n < 4; ++n)
		{
			const double Low = FMath::FloorToDouble(At[n]);
			Corner[n] = int64(Low);
			In[n] = float(At[n] - Low);
			Eased[n] = In[n] * In[n] * In[n] * (In[n] * (In[n] * 6.f - 15.f) + 10.f);
		}
		float Sum = 0.f;
		for (int32 k = 0; k < 16; ++k)
		{
			uint32 Lot = Seed;
			float By = 1.f;
			for (int32 n = 0; n < 4; ++n)
			{
				const int32 Up = (k >> n) & 1;
				Lot = (Lot ^ uint32(Corner[n] + Up)) * 0x9E3779B1u;
				Lot ^= Lot >> 15;
				By *= Up ? Eased[n] : 1.f - Eased[n];
			}
			Lot = (Lot ^ (Lot >> 13)) * 0x85EBCA6Bu;
			Lot ^= Lot >> 16;
			// (its slope: up or down along three of the four ways, and level along the fourth)
			float Says = 0.f;
			for (int32 n = 0, Bit = 2; n < 4; ++n)
			{
				if (n != int32(Lot & 3))
				{
					const float Off = In[n] - float((k >> n) & 1);
					Says += (Lot >> Bit++) & 1 ? Off : -Off;
				}
			}
			Sum += By * Says;
		}
		return Sum;
	}

	/** What a particle keeps: the two fields' values (-1 to 1), a byte each from 1 to 255, 128 in the middle (0 in both: it has no veins). */
	inline uint16 Packed(float One, float Other)
	{
		const auto Byte = [](float Value) { return uint32(128 + FMath::RoundToInt32(127.f * FMath::Clamp(Value, -1.f, 1.f))); };
		return uint16(Byte(One) | (Byte(Other) << 8));
	}

	inline FVector2f Unpacked(uint16 Kept)
	{
		return FVector2f(float(int32(Kept & 255) - 128), float(int32(Kept >> 8) - 128)) / 127.f;
	}

	/**
	 * Where a point lies that several particles have a say in: the way from the middle where they lie on average (Mean), and as far from it as they do (Squared: how far
	 * they lie from it on average, squared). Of particles that come from all over the stone, as they do once it has been stirred, the plain average is its middle, where no
	 * vein runs: stone that had splashed was the same all over. (SkinLooksCS in SomaFluidSkin.usf has the same. Never more than three times as far as the average: the way turns
	 * round where that is nought.)
	 */
	inline FVector2f Between(const FVector2f& Mean, float Squared)
	{
		return Mean * FMath::Min(FMath::Sqrt(Squared / FMath::Max(Mean.SizeSquared(), 1.e-6f)), 3.f);
	}

	/** By this much a field's value is made larger: the veins' numbers then go nearly all the way from -1 to 1. */
	constexpr float Goes = 2.f;

	/**
	 * What a particle keeps that leaves its mouth at a place (world) and a time (s) with a velocity (cm/s). Apart: how far apart the veins are (cm). What comes
	 * out of a mouth is drawn out along its way: the veins in a stream are about twice as long as they are apart. (Four times as
	 * long, a thick jet had none across it for half a metre at a time, and was a plain white pole.)
	 */
	inline uint16 Of(const FVector& At, double Time, const FVector& Velocity, float Apart)
	{
		// (how long the stream takes for that, to the nearest power of two: particles of one stream that differ a little in how fast they leave would else be
		// further apart in the stone the longer it runs)
		const double Speed = Velocity.Size(), Takes = Speed > 1.0 ? FMath::Pow(2.0, FMath::RoundToDouble(FMath::Log2(2.0 * double(Apart) / Speed))) : 1.0;
		const FVector4d Place(At.X / Apart, At.Y / Apart, At.Z / Apart, Time / Takes);
		return Packed(Goes * Field(Place, 1u), Goes * Field(Place, 2u));
	}
}
