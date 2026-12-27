#include "SomaFluidCold.h"

#include "SomaFluidState.h"
#include "SomaLiquids.h"

/** How hard cold holds back what flies through it (1/s), once that is as cold as can be: it falls no faster than 33 cm/s. */
static constexpr float SomaColdBrakes = 30.f;
/** What sets goes no faster than this (cm/s), and lies no further from what holds it than so many particles' widths. */
static constexpr float SomaColdSlow = 45.f;
static constexpr float SomaColdHolds = 1.4f;
/** How much longer or shorter one lump of it stays than another, and how large a lump is (cm); and how much sooner what lies bare goes than what is all inside. */
static constexpr float SomaColdUneven = 0.14f;
static constexpr float SomaColdLump = 5.f;
static constexpr float SomaColdBare = 0.35f;

static uint32 SomaColdHash(int32 X, int32 Y, int32 Z)
{
	uint32 Hash = (uint32(X) * 0x8da6b343u) ^ (uint32(Y) * 0xd8163841u) ^ (uint32(Z) * 0xcb1ab31fu);
	Hash ^= Hash >> 13;
	Hash *= 0x5bd1e995u;
	return Hash ^ (Hash >> 15);
}

static uint32 SomaColdHashAt(const FVector3f& At, float Over)
{
	return SomaColdHash(FMath::FloorToInt32(At.X * Over), FMath::FloorToInt32(At.Y * Over), FMath::FloorToInt32(At.Z * Over));
}

void FSomaFluidCold::Comes(const FSomaCold& Cold)
{
	// (one that is told of so many in a frame is asked to do what no game wants)
	if (Waits.Num() < 64)
	{
		Waits.Add(Cold);
	}
}

void FSomaFluidCold::Forgets()
{
	Waits.Reset();
	Holders.Reset();
	bAny = false;
	NumCold = NumSet = 0;
}

