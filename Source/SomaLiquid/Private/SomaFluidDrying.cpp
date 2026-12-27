#include "SomaFluidDrying.h"

#include <algorithm>

/** So deep a heap dries at a time, from the top down, and what is no deeper dries all at once (particles). */
static constexpr float SomaDryDeep = 3.f;
/** What has been out for less than this only just came (s): it is on its way yet, and doesn't make room for more. */
static constexpr float SomaDryJustCame = 1.f;

void FSomaFluidDrying::FCubes::Begins(const FVector& Origin, double Across)
{
	Per = float(1.0 / Across);
	// (Half a cube up: floors lie at round heights more often than not, and are in the midst of a layer of cubes then, not where two meet.)
	const FVector Is = Origin / Across + FVector(0.0, 0.0, 0.5);
	First = FIntVector(FMath::FloorToInt32(Is.X), FMath::FloorToInt32(Is.Y), FMath::FloorToInt32(Is.Z));
	From = FVector3f(float(Is.X - double(First.X)), float(Is.Y - double(First.Y)), float(Is.Z - double(First.Z)));
}

FIntVector FSomaFluidDrying::FCubes::At(const FVector3f& P) const
{
	// (Their upright sides are waves, a fifth of a cube to either side, that come round once a cube: so all are alike, and each fits the next.)
	const auto Wave = [](float U)
	{
		const float Off = 2.f * (U - FMath::FloorToFloat(U)) - 1.f;
		return 0.8f * Off * (1.f - FMath::Abs(Off));
	};
	const FVector3f Is = P * Per + From;
	return FIntVector(First.X + FMath::FloorToInt32(Is.X + Wave(Is.Y)), First.Y + FMath::FloorToInt32(Is.Y + Wave(Is.X)), First.Z + FMath::FloorToInt32(Is.Z));
}

static FORCEINLINE uint32 SomaDryPlace(const FIntVector& Cube)
{
	const uint32 Mixed = (uint32(Cube.X) * 73856093u) ^ (uint32(Cube.Y) * 19349663u) ^ (uint32(Cube.Z) * 83492791u);
	return Mixed ^ (Mixed >> 15);
}

void FSomaFluidDrying::FTable::Begins(int32 Expect)
{
	Cubes.Reset();
	const int32 Wide = int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Expect, 64))));
	Places.Init(INDEX_NONE, Wide);
	Mask = uint32(Wide - 1);
}

int32 FSomaFluidDrying::FTable::Find(const FIntVector& Cube) const
{
	for (uint32 Place = SomaDryPlace(Cube) & Mask;; Place = (Place + 1u) & Mask)
	{
		const int32 Is = Places[int32(Place)];
		if (Is == INDEX_NONE || Cubes[Is] == Cube)
		{
			return Is;
		}
	}
}

int32 FSomaFluidDrying::FTable::FindOrAdd(const FIntVector& Cube)
{
	if (2 * (Cubes.Num() + 1) > Places.Num())
	{
		Widens();
	}
	uint32 Place = SomaDryPlace(Cube) & Mask;
	while (Places[int32(Place)] != INDEX_NONE)
	{
		if (Cubes[Places[int32(Place)]] == Cube)
		{
			return Places[int32(Place)];
		}
		Place = (Place + 1u) & Mask;
	}
	Places[int32(Place)] = Cubes.Num();
	return Cubes.Add(Cube);
}

void FSomaFluidDrying::FTable::Widens()
{
	const int32 Wide = 2 * Places.Num();
	Places.Init(INDEX_NONE, Wide);
	Mask = uint32(Wide - 1);
	for (int32 c = 0; c < Cubes.Num(); ++c)
	{
		uint32 Place = SomaDryPlace(Cubes[c]) & Mask;
		while (Places[int32(Place)] != INDEX_NONE)
		{
			Place = (Place + 1u) & Mask;
		}
		Places[int32(Place)] = c;
	}
}

