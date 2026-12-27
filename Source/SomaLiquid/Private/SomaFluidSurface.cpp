#include "SomaFluidSurface.h"

#include "Async/ParallelFor.h"
#include "SomaFluidSolver.h"
#include "SomaFluidVeins.h"

// (a block is 8 cells a side, so 9 points a side)
static constexpr int32 SomaFluidSurfaceSide = 9;
static constexpr int32 SomaFluidSurfacePoints = 9 * 9 * 9;
static constexpr int32 SomaFluidSurfaceCells = 8 * 8 * 8;
/** The liquid is where the particles count for more than this: half of what they count for in the midst of it. */
static constexpr float SomaFluidSurfaceLevel = 0.5f;
/** At a point no layer of liquid is near: how far it is over what the liquid lies on is not known. */
static constexpr float SomaFluidSurfaceUnknown = 1.e9f;
/** No skin is made further inside what the liquid lies on than this (cm). */
static constexpr float SomaFluidSurfaceHidden = 0.04f;
/** A layer thinner than this has no skin (cm). */
static constexpr float SomaFluidSurfaceLeast = 0.03f;
/**
 * A film thinner than SomaFluidSurfaceFilmLeast has no skin (cm): what is seen of it is the wet look of what it
 * lies on. From there its skin comes up out of what it lies on, to stand whole at SomaFluidSurfaceFilmWhole: a
 * rim, as the edge of a liquid has. A thin film's skin is drawn further out than the film is thick, by up to
 * SomaFluidSurfaceFilmLift and by less the thicker it is, down to nothing at SomaFluidSurfaceFilmTrue: thinner
 * than a couple of millimetres it would be lost against a skin that moves under it, and would show no colour.
 */
static constexpr float SomaFluidSurfaceFilmLeast = 0.05f;
static constexpr float SomaFluidSurfaceFilmWhole = 0.11f;
static constexpr float SomaFluidSurfaceFilmLift = 0.1f;
static constexpr float SomaFluidSurfaceFilmTrue = 0.35f;
/**
 * Where a film has no skin its skin is this far inside what it lies on (cm): deeper than SomaFluidSurfaceHidden, so none is
 * drawn. (Just at that thing's own surface it came through it in flecks, or lay on a floor as so much confetti.)
 */
static constexpr float SomaFluidSurfaceFilmUnder = 0.1f;
/** How much liquid behind a corner of the skin is looked for at the most (cm). */
static constexpr float SomaFluidSurfaceDeepest = 4.f;
/** A film is whole where its particles count for this much between them, and has run out where they count for the lesser (what a single layer of them counts for is about 5). */
static constexpr float SomaFluidSurfaceFilmEdge = 0.5f;
static constexpr float SomaFluidSurfaceFilmIn = 2.5f;

static FORCEINLINE uint64 SomaFluidSurfaceKey(const FIntVector& Where)
{
	return (uint64(uint32(Where.X + (1 << 20)) & 0x1fffff) << 42) | (uint64(uint32(Where.Y + (1 << 20)) & 0x1fffff) << 21) | uint64(uint32(Where.Z + (1 << 20)) & 0x1fffff);
}

int32 FSomaFluidSurface::FindBlock(const FIntVector& Where) const
{
	const uint64 Key = SomaFluidSurfaceKey(Where) + 1;
	const uint32 Mask = uint32(TableKey.Num() - 1);
	for (uint32 Slot = uint32((Key * 0x9E3779B97F4A7C15ull) >> 40) & Mask;; Slot = (Slot + 1) & Mask)
	{
		if (TableKey[Slot] == Key)
		{
			return TableBlock[Slot];
		}
		if (TableKey[Slot] == 0)
		{
			return INDEX_NONE;
		}
	}
}

int32 FSomaFluidSurface::FindOrAddBlock(const FIntVector& Where)
{
	const uint64 Key = SomaFluidSurfaceKey(Where) + 1;
	const uint32 Mask = uint32(TableKey.Num() - 1);
	for (uint32 Slot = uint32((Key * 0x9E3779B97F4A7C15ull) >> 40) & Mask;; Slot = (Slot + 1) & Mask)
	{
		if (TableKey[Slot] == Key)
		{
			return TableBlock[Slot];
		}
		if (TableKey[Slot] == 0)
		{
			TableKey[Slot] = Key;
			TableBlock[Slot] = BlockAt.Num();
			return BlockAt.Add(Where);
		}
	}
}

/** How cold a particle is and whether it is set, as numbers from 0 to 1, out of what Build is told of it. */
static FORCEINLINE FVector2f SomaFluidColdOf(uint16 Told)
{
	return FVector2f(float(Told & 255) / 255.f, Told >= FSomaFluidSurface::SetInCold ? 1.f : 0.f);
}

