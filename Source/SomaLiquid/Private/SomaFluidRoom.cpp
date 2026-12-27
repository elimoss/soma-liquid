#include "SomaFluidRoom.h"

/** Of the bits of one word, those from First to Last. */
static FORCEINLINE uint64 SomaFluidRoomBits(int32 First, int32 Last)
{
	return (~uint64(0) << First) & (~uint64(0) >> (63 - Last));
}

void FSomaFluidRoom::FBlocks::Begins(const FIntVector& Num)
{
	Blocks = Num;
	Words = (Num.X + 63) / 64;
	Bits.SetNumUninitialized(Words * Num.Y * Num.Z, EAllowShrinking::No);
	FMemory::Memzero(Bits.GetData(), sizeof(uint64) * Bits.Num());
}

void FSomaFluidRoom::FBlocks::Fills(int32 Y, int32 Z, int32 First, int32 Last)
{
	uint64* const Row = Bits.GetData() + (Z * Blocks.Y + Y) * Words;
	for (int32 w = First >> 6; w <= Last >> 6; ++w)
	{
		Row[w] |= SomaFluidRoomBits(FMath::Max(First - 64 * w, 0), FMath::Min(Last - 64 * w, 63));
	}
}

bool FSomaFluidRoom::FBlocks::Any(int32 Y, int32 Z, int32 First, int32 Last) const
{
	const uint64* const Row = Bits.GetData() + (Z * Blocks.Y + Y) * Words;
	for (int32 w = First >> 6; w <= Last >> 6; ++w)
	{
		if (Row[w] & SomaFluidRoomBits(FMath::Max(First - 64 * w, 0), FMath::Min(Last - 64 * w, 63)))
		{
			return true;
		}
	}
	return false;
}

void FSomaFluidRoom::Begins(const FBox3f& Within, int32 Num, float Least)
{
	// (some tens of thousands of words are cleared and gone through in no time. And the more there is to put in, the less it matters
	// how closely each is gone round: what is near one is mostly near others too)
	constexpr int64 MostWords = 32768;
	Box = FBox3f(ForceInit);
	const FVector3f Size = Within.IsValid ? Within.GetSize() : FVector3f::ZeroVector;
	Low = Within.IsValid ? Within.Min : FVector3f::ZeroVector;
	Wide = FMath::Max(Least, FMath::Clamp(FMath::Pow(float(FMath::Max(Num, 1)) / 256.f, 1.f / 3.f), 1.f, 4.f));
	FIntVector Blocks(0);
	while (Within.IsValid)
	{
		Blocks = FIntVector(FMath::FloorToInt32(FMath::Min(Size.X / Wide, 1.e6f)) + 1, FMath::FloorToInt32(FMath::Min(Size.Y / Wide, 1.e6f)) + 1, FMath::FloorToInt32(FMath::Min(Size.Z / Wide, 1.e6f)) + 1);
		if (int64((Blocks.X + 63) / 64) * Blocks.Y * Blocks.Z <= MostWords)
		{
			break;
		}
		Wide *= 1.2f;
	}
	Over = 1.f / Wide;
	Fine.Begins(Blocks);
	Coarse.Begins(FIntVector((Blocks.X + 3) / 4, (Blocks.Y + 3) / 4, (Blocks.Z + 3) / 4));
	Top = FVector3f(Blocks);
	Did.Init({ FIntVector(MIN_int32), 0 }, Lately);
}

void FSomaFluidRoom::Whole(const FBox3f& Round)
{
	Box = Round;
}

void FSomaFluidRoom::Add(const FVector3f& From, const FVector3f& To, float Reach)
{
	// (whatever does not come near: a pool in another room, a jet at the far wall. And a place that is none.)
	const FVector3f Way = To - From, Least = (FVector3f::Min(From, To) - Low) * Over, Most = (FVector3f::Max(From, To) - Low) * Over;
	const float Comes = FMath::Max(Reach, 0.f) * Over + 2.f;
	if (Fine.Bits.Num() == 0 || !(Least.X < Top.X + Comes && Least.Y < Top.Y + Comes && Least.Z < Top.Z + Comes && Most.X > -Comes && Most.Y > -Comes && Most.Z > -Comes))
	{
		return;
	}
	// (balls all along the way, half a reach from one to the next: together they are at no place more than a thirtieth narrower
	// than asked for, which the blocks' own width makes good)
	const int32 Reaches = FMath::CeilToInt32(2.f * FMath::Max(Reach, 0.f) * Over);
	const int32 Parts = FMath::Min(FMath::CeilToInt32(Way.Size() / FMath::Max(0.5f * Reach, Wide)), 256);
	for (int32 k = 0; k <= Parts; ++k)
	{
		Ball(Parts > 0 ? From + Way * (float(k) / float(Parts)) : From, Reaches);
	}
}

