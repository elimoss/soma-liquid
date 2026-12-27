#include "SomaSkinRuns.h"

#include "Async/ParallelFor.h"
#include "SomaFluidSkinSource.h"

/** A mover with less of a vertex than this is not gone by: what it does to it is less than what the bones do not tell anyway. */
static constexpr float SomaSkinRunsLeast = 0.05f;

void FSomaSkinRuns::Make(const FSomaFluidSkinRest& Rest, TConstArrayView<FIntVector> Between)
{
	const int32 NumVerts = Rest.At.Num(), NumPlaces = NumVerts + Between.Num(), NumInfluences = FMath::Max(Rest.NumInfluences, 0);
	const bool bMoved = NumInfluences > 0 && Rest.Movers.Num() >= NumVerts * NumInfluences && Rest.Weights.Num() >= NumVerts * NumInfluences;
	Places.Reset();
	Starts.Reset();
	PartStarts.Reset();
	Parts.Reset();
	Movers.Reset();
	MostMover = INDEX_NONE;
	if (NumVerts == 0)
	{
		return;
	}
	const auto At = [&Rest, Between, NumVerts](int32 Place)
	{
		if (Place < NumVerts)
		{
			return Rest.At[Place];
		}
		const FIntVector& Its = Between[Place - NumVerts];
		return (Rest.At[Its.X] + Rest.At[Its.Y] + Rest.At[Its.Z]) * (1.f / 3.f);
	};
	// Side by side along a curve that goes through all of the room about the mesh and stays near where it has been (Morton's): by the
	// cell each place is in, a number that has the bits of the cell's own three in turn.
	FBox3f Room(ForceInit);
	for (const FVector3f& Place : Rest.At)
	{
		Room += Place;
	}
	const float Over = 1.f / FMath::Max(Room.GetSize().GetMax() / 1023.f, 0.25f);
	TArray<uint64> Sorted;
	Sorted.SetNumUninitialized(NumPlaces);
	for (int32 Place = 0; Place < NumPlaces; ++Place)
	{
		const FVector3f In = (At(Place) - Room.Min) * Over;
		const auto Along = [](float Lies) { return FMath::MortonCode3(uint32(FMath::Clamp(FMath::FloorToInt32(Lies), 0, 1023))); };
		Sorted[Place] = (uint64(Along(In.X) | (Along(In.Y) << 1) | (Along(In.Z) << 2)) << 32) | uint64(uint32(Place));
	}
	Sorted.Sort();
	Places.SetNumUninitialized(NumPlaces);
	Starts.Add(0);
	FBox3f Box(ForceInit);
	for (int32 n = 0; n < NumPlaces; ++n)
	{
		const int32 Place = int32(uint32(Sorted[n]));
		const FVector3f Is = At(Place);
		const FBox3f Grown = Box + Is;
		const bool bEnds = n > Starts.Last() && (n - Starts.Last() >= Long || Grown.GetSize().GetMax() > Widest);
		if (bEnds)
		{
			Starts.Add(n);
		}
		Box = bEnds ? FBox3f(Is, Is) : Grown;
		Places[n] = Place;
	}
	Starts.Add(NumPlaces);
	if (!bMoved)
	{
		return;
	}
	// What of each run goes with which mover. (A place between three vertices is somewhere between where those are: so it counts as
	// the three of them.)
	struct FWith
	{
		int32 Mover;
		FBox3f Box;
	};
	TArray<TArray<FWith, TInlineAllocator<8>>> With;
	With.SetNum(Num());
	ParallelFor(TEXT("SomaSkinRuns"), Num(), 8, [this, &With, &Rest, Between, NumVerts, NumInfluences](int32 Run)
	{
		TArray<FWith, TInlineAllocator<8>>& Its = With[Run];
		const auto Takes = [&Its, &Rest, NumInfluences](int32 Vertex)
		{
			for (int32 i = Vertex * NumInfluences; i < (Vertex + 1) * NumInfluences; ++i)
			{
				if (Rest.Weights[i] < SomaSkinRunsLeast)
				{
					continue;
				}
				const int32 Mover = int32(Rest.Movers[i]);
				FWith* Has = Its.FindByPredicate([Mover](const FWith& Each) { return Each.Mover == Mover; });
				if (!Has)
				{
					Has = &Its.Add_GetRef({ Mover, FBox3f(ForceInit) });
				}
				Has->Box += Rest.At[Vertex];
			}
		};
		for (const int32 Place : Of(Run))
		{
			if (Place < NumVerts)
			{
				Takes(Place);
				continue;
			}
			const FIntVector& Corners = Between[Place - NumVerts];
			Takes(Corners.X);
			Takes(Corners.Y);
			Takes(Corners.Z);
		}
	});
	TBitArray<> Known;
	PartStarts.Reserve(Num() + 1);
	PartStarts.Add(0);
	for (const TArray<FWith, TInlineAllocator<8>>& Its : With)
	{
		for (const FWith& Each : Its)
		{
			Parts.Add({ Each.Box.GetCenter(), Each.Mover, Each.Box.GetExtent(), 0.f });
			Known.PadToNum(Each.Mover + 1, false);
			if (!Known[Each.Mover])
			{
				Known[Each.Mover] = true;
				Movers.Add(Each.Mover);
				MostMover = FMath::Max(MostMover, Each.Mover);
			}
		}
		PartStarts.Add(Parts.Num());
	}
}