void FSomaFluidSurface::LooksRound(int32 Block, bool bLooks, bool bVeined, const FSomaFluidCutOut& CutOut, FLooksRound& Out) const
{
	// Each particle that reaches a place has a say, as much as it counts for there: so one liquid goes over into the
	// other across as far as a particle reaches. What lies on something says the more the nearer it is over the solid to
	// where the place is: of two liquids one over the other, the one on top is seen.
	const int32 InAir = Kernels.Num(), Known = KindLooks.Num() / MostLooks, First = BlockFirst[Block], Last = BlockFirst[Block + 1];
	const auto KindOf = [this, InAir](int32 n) { const int32 Entry = BlockParticle[n]; return Entry < InAir ? Kernels[Entry].Kind : Lains[Entry - InAir].Kind; };
	Out.Only = First < Last ? int32(KindOf(First)) : 0;
	for (int32 n = First + 1; n < Last && Out.Only != INDEX_NONE; ++n)
	{
		Out.Only = int32(KindOf(n)) == Out.Only ? Out.Only : INDEX_NONE;
	}
	bLooks &= Out.Only == INDEX_NONE;
	const bool bCold = CornerCold.Num() > 0, bCut = CutOut.From.Num() > 0;
	if (!bLooks && !bVeined && !bCold && !bCut)
	{
		return;
	}
	if (bCut)
	{
		Out.CutSums.Reset();
		Out.CutSums.SetNum(LooksSide * LooksSide * LooksSide);
		Out.Cuts.SetNumUninitialized(LooksSide * LooksSide * LooksSide);
		const int32 One = First < Last ? BlockParticle[First] : INDEX_NONE;
		Out.CutBase = One != INDEX_NONE ? CutOut.From[One < InAir ? Kernels[One].Of : Lains[One - InAir].Of] : FVector4f(ForceInitToZero);
	}
	FMemory::Memzero(Out.Much, bLooks ? sizeof(Out.Much) : 0);
	FMemory::Memzero(Out.Among, bVeined ? sizeof(Out.Among) : 0);
	FMemory::Memzero(Out.Chill, bCold ? sizeof(Out.Chill) : 0);
	const float Step = 2.f * CellSize, OverStep = 1.f / Step;
	const FVector3f From = FVector3f(BlockAt[Block]) * (8.f * CellSize);
	for (int32 n = First; n < Last; ++n)
	{
		const int32 Entry = BlockParticle[n];
		const FKernel* Free = Entry < InAir ? &Kernels[Entry] : nullptr;
		const FLain* Lain = Free ? nullptr : &Lains[Entry - InAir];
		const FVector3f Middle = (Free ? Free->Middle : Lain->Middle) - From, Half = Free ? Free->Half : Lain->Half;
		const int32 X0 = FMath::Max(FMath::CeilToInt32((Middle.X - Half.X) * OverStep), 0), X1 = FMath::Min(FMath::FloorToInt32((Middle.X + Half.X) * OverStep), LooksSide - 1);
		const int32 Y0 = FMath::Max(FMath::CeilToInt32((Middle.Y - Half.Y) * OverStep), 0), Y1 = FMath::Min(FMath::FloorToInt32((Middle.Y + Half.Y) * OverStep), LooksSide - 1);
		const int32 Z0 = FMath::Max(FMath::CeilToInt32((Middle.Z - Half.Z) * OverStep), 0), Z1 = FMath::Min(FMath::FloorToInt32((Middle.Z + Half.Z) * OverStep), LooksSide - 1);
		static const float None[MostLooks] = {};
		const float* Its = bLooks ? &KindLooks[FMath::Min(int32(Free ? Free->Kind : Lain->Kind), Known - 1) * MostLooks] : None;
		const VectorRegister4Float One = VectorLoad(Its), Other = VectorLoad(Its + 4);
		const uint16 Vein = Free ? Free->Veins : Lain->Veins;
		const FVector2f Lies = SomaFluidVeins::Unpacked(Vein), Chill = SomaFluidColdOf(Free ? Free->Cold : Lain->Cold);
		const FVector3f Itself = bCut ? CutOut.At[Free ? Free->Of : Lain->Of] - From : FVector3f::ZeroVector;
		const FVector4f Cut = bCut ? CutOut.From[Free ? Free->Of : Lain->Of] - Out.CutBase : FVector4f(ForceInitToZero);
		const FVector3f On = Free ? FVector3f::ZeroVector : Lain->On - From;
		const float Stands = Free ? 0.f : (Lain->At - Lain->On) | Lain->Faces;
		for (int32 z = Z0; z <= Z1; ++z)
		{
			for (int32 y = Y0; y <= Y1; ++y)
			{
				for (int32 x = X0; x <= X1; ++x)
				{
					const FVector3f Place = FVector3f(float(x), float(y), float(z)) * Step;
					float Says = 0.f;
					if (Free)
					{
						const FVector3f Off = Place - Middle;
						const float Far = Free->Xx * Off.X * Off.X + Free->Yy * Off.Y * Off.Y + Free->Zz * Off.Z * Off.Z + 2.f * (Free->Xy * Off.X * Off.Y + Free->Xz * Off.X * Off.Z + Free->Yz * Off.Y * Off.Z);
						Says = Far < 1.f ? Free->Counts * FMath::Cube(1.f - Far) : 0.f;
					}
					else
					{
						const FVector3f Off = Place - On;
						const float Up = Off | Lain->Faces, Far = (Off.SizeSquared() - Up * Up) * Lain->OverReach;
						if (Far < 1.f)
						{
							// (a whole layer of them counts for about five between them, what is in the air for about one)
							const float Over = FMath::Min(FMath::Square(Up - Stands) * Lain->OverReach, 1.f);
							Says = 0.2f * Lain->Share * FMath::Square(1.f - Far) * (0.02f + FMath::Square(1.f - Over));
						}
					}
					if (bLooks && Says > 0.f)
					{
						float* To = Out.Much[(z * LooksSide + y) * LooksSide + x];
						const VectorRegister4Float By = VectorSetFloat1(Says);
						VectorStoreAligned(VectorMultiplyAdd(By, One, VectorLoadAligned(To)), To);
						VectorStoreAligned(VectorMultiplyAdd(By, Other, VectorLoadAligned(To + 4)), To + 4);
					}
					if (bVeined && Vein != 0 && Says > 0.f)
					{
						// (by the square of how much it counts for, and how far from the middle of all the veins they lie as well: by the plain mean of where
						// they are, what has been stirred came to that middle and was the same all over)
						float* To = Out.Among[(z * LooksSide + y) * LooksSide + x];
						To[0] += Says * Says * Lies.X;
						To[1] += Says * Says * Lies.Y;
						To[2] += Says * Says;
						To[3] += Says * Says * Lies.SizeSquared();
					}
					if (bCold && Says > 0.f)
					{
						float* To = Out.Chill[(z * LooksSide + y) * LooksSide + x];
						To[0] += Says * Chill.X;
						To[1] += Says * Chill.Y;
						To[2] += Says;
					}
					if (bCut && Says > 0.f)
					{
						Out.CutSums[(z * LooksSide + y) * LooksSide + x].Add(Says * Says, Itself - Place, Cut);
					}
				}
			}
		}
	}
	for (int32 n = 0; n < Out.CutSums.Num() && bCut; ++n)
	{
		if (Out.CutSums[n].Says > 0.f)
		{
			Out.Cuts[n] = Out.CutSums[n].Fit(FSomaFluidCut::Firm(CutOut.Spacing));
		}
	}
}

void FSomaFluidSurface::LooksAt(int32 Block, const FLooksRound& Round, const FVector3f& Corner, float* Out) const
{
	const int32 Known = KindLooks.Num() / MostLooks;
	if (Round.Only != INDEX_NONE)
	{
		FMemory::Memcpy(Out, &KindLooks[FMath::Min(Round.Only, Known - 1) * MostLooks], sizeof(float) * MostLooks);
		return;
	}
	const FVector3f In = (Corner - FVector3f(BlockAt[Block]) * (8.f * CellSize)) / (2.f * CellSize);
	const int32 x = FMath::Clamp(FMath::FloorToInt32(In.X), 0, LooksSide - 2), y = FMath::Clamp(FMath::FloorToInt32(In.Y), 0, LooksSide - 2), z = FMath::Clamp(FMath::FloorToInt32(In.Z), 0, LooksSide - 2);
	const float Fx = In.X - float(x), Fy = In.Y - float(y), Fz = In.Z - float(z);
	VectorRegister4Float First = VectorZeroFloat(), Second = VectorZeroFloat();
	for (int32 n = 0; n < 8; ++n)
	{
		const float* Its = Round.Much[((z + (n >> 2)) * LooksSide + y + ((n >> 1) & 1)) * LooksSide + x + (n & 1)];
		const VectorRegister4Float By = VectorSetFloat1((n & 1 ? Fx : 1.f - Fx) * (n & 2 ? Fy : 1.f - Fy) * (n & 4 ? Fz : 1.f - Fz));
		First = VectorMultiplyAdd(By, VectorLoadAligned(Its), First);
		Second = VectorMultiplyAdd(By, VectorLoadAligned(Its + 4), Second);
	}
	VectorStore(First, Out);
	VectorStore(Second, Out + 4);
	float All = 0.f;
	for (int32 n = 0; n < MostLooks; ++n)
	{
		All += Out[n];
	}
	if (All > 1.e-6f)
	{
		for (int32 n = 0; n < MostLooks; ++n)
		{
			Out[n] /= All;
		}
		return;
	}
	// (a drop so small that it lies between the places: as the nearest particle is)
	const int32 InAir = Kernels.Num();
	float Best = UE_BIG_NUMBER;
	int32 Of = 0;
	for (int32 n = BlockFirst[Block]; n < BlockFirst[Block + 1]; ++n)
	{
		const int32 Entry = BlockParticle[n];
		const float Far = FVector3f::DistSquared(Corner, Entry < InAir ? Kernels[Entry].Middle : Lains[Entry - InAir].At);
		if (Far < Best)
		{
			Best = Far;
			Of = Entry < InAir ? Kernels[Entry].Kind : Lains[Entry - InAir].Kind;
		}
	}
	FMemory::Memcpy(Out, &KindLooks[FMath::Min(Of, Known - 1) * MostLooks], sizeof(float) * MostLooks);
}