void FSomaFluidDrying::Patches(const FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, const FVector& Origin, float Across, FWhich Stays, TArray<FSomaFluidPatch>& Out)
{
	Out.Reset();
	const int32 Count = Sim.Num();
	if (Count == 0 || Across <= 0.f)
	{
		return;
	}
	Cubes.Begins(Origin, Across);
	Table.Begins(128);
	Sums.Reset();
	int32 Which = INDEX_NONE;
	FSomaFluidHolds Holds(Sim);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector3f& At = Sim.At[i];
		const FIntVector Cube = Cubes.At(At);
		// (one is more often than not in the same as the one before it)
		if (Which == INDEX_NONE || Table.Cubes[Which] != Cube)
		{
			Which = Table.FindOrAdd(Cube);
			if (Which == Sums.Num())
			{
				Sums.AddDefaulted();
			}
		}
		FSum& Sum = Sums[Which];
		++Sum.Num;
		Sum.Low = FVector3f::Min(Sum.Low, At);
		Sum.High = FVector3f::Max(Sum.High, At);
		Sum.Middle += At;
		Sum.Youngest = FMath::Min(Sum.Youngest, FMath::Max(Sim.Age[i], 0.f));
		// (each counts for one of these at the most)
		if (IsHeld(Sim, Holds, i))
		{
			++Sum.Held;
		}
		else if (IsOnBody(Sim, Lay, i))
		{
			++Sum.OnBodies;
		}
		else if (Stays(i))
		{
			++Sum.Stays;
		}
		else if (Sim.Dries[i] > 0.f)
		{
			++Sum.Drying;
		}
		if (Sim.Touches[i].Solid != INDEX_NONE)
		{
			++Sum.Touch;
			Sum.Still += Sim.Lain[i];
			Sum.Thick += Sim.ThickAt(i);
		}
		const int32 Kind = Sim.Kind[i];
		if (Sum.Ahead == 0)
		{
			Sum.Liquid = Kind;
		}
		Sum.Ahead += Kind == Sum.Liquid ? 1 : -1;
	}
	Out.SetNum(Sums.Num());
	for (int32 p = 0; p < Sums.Num(); ++p)
	{
		const FSum& Sum = Sums[p];
		FSomaFluidPatch& Patch = Out[p];
		Patch.Cube = Table.Cubes[p];
		Patch.Across = Across;
		Patch.Middle = FVector(Sum.Middle / float(Sum.Num)) + Origin;
		Patch.Box = FBox(FVector(Sum.Low) + Origin, FVector(Sum.High) + Origin);
		Patch.Num = Sum.Num;
		Patch.Held = Sum.Held;
		Patch.OnBodies = Sum.OnBodies;
		Patch.Stays = Sum.Stays;
		Patch.Drying = Sum.Drying;
		Patch.Youngest = Sum.Youngest;
		Patch.LiesStill = Sum.Touch > 0 ? Sum.Still / float(Sum.Touch) : 0.f;
		Patch.Thick = Sum.Touch > 0 ? Sum.Thick / float(Sum.Touch) : 0.f;
		Patch.Liquid = Sum.Liquid;
	}
	// Those beside what is in use are too.
	for (const FSomaFluidPatch& Each : Out)
	{
		for (int32 n = 0; n < 27 && (Each.Held > 0 || Each.OnBodies > 0); ++n)
		{
			const int32 Next = Table.Find(Each.Cube + FIntVector(n % 3 - 1, n / 3 % 3 - 1, n / 9 - 1));
			if (Next != INDEX_NONE)
			{
				Out[Next].bInUse = true;
			}
		}
	}
}

bool FSomaFluidDrying::Picks(const TArray<FSomaFluidPatch>& Of, bool bAway, const FVector& Origin)
{
	Table.Begins(Of.Num());
	float Across = 0.f;
	for (const FSomaFluidPatch& Each : Of)
	{
		if ((Each.AwayFor > 0.f) != bAway || Each.Across <= 0.f)
		{
			continue;
		}
		if (Across == 0.f)
		{
			Across = Each.Across;
			Cubes.Begins(Origin, Across);
		}
		// (they are all of one laying out of the world)
		if (Each.Across == Across)
		{
			Table.FindOrAdd(Each.Cube);
		}
	}
	return Across > 0.f;
}

