#include "SomaFluidFooting.h"

#include "Algo/Sort.h"

namespace
{
	/** So much of a block, from one height to another, has set and hangs together. */
	struct FSomaFluidSlab
	{
		int32 X = 0;
		int32 Y = 0;
		float Low = 0.f;
		float High = 0.f;
		bool bTaken = false;
	};

	/** The slabs over one another in a block are found by where that is. */
	uint64 SomaFluidSlabKey(int32 X, int32 Y)
	{
		return (uint64(uint32(X)) << 32) | uint64(uint32(Y));
	}
}

void FSomaFluidFooting::Finds()
{
	Boxes.Reset();
	if (At.Num() == 0 || !(Block > 0.f) || !(Spacing > 0.f))
	{
		return;
	}
	// Every block has a few places in it, about as far apart as the particles are, so that it is known how much of it has any over it, and how high that is on the whole. (Their lattice need not be this one's: a little wider.)
	const int32 Per = FMath::Clamp(FMath::FloorToInt32(Block / (1.2f * Spacing)), 1, 8), Places = Per * Per;
	const float Half = 0.5f * Spacing, Gap = 2.2f * Spacing, OverBlock = 1.f / Block, OverPlace = float(Per) / Block;
	struct FIs
	{
		int32 X;
		int32 Y;
		float Z;
		int32 Place;
	};
	TArray<FIs> All;
	All.Reserve(At.Num());
	for (const FVector3f& Each : At)
	{
		const int32 X = FMath::FloorToInt32(Each.X * OverBlock), Y = FMath::FloorToInt32(Each.Y * OverBlock);
		const int32 I = FMath::Clamp(FMath::FloorToInt32((Each.X - float(X) * Block) * OverPlace), 0, Per - 1), J = FMath::Clamp(FMath::FloorToInt32((Each.Y - float(Y) * Block) * OverPlace), 0, Per - 1);
		All.Add({ X, Y, Each.Z, J * Per + I });
	}
	Algo::Sort(All, [](const FIs& A, const FIs& B) { return A.Y != B.Y ? A.Y < B.Y : A.X != B.X ? A.X < B.X : A.Z < B.Z; });

	TArray<FSomaFluidSlab> Slabs;
	TArray<float, TInlineAllocator<64>> Top;
	for (int32 n = 0; n < All.Num();)
	{
		// (from the lowest up, for as long as the next one is no further off than one that hangs together with it)
		const FIs& First = All[n];
		Top.Init(-MAX_flt, Places);
		int32 Last = n;
		for (; Last < All.Num() && All[Last].X == First.X && All[Last].Y == First.Y && (Last == n || All[Last].Z - All[Last - 1].Z <= Gap); ++Last)
		{
			Top[All[Last].Place] = All[Last].Z;
		}
		n = Last;
		int32 Has = 0;
		float Sum = 0.f;
		for (const float Each : Top)
		{
			Has += Each > -MAX_flt ? 1 : 0;
			Sum += Each > -MAX_flt ? Each : 0.f;
		}
		FSomaFluidSlab Slab;
		Slab.X = First.X;
		Slab.Y = First.Y;
		Slab.Low = First.Z - Half;
		Slab.High = Sum / float(Has) + Half;
		if (float(Has) < Share * float(Places) || Slab.High - Slab.Low < FMath::Max(Thin, 0.01f))
		{
			continue;
		}
		const FBox2f Over(FVector2f(float(Slab.X) * Block, float(Slab.Y) * Block), FVector2f(float(Slab.X + 1) * Block, float(Slab.Y + 1) * Block));
		if (!In.ContainsByPredicate([this, &Slab, &Over](const FBox3f& Each)
			{ return Each.Min.Z < Slab.High - Step && Each.Max.Z > Slab.Low && Each.Min.X < Over.Max.X && Each.Max.X > Over.Min.X && Each.Min.Y < Over.Max.Y && Each.Max.Y > Over.Min.Y; }))
		{
			Slabs.Add(Slab);
		}
	}

	// As few boxes as cover them: from each as far along x as the next ones are as high, and then along y as far as that whole row has its like.
	TMultiMap<uint64, int32> Where;
	Where.Reserve(Slabs.Num());
	for (int32 n = 0; n < Slabs.Num(); ++n)
	{
		Where.Add(SomaFluidSlabKey(Slabs[n].X, Slabs[n].Y), n);
	}
	float Same = FMath::Max(Exact, 0.01f);
	for (int32 Try = 0; Try < 6; ++Try, Same *= 1.8f)
	{
		Boxes.Reset();
		for (FSomaFluidSlab& Each : Slabs)
		{
			Each.bTaken = false;
		}
		TArray<int32, TInlineAllocator<64>> Row, Next;
		for (int32 n = 0; n < Slabs.Num(); ++n)
		{
			const FSomaFluidSlab First = Slabs[n];
			if (First.bTaken)
			{
				continue;
			}
			const auto Like = [&Slabs, &Where, &First, Same, this](int32 X, int32 Y)
			{
				for (auto It = Where.CreateConstKeyIterator(SomaFluidSlabKey(X, Y)); It; ++It)
				{
					const FSomaFluidSlab& Is = Slabs[It.Value()];
					if (!Is.bTaken && FMath::Abs(Is.High - First.High) <= 0.5f * Same && Is.Low < First.High - FMath::Max(Thin, 0.01f) && First.Low < Is.High - FMath::Max(Thin, 0.01f))
					{
						return It.Value();
					}
				}
				return int32(INDEX_NONE);
			};
			Row.Reset();
			Row.Add(n);
			for (int32 To = Like(First.X + 1, First.Y); To != INDEX_NONE; To = Like(First.X + Row.Num(), First.Y))
			{
				Row.Add(To);
			}
			const int32 Long = Row.Num();
			// (no lower than the highest of them reaches down: it isn't to stick out below any)
			float Low = -MAX_flt, High = 0.f;
			int32 Rows = 0;
			for (bool bWhole = true; bWhole; ++Rows)
			{
				for (const int32 Each : Row)
				{
					Slabs[Each].bTaken = true;
					Low = FMath::Max(Low, Slabs[Each].Low);
					High += Slabs[Each].High;
				}
				Next.Reset();
				for (int32 X = 0; X < Long && bWhole; ++X)
				{
					const int32 To = Like(First.X + X, First.Y + Rows + 1);
					bWhole = To != INDEX_NONE;
					Next.Add(To);
				}
				Row = Next;
			}
			High /= float(Long * Rows);
			Boxes.Emplace(FVector3f(float(First.X) * Block, float(First.Y) * Block, FMath::Min(Low, High - 1.f)), FVector3f(float(First.X + Long) * Block, float(First.Y + Rows) * Block, High));
		}
		if (Boxes.Num() <= Most)
		{
			break;
		}
	}
}