void FSomaFluidRoom::Ball(const FVector3f& At, int32 Reaches)
{
	// (its middle may lie outside, as long as some of it comes in)
	const FVector3f In = (At - Low) * Over;
	const int32 Far = Reaches / 2 + 1, ReachSquared = Reaches * Reaches;
	const float Comes = float(Far);
	if (!(In.X >= -Comes && In.Y >= -Comes && In.Z >= -Comes && In.X < Top.X + Comes && In.Y < Top.Y + Comes && In.Z < Top.Z + Comes))
	{
		return;
	}
	const FIntVector Mid(FMath::FloorToInt32(In.X), FMath::FloorToInt32(In.Y), FMath::FloorToInt32(In.Z));
	FDid& Last = Did[(uint32(Mid.X) * 73856093u ^ uint32(Mid.Y) * 19349663u ^ uint32(Mid.Z) * 83492791u) >> 22];
	static_assert(Lately == 1 << 10);
	if (Last.Block == Mid && Last.Reaches >= Reaches)
	{
		return;
	}
	Last = { Mid, Reaches };
	// Every block that any place of this one may reach: by how many whole blocks lie between the two along each axis.
	const auto Between = [](int32 Off) { return FMath::Square(2 * FMath::Max(Off - 1, 0)); };
	for (int32 z = 0; z <= Far; ++z)
	{
		int32 Along = Far;
		for (int32 y = 0; y <= Far; ++y)
		{
			// (the further off the row, the less of it)
			const int32 Left = ReachSquared - Between(z) - Between(y);
			while (Along >= 0 && Between(Along) > Left)
			{
				--Along;
			}
			if (Along < 0)
			{
				break;
			}
			const int32 First = FMath::Max(Mid.X - Along, 0), End = FMath::Min(Mid.X + Along, Fine.Blocks.X - 1);
			for (int32 Side = 0; Side < 4; ++Side)
			{
				const int32 Y = Side & 1 ? Mid.Y - y : Mid.Y + y, Z = Side & 2 ? Mid.Z - z : Mid.Z + z;
				if ((Side & 1 && y == 0) || (Side & 2 && z == 0) || First > End || Y < 0 || Y >= Fine.Blocks.Y || Z < 0 || Z >= Fine.Blocks.Z)
				{
					continue;
				}
				Fine.Fills(Y, Z, First, End);
			}
		}
	}
	const FIntVector Least(FMath::Max(Mid.X - Far, 0) / 4, FMath::Max(Mid.Y - Far, 0) / 4, FMath::Max(Mid.Z - Far, 0) / 4);
	const FIntVector Most(FMath::Min(Mid.X + Far, Fine.Blocks.X - 1) / 4, FMath::Min(Mid.Y + Far, Fine.Blocks.Y - 1) / 4, FMath::Min(Mid.Z + Far, Fine.Blocks.Z - 1) / 4);
	if (Least.X > Most.X)
	{
		return;
	}
	for (int32 z = Least.Z; z <= Most.Z; ++z)
	{
		for (int32 y = Least.Y; y <= Most.Y; ++y)
		{
			Coarse.Fills(y, z, Least.X, Most.X);
		}
	}
}

bool FSomaFluidRoom::Meets(const FBox3f& With) const
{
	if (Box.IsValid || !With.IsValid)
	{
		return With.IsValid && Box.Intersect(With);
	}
	const FVector3f From = (With.Min - Low) * Over, To = (With.Max - Low) * Over;
	if (Fine.Bits.Num() == 0 || !(To.X >= 0.f && To.Y >= 0.f && To.Z >= 0.f && From.X < Top.X && From.Y < Top.Y && From.Z < Top.Z))
	{
		return false;
	}
	const FIntVector Least(int32(FMath::Max(From.X, 0.f)), int32(FMath::Max(From.Y, 0.f)), int32(FMath::Max(From.Z, 0.f)));
	const FIntVector Most(int32(FMath::Min(To.X, Top.X - 1.f)), int32(FMath::Min(To.Y, Top.Y - 1.f)), int32(FMath::Min(To.Z, Top.Z - 1.f)));
	for (int32 Z = Least.Z / 4; Z <= Most.Z / 4; ++Z)
	{
		for (int32 Y = Least.Y / 4; Y <= Most.Y / 4; ++Y)
		{
			if (!Coarse.Any(Y, Z, Least.X / 4, Most.X / 4))
			{
				continue;
			}
			for (int32 z = FMath::Max(4 * Z, Least.Z); z <= FMath::Min(4 * Z + 3, Most.Z); ++z)
			{
				for (int32 y = FMath::Max(4 * Y, Least.Y); y <= FMath::Min(4 * Y + 3, Most.Y); ++y)
				{
					if (Fine.Any(y, z, Least.X, Most.X))
					{
						return true;
					}
				}
			}
		}
	}
	return false;
}