void FSomaFluidCold::Keep(const FBy& By, float Dt)
{
	if (!IsAny() || Dt <= 0.f)
	{
		Holders.Reset();
		TookMs = 0.0;
		return;
	}
	const double Began = FPlatformTime::Seconds();
	FSomaFluidSolver& Sim = By.Sim;
	const TArray<FSomaCold> Here = MoveTemp(Waits);
	Waits.Reset();
	TArray<FSomaColdReach, TInlineAllocator<4>> Reaches;
	FBox Round(ForceInit);
	for (const FSomaCold& Each : Here)
	{
		Reaches.Emplace(Each);
		Round += Each.GetBox();
		ThawsIn = Each.Much > 0.f ? FMath::Max(Each.ThawsIn, 0.05f) : ThawsIn;
	}
	const FBox3f Box = Round.IsValid ? FBox3f(FVector3f(Round.Min - By.Origin), FVector3f(Round.Max - By.Origin)) : FBox3f(ForceInit);
	TArray<float, TInlineAllocator<32>> Hardens, Freezes;
	for (const FSomaLiquid& Each : By.Liquids)
	{
		Hardens.Add(FMath::Clamp(Each.Behaviour.Hardens, 0.f, 1.f));
		Freezes.Add(Hardens.Last() > 0.f ? FMath::Max(Each.Behaviour.Freezes, 0.f) : 0.f);
	}
	struct FRun
	{
		int32 Cold = 0;
		int32 Set = 0;
		FNews Gives;
	};
	TArray<FRun> Runs;
	Runs.SetNum(SomaFluidRuns(Sim.Num()));
	const bool bTouches = Sim.Touches.Num() == Sim.Num(), bNear = Sim.Neighbours.Num() == Sim.Num();
	const float Falls = Dt / ThawsIn;
	SomaFluidInRuns(TEXT("SomaFluidColds"), Sim.Num(), [&](int32 Which, int32 FirstOne, int32 End)
	{
		FRun& Run = Runs[Which];
		for (int32 i = FirstOne; i < End; ++i)
		{
			const bool bReached = Box.IsValid && Box.IsInsideOrOn(Sim.At[i]);
			if (!bReached && Sim.Cold[i] <= 0.f && Sim.Stays[i] == 0.f)
			{
				continue;
			}
			if (Sim.InPipe(i) || !Hardens.IsValidIndex(Sim.Kind[i]))
			{
				// (one that is still on its way out of a pipe has its time before it)
				Run.Cold += Sim.Cold[i] > 0.f ? 1 : 0;
				continue;
			}
			// (A liquid that no cold does anything to, Hardens 0, gets none. But what the game has set of it for a while has to be let go of like any other, and what was cold before it was told to be such a liquid gets warm.)
			const float Hard = Hardens[Sim.Kind[i]] > 0.f ? Hardens[Sim.Kind[i]] : 1.f;
			float Share = 0.f, StaysFor = 0.f;
			if (bReached)
			{
				const FVector Place = FVector(Sim.At[i]) + By.Origin;
				for (int32 n = 0; n < Here.Num(); ++n)
				{
					const float Gets = Reaches[n].At(Place) * Here[n].Much;
					Share += Gets > 0.f ? Gets * Freezes[Sim.Kind[i]] : Gets;
					StaysFor = Gets > 0.f ? FMath::Max(StaysFor, Here[n].StaysFor) : StaysFor;
				}
			}
			// (how far it is on its way; whether it is set; and for how much longer it stays as cold as it is, which is told by whether that is more or less than nothing)
			// (Set for good it was by the game's own word: cold comes to it and goes again, and is seen on it, but that is all.)
			const bool bWas = Sim.IsSet(i), bForGood = Sim.IsSetForGood(i);
			float Far = Sim.Cold[i] / Hard, Keeps = FMath::Abs(Sim.Stays[i]);
			if (Far <= 0.f && Share <= 0.f && (!bWas || bForGood))
			{
				continue;
			}
			bool bSet = bWas;
			if (Share > 0.f)
			{
				Far = FMath::Min(Far + Share, 1.f);
				Keeps = FMath::Max(Keeps, StaysFor * Far);
				if (!bSet)
				{
					const FSomaFluidTouch* Touch = bTouches && Sim.Touches[i].Solid != INDEX_NONE && Sim.Touches[i].Distance < Sim.Spacing ? &Sim.Touches[i] : nullptr;
					const FVector3f With = Touch ? Touch->Going : FVector3f::ZeroVector;
					Sim.Going[i] = With + (Sim.Going[i] - With) * FMath::Exp(-SomaColdBrakes * Hard * Far * Far * Dt);
				}
			}
			else if (Share < 0.f)
			{
				Far = FMath::Max(Far + Share, 0.f);
				Keeps *= bForGood ? 1.f : Far;
				bSet &= bForGood || Far > 0.8f;
			}
			else
			{
				const uint32 Lump = SomaColdHashAt(Sim.At[i], 1.f / SomaColdLump);
				const float Bare = bNear ? 1.f - FMath::Min(float(Sim.Neighbours[i]) / 26.f, 1.f) : 0.f;
				const float Goes = 1.f + SomaColdUneven * (2.f * float(Lump & 0xffffu) / 65535.f - 1.f) + SomaColdBare * Bare;
				if (Keeps > 0.f && !bForGood)
				{
					Keeps = FMath::Max(Keeps - Dt * Goes, 0.f);
				}
				else
				{
					Far = FMath::Max(Far - Falls * Goes, 0.f);
				}
				bSet &= Keeps > 0.f;
			}
			if (bSet && bTouches && !bForGood)
			{
				// (what somebody or something comes into breaks, there where it does)
				const FSomaFluidTouch& Touch = Sim.Touches[i];
				if (Touch.Solid != INDEX_NONE && Touch.Distance < 0.25f * Sim.Spacing && (By.Solids.IsSkin(Touch.Solid) || Touch.Going.SizeSquared() > 100.f))
				{
					bSet = false;
					Far = FMath::Min(Far, Broken);
					Keeps = 0.f;
				}
			}
			if (bWas && !bSet)
			{
				Sim.Sets(i, 0.f);
				Run.Gives.Adds(FVector(Sim.At[i]) + By.Origin);
			}
			Sim.Cold[i] = Far * Hard;
			Sim.Stays[i] = bSet ? Keeps : -Keeps;
			if (bSet)
			{
				// (what is set doesn't dry up)
				Sim.Age[i] = FMath::Max(Sim.Age[i] - Dt, 1.e-3f);
			}
			// (what is set for a while has its time running down, cold or not)
			Run.Cold += Far > 0.f || (bSet && !bForGood) ? 1 : 0;
			Run.Set += bSet ? 1 : 0;
		}
	});
	NumCold = NumSet = 0;
	for (const FRun& Run : Runs)
	{
		NumCold += Run.Cold;
		NumSet += Run.Set;
		Gives.Num += Run.Gives.Num;
		Gives.Sum += Run.Gives.Sum;
	}
	bAny = NumCold > 0;
	Since += Dt;
	if (bAny && bTouches && Since >= 0.1f)
	{
		Since = 0.f;
		Rests(By, Hardens);
	}
	Holders.Reset();
	TookMs = 1000.0 * (FPlatformTime::Seconds() - Began);
}