FVector2f FSomaFluidSurface::VeinsAt(int32 Block, const FLooksRound& Round, const FVector3f& Corner) const
{
	const FVector3f In = (Corner - FVector3f(BlockAt[Block]) * (8.f * CellSize)) / (2.f * CellSize);
	const int32 x = FMath::Clamp(FMath::FloorToInt32(In.X), 0, LooksSide - 2), y = FMath::Clamp(FMath::FloorToInt32(In.Y), 0, LooksSide - 2), z = FMath::Clamp(FMath::FloorToInt32(In.Z), 0, LooksSide - 2);
	const float Fx = In.X - float(x), Fy = In.Y - float(y), Fz = In.Z - float(z);
	float Sum[4] = {};
	for (int32 n = 0; n < 8; ++n)
	{
		const float* Its = Round.Among[((z + (n >> 2)) * LooksSide + y + ((n >> 1) & 1)) * LooksSide + x + (n & 1)];
		const float By = (n & 1 ? Fx : 1.f - Fx) * (n & 2 ? Fy : 1.f - Fy) * (n & 4 ? Fz : 1.f - Fz);
		Sum[0] += By * Its[0];
		Sum[1] += By * Its[1];
		Sum[2] += By * Its[2];
		Sum[3] += By * Its[3];
	}
	if (Sum[2] > 1.e-12f)
	{
		return SomaFluidVeins::Between(FVector2f(Sum[0], Sum[1]) / Sum[2], Sum[3] / Sum[2]);
	}
	// (none that has veins reaches it: as the nearest of them is)
	const int32 InAir = Kernels.Num();
	float Best = UE_BIG_NUMBER;
	uint16 Of = 0;
	for (int32 n = BlockFirst[Block]; n < BlockFirst[Block + 1]; ++n)
	{
		const int32 Entry = BlockParticle[n];
		const uint16 Its = Entry < InAir ? Kernels[Entry].Veins : Lains[Entry - InAir].Veins;
		const float Far = FVector3f::DistSquared(Corner, Entry < InAir ? Kernels[Entry].Middle : Lains[Entry - InAir].At);
		if (Its != 0 && Far < Best)
		{
			Best = Far;
			Of = Its;
		}
	}
	return Of != 0 ? SomaFluidVeins::Unpacked(Of) : FVector2f::ZeroVector;
}

FVector2f FSomaFluidSurface::ColdAt(int32 Block, const FLooksRound& Round, const FVector3f& Corner) const
{
	const FVector3f In = (Corner - FVector3f(BlockAt[Block]) * (8.f * CellSize)) / (2.f * CellSize);
	const int32 x = FMath::Clamp(FMath::FloorToInt32(In.X), 0, LooksSide - 2), y = FMath::Clamp(FMath::FloorToInt32(In.Y), 0, LooksSide - 2), z = FMath::Clamp(FMath::FloorToInt32(In.Z), 0, LooksSide - 2);
	const float Fx = In.X - float(x), Fy = In.Y - float(y), Fz = In.Z - float(z);
	FVector3f Sum = FVector3f::ZeroVector;
	for (int32 n = 0; n < 8; ++n)
	{
		const float* Its = Round.Chill[((z + (n >> 2)) * LooksSide + y + ((n >> 1) & 1)) * LooksSide + x + (n & 1)];
		Sum += (n & 1 ? Fx : 1.f - Fx) * (n & 2 ? Fy : 1.f - Fy) * (n & 4 ? Fz : 1.f - Fz) * FVector3f(Its[0], Its[1], Its[2]);
	}
	if (Sum.Z > 1.e-6f)
	{
		return FVector2f(Sum.X, Sum.Y) / Sum.Z;
	}
	// (a drop so small that it lies between the places: as the nearest particle is)
	const int32 InAir = Kernels.Num();
	float Best = UE_BIG_NUMBER;
	uint16 Of = 0;
	for (int32 n = BlockFirst[Block]; n < BlockFirst[Block + 1]; ++n)
	{
		const int32 Entry = BlockParticle[n];
		if (const float Far = FVector3f::DistSquared(Corner, Entry < InAir ? Kernels[Entry].Middle : Lains[Entry - InAir].At); Far < Best)
		{
			Best = Far;
			Of = Entry < InAir ? Kernels[Entry].Cold : Lains[Entry - InAir].Cold;
		}
	}
	return SomaFluidColdOf(Of);
}

FVector4f FSomaFluidSurface::CutAt(int32 Block, const FLooksRound& Round, const FSomaFluidCutOut& CutOut, const FVector3f& Corner) const
{
	const float Step = 2.f * CellSize;
	const FVector3f Seen = Corner - FVector3f(BlockAt[Block]) * (8.f * CellSize), In = Seen / Step;
	const int32 x = FMath::Clamp(FMath::FloorToInt32(In.X), 0, LooksSide - 2), y = FMath::Clamp(FMath::FloorToInt32(In.Y), 0, LooksSide - 2), z = FMath::Clamp(FMath::FloorToInt32(In.Z), 0, LooksSide - 2);
	const float Fx = In.X - float(x), Fy = In.Y - float(y), Fz = In.Z - float(z);
	FVector4f Sum = FVector4f(ForceInitToZero);
	float All = 0.f;
	for (int32 n = 0; n < 8; ++n)
	{
		// (what each of the places round it says of the corner, by how near that is and how much says so there)
		const int32 Px = x + (n & 1), Py = y + ((n >> 1) & 1), Pz = z + (n >> 2), Of = (Pz * LooksSide + Py) * LooksSide + Px;
		const float By = (n & 1 ? Fx : 1.f - Fx) * (n & 2 ? Fy : 1.f - Fy) * (n & 4 ? Fz : 1.f - Fz) * Round.CutSums[Of].Says;
		if (By > 0.f)
		{
			Sum += By * Round.Cuts[Of].At(Seen - FVector3f(float(Px), float(Py), float(Pz)) * Step);
			All += By;
		}
	}
	if (All > 1.e-12f)
	{
		return Round.CutBase + Sum / All;
	}
	// (none reaches it, as at the rim of a drop: by the nearest)
	const int32 InAir = Kernels.Num();
	float Best = UE_BIG_NUMBER;
	FVector4f Out = Round.CutBase;
	for (int32 n = BlockFirst[Block]; n < BlockFirst[Block + 1]; ++n)
	{
		const int32 Entry = BlockParticle[n];
		const FVector3f& At = Entry < InAir ? Kernels[Entry].Middle : Lains[Entry - InAir].At;
		const float Far = FVector3f::DistSquared(Corner, At);
		if (Far < Best)
		{
			Best = Far;
			const int32 Its = Entry < InAir ? Kernels[Entry].Of : Lains[Entry - InAir].Of;
			Out = FSomaFluidCut::Alone(CutOut.From[Its], Corner - CutOut.At[Its]);
		}
	}
	return Out;
}