void FSomaSkinRuns::Where(TConstArrayView<FMatrix44f> Moves, const FMatrix44f& To, TArray<FBox3f>& Out) const
{
	Out.Reset();
	if (Parts.Num() == 0 || Moves.Num() <= MostMover)
	{
		return;
	}
	TArray<FMatrix44f, TInlineAllocator<64>> Takes;
	Takes.SetNumUninitialized(MostMover + 1);
	for (const int32 Mover : Movers)
	{
		Takes[Mover] = Moves[Mover] * To;
	}
	Out.SetNumUninitialized(Num());
	for (int32 Run = 0; Run < Num(); ++Run)
	{
		VectorRegister4Float Least = VectorSetFloat1(UE_MAX_FLT), Most = VectorSetFloat1(-UE_MAX_FLT);
		for (int32 p = PartStarts[Run]; p < PartStarts[Run + 1]; ++p)
		{
			// (a box that is turned: its middle goes where the middle goes, and it reaches along each axis as far as its three sides do together)
			const FPart& Part = Parts[p];
			const FMatrix44f& By = Takes[Part.Mover];
			const VectorRegister4Float X = VectorLoadAligned(By.M[0]), Y = VectorLoadAligned(By.M[1]), Z = VectorLoadAligned(By.M[2]);
			const VectorRegister4Float Middle = VectorMultiplyAdd(VectorSetFloat1(Part.Middle.X), X,
				VectorMultiplyAdd(VectorSetFloat1(Part.Middle.Y), Y, VectorMultiplyAdd(VectorSetFloat1(Part.Middle.Z), Z, VectorLoadAligned(By.M[3]))));
			const VectorRegister4Float Half = VectorMultiplyAdd(VectorSetFloat1(Part.Half.X), VectorAbs(X),
				VectorMultiplyAdd(VectorSetFloat1(Part.Half.Y), VectorAbs(Y), VectorMultiply(VectorSetFloat1(Part.Half.Z), VectorAbs(Z))));
			Least = VectorMin(Least, VectorSubtract(Middle, Half));
			Most = VectorMax(Most, VectorAdd(Middle, Half));
		}
		FBox3f& Box = Out[Run];
		VectorStoreFloat3(Least, &Box.Min);
		VectorStoreFloat3(Most, &Box.Max);
		// (one whose vertices all go with nothing is nowhere)
		Box.IsValid = PartStarts[Run + 1] > PartStarts[Run] ? 1 : 0;
	}
}