void FSomaFluidCold::Rests(const FBy& By, TConstArrayView<float> Hardens)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidColdRests);
	FSomaFluidSolver& Sim = By.Sim;
	const float Reach = SomaColdHolds * Sim.Spacing, Over = 1.f / Reach, Near = Sim.Stands() + 0.75f * Sim.Spacing;
	Might.Reset();
	Looks.Reset();
	for (int32 i = 0; i < Sim.Num(); ++i)
	{
		if (Sim.Cold[i] < Enough || Hardens[Sim.Kind[i]] < 1.f || Sim.InPipe(i))
		{
			// (one that is set, and has got warmer since, is let go of by its warmth: Keep)
			if (!Sim.IsSet(i))
			{
				continue;
			}
		}
		if (!Sim.IsSet(i))
		{
			const FSomaFluidTouch& Touch = Sim.Touches[i];
			const bool bOnSkin = Touch.Solid != INDEX_NONE && By.Solids.IsSkin(Touch.Solid) && Touch.Distance < 1.3f * Sim.Spacing;
			if (Sim.Going[i].SizeSquared() > FMath::Square(SomaColdSlow) || bOnSkin || Sim.Stays[i] >= 0.f || By.IsHeld(i))
			{
				continue;
			}
		}
		Might.Add(i);
	}
	const int32 Count = Might.Num();
	if (Count == 0)
	{
		return;
	}
	const uint32 Buckets = FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(Count, 16)));
	First.Init(INDEX_NONE, int32(Buckets));
	Next.SetNumUninitialized(Count, EAllowShrinking::No);
	Does.Init(false, Count);
	for (int32 n = 0; n < Count; ++n)
	{
		const uint32 In = SomaColdHashAt(Sim.At[Might[n]], Over) & (Buckets - 1);
		Next[n] = First[In];
		First[In] = n;
	}
	const auto Found = [this](int32 n)
	{
		if (!Does[n])
		{
			Does[n] = true;
			Looks.Add(n);
		}
	};
	int32 LoosePart = INDEX_NONE - 1;
	bool bLoose = false;
	for (int32 n = 0; n < Count; ++n)
	{
		if (Sim.IsSetForGood(Might[n]))
		{
			// (it needs nothing that holds it, and holds what sets against it)
			Found(n);
			continue;
		}
		const FSomaFluidTouch& Touch = Sim.Touches[Might[n]];
		if (Touch.Solid == INDEX_NONE || Touch.Distance > Near || By.Solids.IsSkin(Touch.Solid) || Touch.Going.SizeSquared() > 1.f)
		{
			continue;
		}
		if (const int32 Part = By.Solids.PartOf(Touch); Part != LoosePart)
		{
			LoosePart = Part;
			bLoose = By.IsLoose(Part);
		}
		if (!bLoose)
		{
			Found(n);
		}
	}
	for (const TPair<FVector, float>& Each : Holders)
	{
		const FVector3f At(Each.Key - By.Origin);
		for (int32 n = 0; n < Count; ++n)
		{
			if (FVector3f::DistSquared(Sim.At[Might[n]], At) < FMath::Square(Each.Value + Reach))
			{
				Found(n);
			}
		}
	}
	while (Looks.Num() > 0)
	{
		const FVector3f At = Sim.At[Might[Looks.Pop(EAllowShrinking::No)]];
		const FIntVector Cell(FMath::FloorToInt32(At.X * Over), FMath::FloorToInt32(At.Y * Over), FMath::FloorToInt32(At.Z * Over));
		for (int32 c = 0; c < 27; ++c)
		{
			const uint32 In = SomaColdHash(Cell.X + c % 3 - 1, Cell.Y + (c / 3) % 3 - 1, Cell.Z + c / 9 - 1) & (Buckets - 1);
			for (int32 n = First[In]; n != INDEX_NONE; n = Next[n])
			{
				if (!Does[n] && FVector3f::DistSquared(Sim.At[Might[n]], At) < Reach * Reach)
				{
					Found(n);
				}
			}
		}
	}
	for (int32 n = 0; n < Count; ++n)
	{
		const int32 i = Might[n];
		const bool bIs = Sim.IsSet(i);
		if (Does[n] && !bIs)
		{
			Sim.Sets(i, -Sim.Stays[i]);
			Sets.Adds(FVector(Sim.At[i]) + By.Origin);
			++NumSet;
		}
		else if (!Does[n] && bIs)
		{
			const float Keeps = Sim.Stays[i];
			Sim.Sets(i, 0.f);
			Sim.Stays[i] = -Keeps;
			Gives.Adds(FVector(Sim.At[i]) + By.Origin);
			--NumSet;
		}
	}
}

bool FSomaFluidCold::TakesNews(double Now, FNews& OutSets, FNews& OutGives)
{
	if ((Sets.Num == 0 && Gives.Num == 0) || (Now >= ToldAt && Now - ToldAt < 0.25))
	{
		return false;
	}
	ToldAt = Now;
	OutSets = Sets;
	OutGives = Gives;
	Sets = Gives = FNews();
	return true;
}