int32 FSomaFluidDrying::Dry(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich IsToGo, float Seconds, int32 Most)
{
	const float Column = 0.5f / Sim.Spacing;
	Picked.Reset();
	FSomaFluidHolds Holds(Sim);
	for (int32 i = 0; i < Sim.Num(); ++i)
	{
		if (Sim.Dries[i] > 0.f || IsHeld(Sim, Holds, i) || IsOnBody(Sim, Lay, i) || !IsToGo(i))
		{
			continue;
		}
		const FVector3f& At = Sim.At[i];
		FPick& Pick = Picked.AddDefaulted_GetRef();
		Pick.Column = (uint64(uint32(FMath::FloorToInt32(At.X * Column))) << 32) | uint64(uint32(FMath::FloorToInt32(At.Y * Column)));
		Pick.High = At.Z;
		// (the barest first, but not to a hair: an edge that went row by row would be as if cut)
		Pick.Bare = float(Sim.Neighbours[i]) + 5.f * Draws();
		Pick.Index = i;
	}
	if (Most > 0 && Picked.Num() > Most)
	{
		std::nth_element(Picked.GetData(), Picked.GetData() + Most, Picked.GetData() + Picked.Num(), [](const FPick& One, const FPick& Other) { return One.Bare < Other.Bare; });
		Picked.SetNum(Most, EAllowShrinking::No);
	}
	std::sort(Picked.GetData(), Picked.GetData() + Picked.Num(), [](const FPick& One, const FPick& Other) { return One.Column != Other.Column ? One.Column < Other.Column : One.High > Other.High; });
	const float Pace = 1.f / FMath::Max(Seconds, 1.e-3f);
	for (int32 a = 0, b = 0; a < Picked.Num(); a = b)
	{
		// (as far down as the liquid goes on: what lies under a ledge is no part of what lies on it)
		for (b = a + 1; b < Picked.Num() && Picked[b].Column == Picked[a].Column && Picked[b - 1].High - Picked[b].High < 2.5f * Sim.Spacing; ++b)
		{
		}
		const float Top = Picked[a].High, Deep = Top - Picked[b - 1].High;
		// How much of all the time each takes that lies in this column, and when it begins: so that the last are gone when it is over.
		const float Each = Deep > SomaDryDeep * Sim.Spacing ? SomaDryDeep * Sim.Spacing / Deep : 1.f;
		for (int32 k = a; k < b; ++k)
		{
			const int32 i = Picked[k].Index;
			const float Takes = Each * TimeOf(Sim, i), Begins = Each < 1.f ? (1.f - Each) * (Top - Picked[k].High) / Deep : 0.f;
			Sim.Dries[i] = Pace / Takes;
			// (what is more than all of it is how long it waits: it is seen whole until that is over)
			Sim.Shows[i] = FMath::Min(Sim.Shows[i], 1.f) + Begins / Takes;
		}
	}
	Num += Picked.Num();
	return Picked.Num();
}

void FSomaFluidDrying::Firsts(int32 Many)
{
	if (Many < Goers.Num())
	{
		std::nth_element(Goers.GetData(), Goers.GetData() + Many, Goers.GetData() + Goers.Num(), [](const FGoer& One, const FGoer& Other) { return One.Turn < Other.Turn; });
		Goers.SetNum(Many, EAllowShrinking::No);
	}
}

int32 FSomaFluidDrying::DryOldest(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich Stays, float Seconds, int32 Many)
{
	Goers.Reset();
	FSomaFluidHolds Holds(Sim);
	for (int32 i = 0; i < Sim.Num(); ++i)
	{
		if (Sim.Dries[i] <= 0.f && Sim.Age[i] > SomaDryJustCame && !IsHeld(Sim, Holds, i) && !IsOnBody(Sim, Lay, i) && !Stays(i))
		{
			Goers.Add({ -Sim.Age[i], i });
		}
	}
	Firsts(Many);
	Goers.Sort([](const FGoer& One, const FGoer& Other) { return One.Index < Other.Index; });
	// (asked of one after the other, from the first to the last)
	int32 Next = 0;
	return Dry(Sim, Lay, [this, &Next](int32 i)
	{
		while (Next < Goers.Num() && Goers[Next].Index < i)
		{
			++Next;
		}
		return Next < Goers.Num() && Goers[Next].Index == i;
	}, Seconds, 0);
}