void FSomaFluidSurface::Build(TConstArrayView<FSomaFluidBlob> Blobs, TConstArrayView<FSomaFluidLayer> Layers, TConstArrayView<uint8> Kind, uint8 Which, TConstArrayView<uint16> Veins, TConstArrayView<uint16> Cold, const FSomaFluidCutOut& CutOut)
{
	Corners.Reset();
	Facing.Reset();
	Indices.Reset();
	Behind.Reset();
	Backed.Reset();
	CornerLooks.Reset();
	CornerVeins.Reset();
	CornerCold.Reset();
	CornerCuts.Reset();
	Around = FBox3f(ForceInit);
	BlocksUsed = 0;
	Kernels.Reset();
	Lains.Reset();
	const int32 All = Blobs.Num();
	if (All == 0 || CellSize <= 1.e-4f)
	{
		return;
	}
	double Since = FPlatformTime::Seconds();
	const auto Spend = [this, &Since](int32 Part)
	{
		const double Now = FPlatformTime::Seconds();
		Spent[Part] += Now - Since;
		Since = Now;
	};
	const float Size = CellSize, OverCell = 1.f / CellSize;
	// A layer: where the liquid is goes from all to nothing over this far each side of the layer's own skin (so the
	// skin is found between two points of the grid exactly where it is, however thin the layer); and the layer is
	// worked out this far under the solid's surface, which is as far as a point next to the skin can lie.
	const float Ramp = 1.5f * Size, Sunk = Size + 0.1f;
	const bool bVeined = Veins.Num() == All, bCold = Cold.Num() == All;
	const FSomaFluidCutOut Cuts = CutOut.From.Num() == All && CutOut.At.Num() == All ? CutOut : FSomaFluidCutOut();
	const auto Counted = [this](const FSomaFluidBlob& Blob, uint8 Of, uint16 Vein, uint16 Chill, int32 Its)
	{
		// (how far it reaches along each of the grid's axes: the box round it)
		const float Tight = Blob.Xx * (Blob.Yy * Blob.Zz - Blob.Yz * Blob.Yz) - Blob.Xy * (Blob.Xy * Blob.Zz - Blob.Yz * Blob.Xz) + Blob.Xz * (Blob.Xy * Blob.Yz - Blob.Yy * Blob.Xz);
		if (Parts != 1 && Tight > 1.e-12f && Blob.Counts > 0.f && Blob.Xx > 0.f)
		{
			FKernel& Each = Kernels[Kernels.AddUninitialized()];
			Each.Middle = Blob.At;
			Each.Xx = Blob.Xx;
			Each.Yy = Blob.Yy;
			Each.Zz = Blob.Zz;
			Each.Xy = Blob.Xy;
			Each.Xz = Blob.Xz;
			Each.Yz = Blob.Yz;
			Each.Counts = Blob.Counts;
			Each.Kind = Of;
			Each.Veins = Vein;
			Each.Cold = Chill;
			Each.Of = Its;
			Each.Half = FVector3f(
				FMath::Sqrt(FMath::Max((Blob.Yy * Blob.Zz - Blob.Yz * Blob.Yz) / Tight, 0.f)),
				FMath::Sqrt(FMath::Max((Blob.Xx * Blob.Zz - Blob.Xz * Blob.Xz) / Tight, 0.f)),
				FMath::Sqrt(FMath::Max((Blob.Xx * Blob.Yy - Blob.Xy * Blob.Xy) / Tight, 0.f)));
			Around += Each.Middle - Each.Half;
			Around += Each.Middle + Each.Half;
		}
	};
	for (int32 i = 0; i < All; ++i)
	{
		if (Kind[i] != Which && Which != AnyKind)
		{
			continue;
		}
		const uint16 Vein = bVeined ? Veins[i] : uint16(0), Chill = bCold ? Cold[i] : uint16(0);
		Counted(Blobs[i], Kind[i], Vein, Chill, i);
		if (Parts == 2 || !Layers.IsValidIndex(i))
		{
			continue;
		}
		const FSomaFluidLayer& Layer = Layers[i];
		// (one of a deep layer has no volume here: it says what the liquid lies on, and how far over that a place is)
		if (Layer.Share > 0.f && Layer.Reach > 1.e-3f)
		{
			FLain& Each = Lains[Lains.AddUninitialized()];
			const FVector3f N = Layer.Faces;
			Each.At = Blobs[i].At;
			Each.Kind = Kind[i];
			Each.Veins = Vein;
			Each.Cold = Chill;
			Each.Of = i;
			Each.On = Layer.On;
			Each.Faces = N;
			Each.OverReach = 1.f / (Layer.Reach * Layer.Reach);
			// (its volume, spread as (1 - (r / reach)^2)^2 over a round patch: that comes to a third of the patch times
			// what it is at the middle)
			Each.Thick = Layer.Volume * 3.f / (UE_PI * Layer.Reach * Layer.Reach);
			Each.Share = Layer.Share;
			Each.Deep = Layer.Deep;
			Each.Film = Layer.Film;
			Each.Low = -Sunk;
			Each.Top = Layer.Top + Ramp + Size;
			if (Layer.Volume <= 0.f)
			{
				// (one of a deep layer only says how far over the solid a place is, and only for those next to itself: over and
				// under it others do)
				const float Stands = (Each.At - Each.On) | N;
				Each.Low = FMath::Max(Stands - 2.f * Size, -Sunk);
				Each.Top = FMath::Max(FMath::Min(Each.Top, Stands + 3.f * Size), Each.Low + Size);
			}
			// (the box round a round slab that lies across N)
			const float Tall = 0.5f * (Each.Top - Each.Low);
			Each.Middle = Each.On + N * (0.5f * (Each.Top + Each.Low));
			Each.Half = FVector3f(
				Layer.Reach * FMath::Sqrt(FMath::Max(1.f - N.X * N.X, 0.f)) + FMath::Abs(N.X) * Tall,
				Layer.Reach * FMath::Sqrt(FMath::Max(1.f - N.Y * N.Y, 0.f)) + FMath::Abs(N.Y) * Tall,
				Layer.Reach * FMath::Sqrt(FMath::Max(1.f - N.Z * N.Z, 0.f)) + FMath::Abs(N.Z) * Tall);
			Around += Each.Middle - Each.Half;
			Around += Each.Middle + Each.Half;
		}
	}
	const int32 NumKernels = Kernels.Num(), NumLains = Lains.Num();
	if (NumKernels + NumLains == 0)
	{
		return;
	}
	// Which blocks each particle reaches into. A block's points are those of its cells' corners, so the points on a
	// face between two blocks are both blocks': a particle that reaches such a point is in both, and both then make
	// the same of it.
	const auto PointsOf = [OverCell](const FVector3f& Middle, const FVector3f& Half, FIntVector& Low, FIntVector& High)
	{
		Low = FIntVector(FMath::CeilToInt32((Middle.X - Half.X) * OverCell), FMath::CeilToInt32((Middle.Y - Half.Y) * OverCell), FMath::CeilToInt32((Middle.Z - Half.Z) * OverCell));
		High = FIntVector(FMath::FloorToInt32((Middle.X + Half.X) * OverCell), FMath::FloorToInt32((Middle.Y + Half.Y) * OverCell), FMath::FloorToInt32((Middle.Z + Half.Z) * OverCell));
	};
	const auto BoxOf = [this, NumKernels, &PointsOf](int32 Entry, FIntVector& Low, FIntVector& High)
	{
		if (Entry < NumKernels)
		{
			PointsOf(Kernels[Entry].Middle, Kernels[Entry].Half, Low, High);
		}
		else
		{
			PointsOf(Lains[Entry - NumKernels].Middle, Lains[Entry - NumKernels].Half, Low, High);
		}
	};
	Spend(0);
	int32 Pairs = 0;
	for (int32 p = 0; p < NumKernels + NumLains; ++p)
	{
		FIntVector Low, High;
		BoxOf(p, Low, High);
		Pairs += FMath::Max((High.X >> 3) - ((Low.X + 7) >> 3) + 2, 0) * FMath::Max((High.Y >> 3) - ((Low.Y + 7) >> 3) + 2, 0) * FMath::Max((High.Z >> 3) - ((Low.Z + 7) >> 3) + 2, 0);
	}
	if (Pairs == 0)
	{
		return;
	}
	const int32 TableSize = int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Pairs, 1024))));
	TableKey.SetNumUninitialized(TableSize, EAllowShrinking::No);
	TableBlock.SetNumUninitialized(TableSize, EAllowShrinking::No);
	FMemory::Memzero(TableKey.GetData(), TableSize * sizeof(uint64));
	BlockAt.Reset();
	PairBlock.SetNumUninitialized(Pairs, EAllowShrinking::No);
	PairParticle.SetNumUninitialized(Pairs, EAllowShrinking::No);
	int32 Pair = 0;
	for (int32 p = 0; p < NumKernels + NumLains; ++p)
	{
		FIntVector Low, High;
		BoxOf(p, Low, High);
		for (int32 z = ((Low.Z + 7) >> 3) - 1; z <= (High.Z >> 3); ++z)
		{
			for (int32 y = ((Low.Y + 7) >> 3) - 1; y <= (High.Y >> 3); ++y)
			{
				for (int32 x = ((Low.X + 7) >> 3) - 1; x <= (High.X >> 3); ++x)
				{
					PairBlock[Pair] = FindOrAddBlock(FIntVector(x, y, z));
					PairParticle[Pair] = p;
					++Pair;
				}
			}
		}
	}
	Pairs = Pair;
	const int32 Blocks = BlockAt.Num();
	BlocksUsed = Blocks;
	BlockFirst.SetNumUninitialized(Blocks + 1, EAllowShrinking::No);
	FMemory::Memzero(BlockFirst.GetData(), (Blocks + 1) * sizeof(int32));
	for (int32 n = 0; n < Pairs; ++n)
	{
		++BlockFirst[PairBlock[n] + 1];
	}
	for (int32 b = 0; b < Blocks; ++b)
	{
		BlockFirst[b + 1] += BlockFirst[b];
	}
	BlockParticle.SetNumUninitialized(Pairs, EAllowShrinking::No);
	BlockCorners.SetNumUninitialized(Blocks + 1, EAllowShrinking::No);
	BlockEdges.SetNumUninitialized(Blocks + 1, EAllowShrinking::No);
	// (BlockCorners stands in for where each block's list is filled up to, for now)
	for (int32 b = 0; b < Blocks; ++b)
	{
		BlockCorners[b] = BlockFirst[b];
	}
	for (int32 n = 0; n < Pairs; ++n)
	{
		BlockParticle[BlockCorners[PairBlock[n]]++] = PairParticle[n];
	}
	Field.SetNumUninitialized(Blocks * SomaFluidSurfacePoints, EAllowShrinking::No);
	CellCorner.SetNumUninitialized(Blocks * SomaFluidSurfaceCells, EAllowShrinking::No);
	BlockLies.SetNumUninitialized(Blocks, EAllowShrinking::No);
	Under.SetNumUninitialized(NumLains > 0 ? Blocks * SomaFluidSurfacePoints * 5 : 0, EAllowShrinking::No);
	Spend(1);
	// What the particles count for at each point of each block; then which of its cells the surface crosses (each
	// holds a corner of the skin) and which of its edges (each makes a square of the skin, between the corners of
	// the four cells round it). An edge is the block's whose lower end is a point of the block's own cells' lowest
	// corners.
	ParallelFor(TEXT("SomaFluidSurfaceField"), Blocks, 4, [this, OverCell, Size, NumKernels, Ramp](int32 b)
	{
		float* Mine = &Field[b * SomaFluidSurfacePoints];
		FMemory::Memzero(Mine, SomaFluidSurfacePoints * sizeof(float));
		const VectorRegister4Float Ahead = MakeVectorRegisterFloat(0.f, Size, 2.f * Size, 3.f * Size);
		const FIntVector From = BlockAt[b] * 8;
		float* Lain = nullptr;
		for (int32 n = BlockFirst[b]; n < BlockFirst[b + 1]; ++n)
		{
			const int32 Entry = BlockParticle[n];
			if (Entry >= NumKernels)
			{
				// A particle that lies on something: at each point within its patch, how thick it makes the layer, and how
				// far over the solid's surface it says the point is.
				if (!Lain)
				{
					Lain = &Under[b * SomaFluidSurfacePoints * 5];
					FMemory::Memzero(Lain, SomaFluidSurfacePoints * 5 * sizeof(float));
				}
				const FLain& Each = Lains[Entry - NumKernels];
				const int32 X0 = FMath::Max(FMath::CeilToInt32((Each.Middle.X - Each.Half.X) * OverCell), From.X), X1 = FMath::Min(FMath::FloorToInt32((Each.Middle.X + Each.Half.X) * OverCell), From.X + 8);
				const int32 Y0 = FMath::Max(FMath::CeilToInt32((Each.Middle.Y - Each.Half.Y) * OverCell), From.Y), Y1 = FMath::Min(FMath::FloorToInt32((Each.Middle.Y + Each.Half.Y) * OverCell), From.Y + 8);
				const int32 Z0 = FMath::Max(FMath::CeilToInt32((Each.Middle.Z - Each.Half.Z) * OverCell), From.Z), Z1 = FMath::Min(FMath::FloorToInt32((Each.Middle.Z + Each.Half.Z) * OverCell), From.Z + 8);
				const FVector3f N = Each.Faces;
				const float InFilm = Each.Share * Each.Film, FilmDeep = InFilm * Each.Deep;
				const int32 Four0 = (X0 - From.X) >> 2, Four1 = FMath::Min((X1 - From.X) >> 2, 1);
				const VectorRegister4Float Low = VectorSetFloat1(Each.Low), Top = VectorSetFloat1(Each.Top), One = VectorOneFloat(), None = VectorZeroFloat();
				for (int32 z = Z0; z <= Z1; ++z)
				{
					const float Dz = float(z) * Size - Each.On.Z;
					for (int32 y = Y0; y <= Y1; ++y)
					{
						const float Dy = float(y) * Size - Each.On.Y;
						const float Up0 = Dy * N.Y + Dz * N.Z, Far0 = Dy * Dy + Dz * Dz;
						float* Row = Lain + ((z - From.Z) * SomaFluidSurfaceSide + (y - From.Y)) * SomaFluidSurfaceSide;
						// (four points at a time, and the last of the row on its own. It counts for less and less over the last
						// cell of its height, so that nothing is cut off sharp.)
						for (int32 Four = Four0; Four <= Four1; ++Four)
						{
							const VectorRegister4Float Dx = VectorAdd(VectorSetFloat1(float(From.X + 4 * Four) * Size - Each.On.X), Ahead);
							const VectorRegister4Float Up = VectorMultiplyAdd(Dx, VectorSetFloat1(N.X), VectorSetFloat1(Up0));
							const VectorRegister4Float Aside = VectorSubtract(VectorMultiplyAdd(Dx, Dx, VectorSetFloat1(Far0)), VectorMultiply(Up, Up));
							VectorRegister4Float Near = VectorMax(VectorSubtract(One, VectorMultiply(Aside, VectorSetFloat1(Each.OverReach))), None);
							Near = VectorMultiply(VectorMultiply(Near, Near), VectorMax(VectorMin(VectorMultiply(VectorSubtract(Top, Up), VectorSetFloat1(OverCell)), One), None));
							Near = VectorSelect(VectorCompareGE(Up, Low), Near, None);
							if (!VectorAnyGreaterThan(Near, None))
							{
								continue;
							}
							float* To = Row + 4 * Four;
							const VectorRegister4Float Says = VectorMultiply(VectorSetFloat1(Each.Share), Near);
							VectorStore(VectorMultiplyAdd(VectorSetFloat1(Each.Thick), Near, VectorLoad(To)), To);
							VectorStore(VectorMultiplyAdd(Says, Up, VectorLoad(To + SomaFluidSurfacePoints)), To + SomaFluidSurfacePoints);
							VectorStore(VectorAdd(Says, VectorLoad(To + 2 * SomaFluidSurfacePoints)), To + 2 * SomaFluidSurfacePoints);
							VectorStore(VectorMultiplyAdd(VectorSetFloat1(FilmDeep), Near, VectorLoad(To + 3 * SomaFluidSurfacePoints)), To + 3 * SomaFluidSurfacePoints);
							VectorStore(VectorMultiplyAdd(VectorSetFloat1(InFilm), Near, VectorLoad(To + 4 * SomaFluidSurfacePoints)), To + 4 * SomaFluidSurfacePoints);
						}
						if (X1 == From.X + 8)
						{
							const int32 x = 8;
							const float Dx = float(X1) * Size - Each.On.X;
							const float Up = Up0 + Dx * N.X;
							const float Off = (Far0 + Dx * Dx - Up * Up) * Each.OverReach;
							if (Up < Each.Low || Up >= Each.Top || Off >= 1.f)
							{
								continue;
							}
							const float Near = (1.f - Off) * (1.f - Off) * FMath::Min((Each.Top - Up) * OverCell, 1.f);
							Row[x] += Each.Thick * Near;
							Row[x + SomaFluidSurfacePoints] += Each.Share * Near * Up;
							Row[x + 2 * SomaFluidSurfacePoints] += Each.Share * Near;
							Row[x + 3 * SomaFluidSurfacePoints] += FilmDeep * Near;
							Row[x + 4 * SomaFluidSurfacePoints] += InFilm * Near;
						}
					}
				}
				continue;
			}
			const FKernel& Each = Kernels[Entry];
			const int32 X0 = FMath::Max(FMath::CeilToInt32((Each.Middle.X - Each.Half.X) * OverCell), From.X), X1 = FMath::Min(FMath::FloorToInt32((Each.Middle.X + Each.Half.X) * OverCell), From.X + 8);
			const int32 Y0 = FMath::Max(FMath::CeilToInt32((Each.Middle.Y - Each.Half.Y) * OverCell), From.Y), Y1 = FMath::Min(FMath::FloorToInt32((Each.Middle.Y + Each.Half.Y) * OverCell), From.Y + 8);
			const int32 Z0 = FMath::Max(FMath::CeilToInt32((Each.Middle.Z - Each.Half.Z) * OverCell), From.Z), Z1 = FMath::Min(FMath::FloorToInt32((Each.Middle.Z + Each.Half.Z) * OverCell), From.Z + 8);
			const float OverXx = 0.25f / Each.Xx;
			for (int32 z = Z0; z <= Z1; ++z)
			{
				const float Dz = float(z) * Size - Each.Middle.Z;
				for (int32 y = Y0; y <= Y1; ++y)
				{
					const float Dy = float(y) * Size - Each.Middle.Y;
					const float Rest = Each.Yy * Dy * Dy + Each.Zz * Dz * Dz + 2.f * Each.Yz * Dy * Dz;
					const float Slope = 2.f * (Each.Xy * Dy + Each.Xz * Dz);
					// (nowhere along this row is within its reach)
					if (Rest - Slope * Slope * OverXx >= 1.f)
					{
						continue;
					}
					// (four points at a time: 0 to 3 and 4 to 7 of the row, and the last on its own; what lies out of its reach gets nothing)
					float* Row = Mine + ((z - From.Z) * SomaFluidSurfaceSide + (y - From.Y)) * SomaFluidSurfaceSide;
					for (int32 Four = (X0 - From.X) >> 2; Four <= FMath::Min((X1 - From.X) >> 2, 1); ++Four)
					{
						const VectorRegister4Float Dx = VectorAdd(VectorSetFloat1(float(From.X + 4 * Four) * Size - Each.Middle.X), Ahead);
						const VectorRegister4Float Off = VectorMultiplyAdd(VectorMultiplyAdd(VectorSetFloat1(Each.Xx), Dx, VectorSetFloat1(Slope)), Dx, VectorSetFloat1(Rest));
						const VectorRegister4Float Near = VectorMax(VectorSubtract(VectorOneFloat(), Off), VectorZeroFloat());
						VectorStore(VectorMultiplyAdd(VectorMultiply(VectorSetFloat1(Each.Counts), Near), VectorMultiply(Near, Near), VectorLoad(Row + 4 * Four)), Row + 4 * Four);
					}
					if (X1 == From.X + 8)
					{
						const float Dx = float(X1) * Size - Each.Middle.X;
						Row[8] += Each.Counts * FMath::Cube(FMath::Max(1.f - ((Each.Xx * Dx + Slope) * Dx + Rest), 0.f));
					}
				}
			}
		}
		BlockLies[b] = Lain ? 1 : 0;
		if (Lain)
		{
			// The layer, at each point that some of it is near: the liquid is where the point is nearer the solid than
			// the layer is thick, going from all to nothing over the ramp; and less of it the less of the layer is near
			// (its edge). How far the point is over the solid is kept for the skin.
			const float OverRamp = 0.5f / Ramp;
			float* Thicks = Lain;
			float* Overs = Lain + SomaFluidSurfacePoints;
			const float* Weights = Lain + 2 * SomaFluidSurfacePoints;
			const float* Evens = Lain + 3 * SomaFluidSurfacePoints;
			const float* Films = Lain + 4 * SomaFluidSurfacePoints;
			for (int32 p = 0; p < SomaFluidSurfacePoints; ++p)
			{
				const float Says = Weights[p];
				if (Says <= 1.e-4f)
				{
					Overs[p] = SomaFluidSurfaceUnknown;
					continue;
				}
				const float Above = Overs[p] / Says;
				Overs[p] = Above;
				float Sure = FMath::Clamp((Says - 0.03f) * (1.f / 0.09f), 0.f, 1.f);
				Sure = Sure * Sure * (3.f - 2.f * Sure);
				// (with the liquid in the air: whichever is more, rounded where they are near alike, so that they run into
				// one another. Not the two added: a little of the one would lift the other's skin off where it belongs.)
				// How thick the layer is here. Drops on their own: what their volumes add up to. A film: as thick as the
				// particles round here have it between them, evened out (the same from one point to the next however
				// they happen to lie), all of that where enough of them are near and less and less toward where few
				// are (its edge, a bare place in it); no skin at all where that is next to nothing, and a thin film's
				// skin a little further out than the film is thick.
				float Thick = Thicks[p] - SomaFluidSurfaceLeast;
				const float InFilm = Films[p];
				if (bEvenLayers && InFilm > 1.e-4f)
				{
					float Part = FMath::Clamp((InFilm - SomaFluidSurfaceFilmEdge) * (1.f / (SomaFluidSurfaceFilmIn - SomaFluidSurfaceFilmEdge)), 0.f, 1.f);
					Part = Part * Part * (3.f - 2.f * Part);
					const float Even = Evens[p] / InFilm * Part;
					float Whole = FMath::Clamp((Even - SomaFluidSurfaceFilmLeast) * (1.f / (SomaFluidSurfaceFilmWhole - SomaFluidSurfaceFilmLeast)), 0.f, 1.f);
					Whole = Whole * Whole * (3.f - 2.f * Whole);
					float Thin = FMath::Clamp((Even - SomaFluidSurfaceFilmWhole) * (1.f / (SomaFluidSurfaceFilmTrue - SomaFluidSurfaceFilmWhole)), 0.f, 1.f);
					Thin = 1.f - Thin * Thin * (3.f - 2.f * Thin);
					Thick = FMath::Lerp(Thick, FMath::Lerp(-SomaFluidSurfaceFilmUnder, Even + SomaFluidSurfaceFilmLift * Thin, Whole), FMath::Min(InFilm / Says, 1.f));
				}
				const float Lies = FMath::Clamp(0.5f + (Thick - Above) * OverRamp, 0.f, 2.f) * Sure;
				const float Free = Mine[p];
				Mine[p] = Free <= 0.f ? Lies : Lies <= 0.f ? Free : FMath::Sqrt(FMath::Sqrt(FMath::Square(Free * Free) + FMath::Square(Lies * Lies)));
			}
		}
		int16* Cells = &CellCorner[b * SomaFluidSurfaceCells];
		int32 Has = 0, Crossed = 0;
		for (int32 k = 0; k < 8; ++k)
		{
			for (int32 j = 0; j < 8; ++j)
			{
				const float* Here = Mine + (k * SomaFluidSurfaceSide + j) * SomaFluidSurfaceSide;
				for (int32 i = 0; i < 8; ++i, ++Here)
				{
					const bool bIn = Here[0] > SomaFluidSurfaceLevel;
					const bool bX = Here[1] > SomaFluidSurfaceLevel, bY = Here[9] > SomaFluidSurfaceLevel, bZ = Here[81] > SomaFluidSurfaceLevel;
					const int32 In = int32(bIn) + int32(bX) + int32(bY) + int32(Here[10] > SomaFluidSurfaceLevel) + int32(bZ) + int32(Here[82] > SomaFluidSurfaceLevel)
						+ int32(Here[90] > SomaFluidSurfaceLevel) + int32(Here[91] > SomaFluidSurfaceLevel);
					Cells[(k * 8 + j) * 8 + i] = In != 0 && In != 8 ? int16(Has++) : int16(-1);
					Crossed += int32(bIn != bX) + int32(bIn != bY) + int32(bIn != bZ);
				}
			}
		}
		BlockCorners[b] = Has;
		BlockEdges[b] = Crossed;
	});
	Spend(2);
	int32 AllCorners = 0, AllEdges = 0;
	for (int32 b = 0; b < Blocks; ++b)
	{
		const int32 Has = BlockCorners[b], Crossed = BlockEdges[b];
		BlockCorners[b] = AllCorners;
		BlockEdges[b] = AllEdges;
		AllCorners += Has;
		AllEdges += Crossed;
	}
	BlockCorners[Blocks] = AllCorners;
	BlockEdges[Blocks] = AllEdges;
	if (AllCorners == 0)
	{
		return;
	}
	Corners.SetNumUninitialized(AllCorners, EAllowShrinking::No);
	Facing.SetNumUninitialized(AllCorners, EAllowShrinking::No);
	Behind.SetNumUninitialized(AllCorners, EAllowShrinking::No);
	Backed.SetNumUninitialized(AllCorners, EAllowShrinking::No);
	Indices.SetNumUninitialized(AllEdges * 6, EAllowShrinking::No);
	const bool bLooks = Which == AnyKind && KindLooks.Num() >= MostLooks;
	CornerLooks.SetNumUninitialized(bLooks ? AllCorners * MostLooks : 0, EAllowShrinking::No);
	CornerVeins.SetNumUninitialized(bVeined ? AllCorners : 0, EAllowShrinking::No);
	CornerCold.SetNumUninitialized(bCold ? AllCorners : 0, EAllowShrinking::No);
	CornerCuts.SetNumUninitialized(Cuts.From.Num() > 0 ? AllCorners : 0, EAllowShrinking::No);
	// Each cell's corner of the skin: in the midst of where the surface crosses the cell's edges. It faces the way
	// the particles' counts fall off fastest there. Then the squares.
	ParallelFor(TEXT("SomaFluidSurfaceSkin"), Blocks, 4, [this, Size, OverCell, bLooks, bVeined, bCold, Cuts](int32 b)
	{
		const float* Mine = &Field[b * SomaFluidSurfacePoints];
		const int16* Cells = &CellCorner[b * SomaFluidSurfaceCells];
		const FIntVector From = BlockAt[b] * 8;
		const int32 First = BlockCorners[b];
		// (how far over what the liquid lies on each point of this block is, where that is known)
		const float* Stood = BlockLies[b] ? &Under[(b * 5 + 1) * SomaFluidSurfacePoints] : nullptr;
		// (what the particles count for at any place: in whichever block holds the cell it is in, nothing where none does)
		FIntVector HeldAt(MAX_int32, MAX_int32, MAX_int32);
		int32 Held = INDEX_NONE;
		const auto CountsAt = [this, OverCell, &HeldAt, &Held](const FVector3f& Place) -> float
		{
			const float Gx = Place.X * OverCell, Gy = Place.Y * OverCell, Gz = Place.Z * OverCell;
			const int32 Cx = FMath::FloorToInt32(Gx), Cy = FMath::FloorToInt32(Gy), Cz = FMath::FloorToInt32(Gz);
			const FIntVector InBlock(Cx >> 3, Cy >> 3, Cz >> 3);
			if (InBlock != HeldAt)
			{
				HeldAt = InBlock;
				Held = FindBlock(InBlock);
			}
			if (Held == INDEX_NONE)
			{
				return 0.f;
			}
			const float* V = &Field[Held * SomaFluidSurfacePoints] + ((Cz & 7) * SomaFluidSurfaceSide + (Cy & 7)) * SomaFluidSurfaceSide + (Cx & 7);
			const float Fx = Gx - float(Cx), Fy = Gy - float(Cy), Fz = Gz - float(Cz);
			return FMath::Lerp(FMath::Lerp(FMath::Lerp(V[0], V[1], Fx), FMath::Lerp(V[9], V[10], Fx), Fy), FMath::Lerp(FMath::Lerp(V[81], V[82], Fx), FMath::Lerp(V[90], V[91], Fx), Fy), Fz);
		};
		if (BlockCorners[b + 1] > First)
		{
			FLooksRound Round;
			if (bLooks || bVeined || bCold || Cuts.From.Num() > 0)
			{
				LooksRound(b, bLooks, bVeined, Cuts, Round);
			}
			static const int32 Ends[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
			for (int32 k = 0; k < 8; ++k)
			{
				for (int32 j = 0; j < 8; ++j)
				{
					for (int32 i = 0; i < 8; ++i)
					{
						const int32 Local = Cells[(k * 8 + j) * 8 + i];
						if (Local < 0)
						{
							continue;
						}
						const float* Here = Mine + (k * SomaFluidSurfaceSide + j) * SomaFluidSurfaceSide + i;
						const float Value[8] = { Here[0], Here[1], Here[9], Here[10], Here[81], Here[82], Here[90], Here[91] };
						FVector3f Sum = FVector3f::ZeroVector;
						int32 Hits = 0;
						for (int32 e = 0; e < 12; ++e)
						{
							const int32 A = Ends[e][0], B = Ends[e][1];
							if ((Value[A] > SomaFluidSurfaceLevel) != (Value[B] > SomaFluidSurfaceLevel))
							{
								const float Along = (SomaFluidSurfaceLevel - Value[A]) / (Value[B] - Value[A]);
								const FVector3f PA(float(A & 1), float((A >> 1) & 1), float(A >> 2)), PB(float(B & 1), float((B >> 1) & 1), float(B >> 2));
								Sum += PA + (PB - PA) * Along;
								++Hits;
							}
						}
						const FVector3f In = Sum / float(FMath::Max(Hits, 1));
						// (the way the counts fall off there, between the cell's eight points)
						const FVector3f Falls(
							FMath::Lerp(FMath::Lerp(Value[0] - Value[1], Value[2] - Value[3], In.Y), FMath::Lerp(Value[4] - Value[5], Value[6] - Value[7], In.Y), In.Z),
							FMath::Lerp(FMath::Lerp(Value[0] - Value[2], Value[1] - Value[3], In.X), FMath::Lerp(Value[4] - Value[6], Value[5] - Value[7], In.X), In.Z),
							FMath::Lerp(FMath::Lerp(Value[0] - Value[4], Value[1] - Value[5], In.X), FMath::Lerp(Value[2] - Value[6], Value[3] - Value[7], In.X), In.Y));
						const FVector3f Corner = (FVector3f(float(From.X + i), float(From.Y + j), float(From.Z + k)) + In) * Size;
						const FVector3f Outward = Falls.GetSafeNormal(1.e-12f, FVector3f::UpVector);
						Corners[First + Local] = Corner;
						Facing[First + Local] = Outward;
						if (bLooks)
						{
							LooksAt(b, Round, Corner, &CornerLooks[(First + Local) * MostLooks]);
						}
						if (bVeined)
						{
							CornerVeins[First + Local] = VeinsAt(b, Round, Corner);
						}
						if (bCold)
						{
							CornerCold[First + Local] = ColdAt(b, Round, Corner);
						}
						if (Cuts.From.Num() > 0)
						{
							CornerCuts[First + Local] = CutAt(b, Round, Cuts, Corner);
						}
						// How much liquid is behind it. Of a layer: as far as the corner stands over what the layer lies on.
						// Of liquid in the air: as far in as the particles count for more than the skin's level, looked for
						// every three quarters of a cell. And so of what stands well out from a layer, a string where it
						// leaves the coat it hangs from: its sides do not face away from what the layer lies on, and what is
						// behind them is its own far side. (Taken for a layer as far as the layer reached down it, the top of a
						// string was a band darker than the rest.)
						float Much = -1.f, Side = 0.f;
						if (Stood)
						{
							const float* Over = Stood + (k * SomaFluidSurfaceSide + j) * SomaFluidSurfaceSide + i;
							const float High[8] = { Over[0], Over[1], Over[9], Over[10], Over[81], Over[82], Over[90], Over[91] };
							if (FMath::Max(FMath::Max(FMath::Max(High[0], High[1]), FMath::Max(High[2], High[3])), FMath::Max(FMath::Max(High[4], High[5]), FMath::Max(High[6], High[7]))) < 1.e8f)
							{
								Much = FMath::Max(FMath::Lerp(FMath::Lerp(FMath::Lerp(High[0], High[1], In.X), FMath::Lerp(High[2], High[3], In.X), In.Y),
									FMath::Lerp(FMath::Lerp(High[4], High[5], In.X), FMath::Lerp(High[6], High[7], In.X), In.Y), In.Z), 0.f);
								if (FMath::Min3(FMath::Min3(High[0], High[1], High[2]), FMath::Min3(High[3], High[4], High[5]), FMath::Min(High[6], High[7])) < 1.e8f && Much > 0.35f)
								{
									const FVector3f Up((High[1] - High[0]) + (High[3] - High[2]) + (High[5] - High[4]) + (High[7] - High[6]),
										(High[2] - High[0]) + (High[3] - High[1]) + (High[6] - High[4]) + (High[7] - High[5]),
										(High[4] - High[0]) + (High[5] - High[1]) + (High[6] - High[2]) + (High[7] - High[3]));
									Side = FMath::SmoothStep(0.35f, 0.6f, Much) * (1.f - FMath::SmoothStep(0.25f, 0.65f, Outward | Up.GetSafeNormal(1.e-12f, Outward)));
								}
							}
						}
						const float Layer = FMath::Min(Much, SomaFluidSurfaceDeepest);
						if (Much >= 0.f && Side <= 0.f)
						{
							Behind[First + Local] = Layer;
							Backed[First + Local] = 1.f;
						}
						else
						{
							Side = Much >= 0.f ? Side : 1.f;
							const float Pace = 0.75f * Size;
							const int32 Paces = FMath::CeilToInt32(SomaFluidSurfaceDeepest / Pace);
							float Last = SomaFluidSurfaceLevel;
							Much = SomaFluidSurfaceDeepest;
							for (int32 n = 1; n <= Paces; ++n)
							{
								const float Counted = CountsAt(Corner - Outward * (Pace * float(n)));
								if (Counted < SomaFluidSurfaceLevel)
								{
									Much = (float(n - 1) + (Last - SomaFluidSurfaceLevel) / FMath::Max(Last - Counted, 1.e-6f)) * Pace;
									break;
								}
								Last = Counted;
							}
							Behind[First + Local] = FMath::Lerp(Layer, FMath::Clamp(Much, 0.5f * Size, SomaFluidSurfaceDeepest), Side);
							Backed[First + Local] = 1.f - Side;
						}
					}
				}
			}
		}
		if (BlockEdges[b + 1] == BlockEdges[b])
		{
			return;
		}
		// (the blocks below this one along each axis and along two at once: a cell of theirs is one of the four
		// round an edge that lies in one of this block's lower faces)
		int32 Below[8];
		for (int32 n = 0; n < 8; ++n)
		{
			Below[n] = n == 0 ? b : n == 7 ? INDEX_NONE : FindBlock(BlockAt[b] - FIntVector(n & 1, (n >> 1) & 1, n >> 2));
		}
		const auto CornerOf = [this, &Below](int32 i, int32 j, int32 k) -> int32
		{
			const int32 Which = (i < 0 ? 1 : 0) | (j < 0 ? 2 : 0) | (k < 0 ? 4 : 0);
			const int32 Block = Below[Which];
			if (Block == INDEX_NONE)
			{
				return INDEX_NONE;
			}
			const int32 Local = CellCorner[Block * SomaFluidSurfaceCells + ((k & 7) * 8 + (j & 7)) * 8 + (i & 7)];
			return Local < 0 ? INDEX_NONE : BlockCorners[Block] + Local;
		};
		// (how far over what the liquid lies on each point is, where that is known: no skin is made inside it)
		const float* Deep = BlockLies[b] ? &Under[(b * 5 + 1) * SomaFluidSurfacePoints] : nullptr;
		uint32* Out = &Indices[BlockEdges[b] * 6];
		for (int32 k = 0; k < 8; ++k)
		{
			for (int32 j = 0; j < 8; ++j)
			{
				const float* Here = Mine + (k * SomaFluidSurfaceSide + j) * SomaFluidSurfaceSide;
				const float* Above = Deep ? Deep + (k * SomaFluidSurfaceSide + j) * SomaFluidSurfaceSide : nullptr;
				for (int32 i = 0; i < 8; ++i, ++Here)
				{
					const bool bIn = Here[0] > SomaFluidSurfaceLevel;
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						const int32 Step = Axis == 0 ? 1 : Axis == 1 ? 9 : 81;
						if (bIn == (Here[Step] > SomaFluidSurfaceLevel))
						{
							continue;
						}
						bool bHidden = false;
						if (Above)
						{
							const float One = Above[i], Other = Above[i + Step];
							const float Along = (SomaFluidSurfaceLevel - Here[0]) / (Here[Step] - Here[0]);
							const float Stands = One < 1.e8f ? (Other < 1.e8f ? One + (Other - One) * Along : One) : Other;
							bHidden = Stands < -SomaFluidSurfaceHidden;
						}
						// The four cells round the edge, going round it: the turn from the first to the second to the
						// third is about the edge's own axis.
						int32 Round[4];
						if (Axis == 0)
						{
							Round[0] = CornerOf(i, j - 1, k - 1);
							Round[1] = CornerOf(i, j, k - 1);
							Round[2] = CornerOf(i, j, k);
							Round[3] = CornerOf(i, j - 1, k);
						}
						else if (Axis == 1)
						{
							Round[0] = CornerOf(i - 1, j, k - 1);
							Round[1] = CornerOf(i - 1, j, k);
							Round[2] = CornerOf(i, j, k);
							Round[3] = CornerOf(i, j, k - 1);
						}
						else
						{
							Round[0] = CornerOf(i - 1, j - 1, k);
							Round[1] = CornerOf(i, j - 1, k);
							Round[2] = CornerOf(i, j, k);
							Round[3] = CornerOf(i - 1, j, k);
						}
						if (bHidden || Round[0] == INDEX_NONE || Round[1] == INDEX_NONE || Round[2] == INDEX_NONE || Round[3] == INDEX_NONE)
						{
							Out[0] = Out[1] = Out[2] = Out[3] = Out[4] = Out[5] = 0;
						}
						else if (bIn)
						{
							// (the liquid is at the edge's lower end: the skin faces up along the axis, and a triangle is
							// seen from the side it goes round clockwise from)
							Out[0] = uint32(Round[0]);
							Out[1] = uint32(Round[2]);
							Out[2] = uint32(Round[1]);
							Out[3] = uint32(Round[0]);
							Out[4] = uint32(Round[3]);
							Out[5] = uint32(Round[2]);
						}
						else
						{
							Out[0] = uint32(Round[0]);
							Out[1] = uint32(Round[1]);
							Out[2] = uint32(Round[2]);
							Out[3] = uint32(Round[0]);
							Out[4] = uint32(Round[2]);
							Out[5] = uint32(Round[3]);
						}
						Out += 6;
					}
				}
			}
		}
	});
	Spend(3);
	// The ways the corners face, evened out between each and those in the cells round it, the more alike they face the
	// more: how the particles happen to lie shows in the shine long before it does in the skin's shape.
	for (int32 Again = 0; Again < EvenFacing; ++Again)
	{
		FacingNext.SetNumUninitialized(AllCorners, EAllowShrinking::No);
		ParallelFor(TEXT("SomaFluidSurfaceFacing"), Blocks, 8, [this](int32 b)
		{
			if (BlockCorners[b + 1] == BlockCorners[b])
			{
				return;
			}
			int32 Round[27];
			for (int32 n = 0; n < 27; ++n)
			{
				Round[n] = n == 13 ? b : FindBlock(BlockAt[b] + FIntVector(n % 3 - 1, n / 3 % 3 - 1, n / 9 - 1));
			}
			const int16* Cells = &CellCorner[b * SomaFluidSurfaceCells];
			for (int32 k = 0; k < 8; ++k)
			{
				for (int32 j = 0; j < 8; ++j)
				{
					for (int32 i = 0; i < 8; ++i)
					{
						const int32 Local = Cells[(k * 8 + j) * 8 + i];
						if (Local < 0)
						{
							continue;
						}
						const FVector3f Own = Facing[BlockCorners[b] + Local];
						FVector3f Sum = Own;
						for (int32 z = k - 1; z <= k + 1; ++z)
						{
							for (int32 y = j - 1; y <= j + 1; ++y)
							{
								const int32 Row = (((z + 8) >> 3) * 3 + ((y + 8) >> 3)) * 3, InRow = ((z & 7) * 8 + (y & 7)) * 8;
								for (int32 x = i - 1; x <= i + 1; ++x)
								{
									const int32 Block = Round[Row + ((x + 8) >> 3)];
									const int32 Theirs = Block != INDEX_NONE ? CellCorner[Block * SomaFluidSurfaceCells + InRow + (x & 7)] : -1;
									if (Theirs >= 0)
									{
										const FVector3f& Other = Facing[BlockCorners[Block] + Theirs];
										Sum += Other * FMath::Square(FMath::Max(Own | Other, 0.f));
									}
								}
							}
						}
						FacingNext[BlockCorners[b] + Local] = Sum.GetSafeNormal(1.e-12f, Own);
					}
				}
			}
		});
		Swap(Facing, FacingNext);
	}
	Spend(4);
}