float FSomaFluidDrying::TurnOf(const FSomaFluidSolver& Sim, FSomaFluidHolds& Holds, const FSomaFluidSolids& Lay, int32 i, float LiesFor, bool bAny)
{
	if (IsHeld(Sim, Holds, i))
	{
		return MAX_flt;
	}
	// (each kind has a whole number for itself, and what is less than one tells its own apart)
	const bool bOnBody = IsOnBody(Sim, Lay, i);
	if (!bOnBody && Sim.Dries[i] > 0.f)
	{
		return Sim.Shows[i] / (1.f + Sim.Shows[i]);
	}
	if (!bOnBody && Sim.Lain[i] > LiesFor)
	{
		return 1.f + 1.f / (1.f + Sim.Lain[i]);
	}
	return bAny && Sim.Age[i] > SomaDryJustCame ? (bOnBody ? 4.f : 3.f) + 1.f / (1.f + Sim.Age[i]) : MAX_flt;
}

int32 FSomaFluidDrying::MayGoAtOnce(const FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich Stays, float LiesFor, bool bAny) const
{
	int32 May = 0;
	FSomaFluidHolds Holds(Sim);
	for (int32 i = 0; i < Sim.Num(); ++i)
	{
		May += TurnOf(Sim, Holds, Lay, i, LiesFor, bAny) < MAX_flt && !Stays(i) ? 1 : 0;
	}
	return May;
}

int32 FSomaFluidDrying::AtOnce(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, FWhich Stays, float LiesFor, bool bAny, int32 Many)
{
	if (Many <= 0)
	{
		return 0;
	}
	Goers.Reset();
	FSomaFluidHolds Holds(Sim);
	for (int32 i = 0; i < Sim.Num(); ++i)
	{
		if (const float Turn = TurnOf(Sim, Holds, Lay, i, LiesFor, bAny); Turn < MAX_flt && !Stays(i))
		{
			Goers.Add({ Turn, i });
		}
	}
	Firsts(Many);
	// (from the last to the first: each that is taken out has the last of all put in its place)
	Goers.Sort([](const FGoer& One, const FGoer& Other) { return One.Index > Other.Index; });
	for (const FGoer& Each : Goers)
	{
		Num -= Sim.Dries[Each.Index] != 0.f ? 1 : 0;
		Sim.Remove(Each.Index);
	}
	return Goers.Num();
}

int32 FSomaFluidDrying::Goes(FSomaFluidSolver& Sim, const FSomaFluidSolids& Lay, float Dt, float After)
{
	if (Num == 0 && !bLooks && After <= 0.f)
	{
		return 0;
	}
	bLooks = false;
	Num = 0;
	int32 Gone = 0;
	FSomaFluidHolds Holds(Sim);
	// (from the last to the first: each that is taken out has the last of all put in its place)
	for (int32 i = Sim.Num() - 1; i >= 0; --i)
	{
		float& By = Sim.Dries[i];
		float& Shown = Sim.Shows[i];
		const bool bItsTime = After > 0.f && Sim.Age[i] > After;
		if (By == 0.f && !bItsTime)
		{
			continue;
		}
		if (!IsHeld(Sim, Holds, i) && (bItsTime || (By > 0.f && !IsOnBody(Sim, Lay, i))))
		{
			if (By <= 0.f)
			{
				By = 2.f / (After * TimeOf(Sim, i));
			}
			Shown -= By * Dt;
			if (Shown <= 0.f)
			{
				Sim.Remove(i);
				++Gone;
				continue;
			}
		}
		else
		{
			// (grows whole again, as fast as it went)
			By = -FMath::Abs(By);
			Shown = FMath::Min(Shown, 1.f) - By * Dt;
			if (Shown >= 1.f)
			{
				Shown = 1.f;
				By = 0.f;
				continue;
			}
		}
		++Num;
	}
	return Gone;
}
