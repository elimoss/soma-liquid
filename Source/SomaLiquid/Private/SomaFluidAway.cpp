#include "SomaFluidAway.h"

#include "Async/ParallelFor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"

/** So far round what a player sees none of it is away that does not lie still (cm); to go, it has to be twice as far off. */
static constexpr double SomaFluidAwaySees = 150.0;
/** Nor is any so near to somebody, or to where they will be in a fifth of a second; to go, half as far again. */
static constexpr double SomaFluidAwayNear = 50.0;
/** And from so near other liquid, and a thing that moves, stir it. */
static constexpr double SomaFluidAwayStirs = 10.0;
/** The cells that it is looked through by (cm): what lies in two that touch is one piece. And the cubes by which it is found in which of the pieces' boxes a place lies. */
static constexpr float SomaFluidAwayCell = 50.f;
static constexpr float SomaFluidAwayWide = 100.f;
/** For so many looks in a row (Goes: a second of them) a piece that does not lie still has to have been one that may go; and for so many more after something has stirred it. */
static constexpr int32 SomaFluidAwayLooks = 4;
static constexpr int32 SomaFluidAwayWaits = 12;
/** So many pieces go in one look at the most, the largest first: of what nobody sees, and of what lies still (each of those is a skin of its own to be made). */
static constexpr int32 SomaFluidAwayAtOnce = 8;
static constexpr int32 SomaFluidStillAtOnce = 6;
/** So many pieces are drawn as they lie at the most; and still pieces of fewer particles than this go together, up to so many, if they lie in the same cube of so many cm. */
static constexpr int32 SomaFluidStillPieces = 48;
static constexpr int32 SomaFluidStillFew = 400;
static constexpr float SomaFluidStillTogether = 500.f;
/** On the whole no faster than this (cm/s), it is quiet enough to go while nobody sees it: a pool at rest stirs by about one, and thick liquid creeps down a wall by two or three. */
static constexpr float SomaFluidAwayQuiet = 5.f;
/**
 * It lies still if in so long (s) its outline has gone nowhere faster than this (cm/s), and none of it has flowed faster than that. (A pixel or so a second, from three metres away. Pools at
 * rest, of water in particles of 6 mm to 2 cm: their outlines go 0.03 to 0.13, and inside they turn over by up to 0.6. A splash of water on a floor is under both after six seconds, honey
 * after seven, glue after eight, oil after twelve; a drop that runs down a wall is over the first for as long as it is seen to run.)
 */
static constexpr double SomaFluidStillFor = 2.0;
static constexpr float SomaFluidStillOutline = 0.3f;
static constexpr float SomaFluidStillFlows = 1.f;
/** How often it is looked for things that can move, round what is drawn as it lies (s), and how far round (cm). */
static constexpr double SomaFluidMoversEvery = 0.25;
static constexpr double SomaFluidMoversRound = 400.0;

static FIntVector SomaFluidInCube(const FVector3f& At, float Wide)
{
	return FIntVector(FMath::FloorToInt32(At.X / Wide), FMath::FloorToInt32(At.Y / Wide), FMath::FloorToInt32(At.Z / Wide));
}

static FIntVector SomaFluidAwayCellOf(const FVector3f& At)
{
	return SomaFluidInCube(At, SomaFluidAwayCell);
}

/** Whether something stands as it stood: to a millimetre, and a third of a degree. */
static bool SomaFluidAsItStood(const FTransform& Was, const FTransform& Is)
{
	return Was.GetLocation().Equals(Is.GetLocation(), 0.1) && Was.GetRotation().Equals(Is.GetRotation(), 3.e-3) && Was.GetScale3D().Equals(Is.GetScale3D(), 1.e-3);
}

namespace
{
	/** How much of a liquid there is at the corners of a grid, then and now: an open table by the corner. */
	struct FSomaFluidCorners
	{
		struct FCorner
		{
			uint64 Key = 0;
			FIntVector At = FIntVector::ZeroValue;
			float Was = 0.f;
			float Is = 0.f;
		};
		TArray<FCorner> Table;
		int32 Used = 0;

		explicit FSomaFluidCorners(int32 Expects)
		{
			Table.SetNum(int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Expects, 256)))));
		}
		static uint64 KeyOf(const FIntVector& At, uint8 Kind)
		{
			// (nineteen bits each way are some kilometres; and one, so that none is nothing)
			return (uint64(uint32(At.X) & 0x7FFFFu) | (uint64(uint32(At.Y) & 0x7FFFFu) << 19) | (uint64(uint32(At.Z) & 0x3FFFFu) << 38) | (uint64(Kind & 0x7Fu) << 56)) | (1ull << 63);
		}
		int32 PlaceOf(uint64 Key) const
		{
			const uint32 Mask = uint32(Table.Num() - 1);
			uint32 Place = uint32((Key * 0x9E3779B97F4A7C15ull) >> 32) & Mask;
			while (Table[Place].Key != 0 && Table[Place].Key != Key)
			{
				Place = (Place + 1) & Mask;
			}
			return int32(Place);
		}
		const FCorner* Find(const FIntVector& At, uint8 Kind) const
		{
			const FCorner& Its = Table[PlaceOf(KeyOf(At, Kind))];
			return Its.Key != 0 ? &Its : nullptr;
		}
		FCorner& FindOrAdd(const FIntVector& At, uint8 Kind)
		{
			const uint64 Key = KeyOf(At, Kind);
			int32 Place = PlaceOf(Key);
			if (Table[Place].Key == 0)
			{
				if (10 * (Used + 1) > 7 * Table.Num())
				{
					const TArray<FCorner> Had = MoveTemp(Table);
					Table.Reset();
					Table.SetNum(2 * Had.Num());
					for (const FCorner& Each : Had)
					{
						if (Each.Key != 0)
						{
							Table[PlaceOf(Each.Key)] = Each;
						}
					}
					Place = PlaceOf(Key);
				}
				++Used;
				Table[Place].Key = Key;
				Table[Place].At = At;
			}
			return Table[Place];
		}
	};
}

TMap<FIntVector, FSomaFluidWent> SomaFluidWentOf(const TArray<FVector3f>& Was, const TArray<FVector3f>& Is, const TArray<uint8>& Kind, float Spacing, float Seconds, float Cell)
{
	TMap<FIntVector, FSomaFluidWent> Went;
	const int32 Count = FMath::Min3(Was.Num(), Is.Num(), Kind.Num());
	if (Count == 0 || Seconds <= 1.e-3f)
	{
		return Went;
	}
	const float Wide = 4.f * Spacing;
	FSomaFluidCorners Corners(Count);
	const auto Lays = [&Corners, Wide](const FVector3f& At, uint8 Of, float FSomaFluidCorners::FCorner::* When)
	{
		const FVector3f In = At / Wide;
		const FIntVector First = SomaFluidInCube(At, Wide);
		const FVector3f Past = In - FVector3f(float(First.X), float(First.Y), float(First.Z));
		for (int32 n = 0; n < 8; ++n)
		{
			const FIntVector By(n & 1, (n >> 1) & 1, n >> 2);
			Corners.FindOrAdd(First + By, Of).*When += (By.X ? Past.X : 1.f - Past.X) * (By.Y ? Past.Y : 1.f - Past.Y) * (By.Z ? Past.Z : 1.f - Past.Z);
		}
	};
	for (int32 i = 0; i < Count; ++i)
	{
		Lays(Was[i], Kind[i], &FSomaFluidCorners::FCorner::Was);
		Lays(Is[i], Kind[i], &FSomaFluidCorners::FCorner::Is);
	}
	for (const FSomaFluidCorners::FCorner& Each : Corners.Table)
	{
		// (what comes to next to nothing even against a single particle is not gone into: nearly all of what lies still)
		const float Speed = FMath::Abs(Each.Is - Each.Was) * Wide / Seconds;
		if (Each.Key == 0 || Speed < 0.02f * FMath::Max(FMath::Max(Each.Was, Each.Is), 1.f))
		{
			continue;
		}
		const uint8 Of = uint8((Each.Key >> 56) & 0x7Fu);
		float Most = 1.f;
		for (int32 n = 0; n < 27; ++n)
		{
			if (const FSomaFluidCorners::FCorner* Next = Corners.Find(Each.At + FIntVector(n % 3 - 1, (n / 3) % 3 - 1, n / 9 - 1), Of))
			{
				Most = FMath::Max3(Most, Next->Was, Next->Is);
			}
		}
		FSomaFluidWent& Its = Went.FindOrAdd(SomaFluidInCube(FVector3f(float(Each.At.X), float(Each.At.Y), float(Each.At.Z)) * Wide, Cell));
		Its.Outline = FMath::Max(Its.Outline, Speed / Most);
	}
	// And how it flowed: on the whole, in cubes of ten particles' widths, for each particle by itself wanders about in the thinnest liquid at rest.
	struct FFlow
	{
		FVector3f Goes = FVector3f::ZeroVector;
		FVector3f At = FVector3f::ZeroVector;
		int32 Num = 0;
	};
	TMap<FIntVector, FFlow> Flows;
	for (int32 i = 0; i < Count; ++i)
	{
		FFlow& Its = Flows.FindOrAdd(SomaFluidInCube(Is[i], 10.f * Spacing));
		Its.Goes += Is[i] - Was[i];
		Its.At += Is[i];
		++Its.Num;
	}
	for (const TPair<FIntVector, FFlow>& Each : Flows)
	{
		const float Over = 1.f / float(Each.Value.Num);
		FSomaFluidWent& Its = Went.FindOrAdd(SomaFluidInCube(Each.Value.At * Over, Cell));
		Its.Flows = FMath::Max(Its.Flows, Each.Value.Goes.Size() * Over / Seconds);
	}
	return Went;
}

bool FSomaFluidAbout::IsSeen(const FBox& Box, double Round) const
{
	const FVector Middle = Box.GetCenter(), Half = Box.GetExtent();
	// (a picture is what lies on the inner side of all of its planes, the camera's own among them: whatever is farther than Round beyond one of them is farther than that from anything in it)
	const auto Beyond = [&Middle, &Half, Round](const FPlane& Each)
	{
		return Each.PlaneDot(Middle) - FMath::Abs(Each.X) * Half.X - FMath::Abs(Each.Y) * Half.Y - FMath::Abs(Each.Z) * Half.Z > Round;
	};
	const bool bInView = !bNobodySees && (Views.Num() == 0 || Views.ContainsByPredicate([&Beyond](const FConvexVolume& Each) { return !Each.Planes.ContainsByPredicate(Beyond); }));
	return bInView && (!MaySee || MaySee(Box.ExpandBy(Round)));
}

/** Whether any of what lies in some boxes, all of them in one round them, is so near to one of others. */
static bool SomaFluidIsBy(const FBox& All, TConstArrayView<FBox> Cells, TConstArrayView<FBox> Any, double Round)
{
	return Any.ContainsByPredicate([&All, Cells, Round](const FBox& Each)
	{
		const FBox Wide = Each.ExpandBy(Round);
		return Wide.Intersect(All) && Cells.ContainsByPredicate([&Wide](const FBox& Cell) { return Wide.Intersect(Cell); });
	});
}

bool FSomaFluidAway::FPiece::IsBy(TConstArrayView<FBox> Any, double Round) const
{
	return SomaFluidIsBy(Box, Cells, Any, Round);
}

void FSomaFluidAway::FPiece::FindsBeside(const FSomaFluidAbout& About, TMap<uint64, FSomaFluidBeside>& Out) const
{
	About.Stands(Box.ExpandBy(SomaFluidAwayStirs), Out);
	// (what lies about in a few drops has a wide box round it with much in it that none of them is near)
	for (auto It = Out.CreateIterator(); It; ++It)
	{
		if (!IsBy(MakeArrayView(&It.Value().Box, 1), SomaFluidAwayStirs))
		{
			It.RemoveCurrent();
		}
	}
}

bool FSomaFluidAway::FPiece::HasMoved() const
{
	return Movers.ContainsByPredicate([](const FSomaFluidBeside& Each)
	{
		const USceneComponent* Its = Each.Moves.Get();
		return Its && !SomaFluidAsItStood(Each.MovesAt, Its->GetComponentTransform());
	});
}

bool FSomaFluidAway::FPiece::HasCome(const FSomaFluidAbout& About) const
{
	if (About.IsUnder && Cells.ContainsByPredicate([&About](const FBox& Cell) { return About.IsUnder(FVector(Cell.GetCenter().X, Cell.GetCenter().Y, Cell.Min.Z)); }))
	{
		return true;
	}
	TMap<uint64, FSomaFluidBeside> Now;
	FindsBeside(About, Now);
	bool bNew = false;
	int32 Still = 0;
	for (const TPair<uint64, FSomaFluidBeside>& Each : Now)
	{
		const FTransform* Was = Beside.Find(Each.Key);
		if (Was && !SomaFluidAsItStood(*Was, Each.Value.At))
		{
			return true;
		}
		bNew |= !Was;
		Still += Was ? 1 : 0;
	}
	// (Something that stood there is gone without having moved. Where that is seen, the liquid falls. Else, as a rule, its part of the level has been taken out of the game, and the floor
	// with it: the liquid waits for somebody to come, when all of that is there again; back now, it would fall out of the world.)
	const bool bGone = Still < Beside.Num();
	return bGone ? bStill && About.IsSeen(Box, 0.0) : bNew;
}

int32 FSomaFluidAway::NumStill() const
{
	int32 Still = 0;
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		Still += Each->bStill ? Each->Keeps.Num() : 0;
	}
	return Still;
}

void FSomaFluidAway::MeetsLiquid(const FSomaFluidSolver& Live, float Ahead, const FVector& Origin, TArray<uint8>& Meets)
{
	const int32 Count = Live.Num();
	if (Count == 0)
	{
		return;
	}
	if (bOther)
	{
		Boxes.Reset();
		BoxesIn.Reset();
		BoxesAll = FBox3f(ForceInit);
	}
	for (int32 Piece = 0; bOther && Piece < Pieces.Num(); ++Piece)
	{
		for (const FBox& Cell : Pieces[Piece]->Cells)
		{
			const FBox3f Box = FBox3f(FVector3f(Cell.Min - Origin), FVector3f(Cell.Max - Origin)).ExpandBy(float(SomaFluidAwayStirs));
			const int32 Its = Boxes.Emplace(Box, Piece);
			const FIntVector First = SomaFluidInCube(Box.Min, SomaFluidAwayWide), Last = SomaFluidInCube(Box.Max, SomaFluidAwayWide);
			for (int32 Z = First.Z; Z <= Last.Z; ++Z)
			{
				for (int32 Y = First.Y; Y <= Last.Y; ++Y)
				{
					for (int32 X = First.X; X <= Last.X; ++X)
					{
						BoxesIn.FindOrAdd(FIntVector(X, Y, Z)).Add(Its);
					}
				}
			}
			BoxesAll += Box;
		}
	}
	bOther = false;
	// (each particle's way until then is looked along every fifteen centimetres; in the air it falls as well)
	constexpr int32 Run = 2048;
	ParallelFor(TEXT("SomaFluidMeets"), FMath::DivideAndRoundUp(Count, Run), 1, [this, &Live, &Meets, Ahead, Count](int32 Nth)
	{
		for (int32 i = Nth * Run; i < FMath::Min((Nth + 1) * Run, Count); ++i)
		{
			const FVector3f Falls = Live.Touches[i].Solid == INDEX_NONE ? Live.Gravity * (0.5f * Ahead * Ahead) : FVector3f::ZeroVector;
			const FVector3f Goes = Live.Going[i] * Ahead;
			const int32 Parts = FMath::Clamp(FMath::CeilToInt32((Goes.Size() + Falls.Size()) / 15.f), 1, 32);
			for (int32 Part = 1; Part <= Parts; ++Part)
			{
				const float By = float(Part) / float(Parts);
				const FVector3f At = Live.At[i] + Goes * By + Falls * (By * By);
				const TArray<int32, TInlineAllocator<4>>* Here = BoxesAll.IsInside(At) ? BoxesIn.Find(SomaFluidInCube(At, SomaFluidAwayWide)) : nullptr;
				for (int32 n = 0; Here && n < Here->Num(); ++n)
				{
					if (const TPair<FBox3f, int32>& Box = Boxes[(*Here)[n]]; Box.Key.IsInside(At))
					{
						Meets[Box.Value] = 1;
					}
				}
			}
		}
	}, Count < 2 * Run ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
}

void FSomaFluidAway::MeetsMovers(const FSomaFluidAbout& About, TArray<uint8>& Meets)
{
	FBox Round(ForceInit);
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		Round += Each->bStill && Each->bSeen ? Each->Box : FBox(ForceInit);
	}
	if (!Round.IsValid || !About.Movable)
	{
		Movers.Reset();
		MoversAt = -1.e9;
		return;
	}
	const auto Comes = [this, &Meets](const FBox& Box, const UPrimitiveComponent* StoodBy)
	{
		for (int32 n = 0; n < Pieces.Num(); ++n)
		{
			const FPiece& Each = *Pieces[n];
			if (Each.bStill && Each.bSeen && Each.IsBy(MakeArrayView(&Box, 1), SomaFluidAwayStirs) && !(StoodBy && Each.Movers.ContainsByPredicate([StoodBy](const FSomaFluidBeside& One) { return One.Moves.Get() == StoodBy; })))
			{
				Meets[n] = 1;
			}
		}
	};
	for (FMover& Each : Movers)
	{
		const UPrimitiveComponent* Its = Each.Is.Get();
		if (!Its)
		{
			continue;
		}
		const FTransform& At = Its->GetComponentTransform();
		const FBox Box = Its->Bounds.GetBox();
		if (SomaFluidAsItStood(Each.At, At) && Box.Min.Equals(Each.Box.Min, 0.1) && Box.Max.Equals(Each.Box.Max, 0.1))
		{
			continue;
		}
		// (as far on as it goes in the next three frames; unless it has been put somewhere else)
		const FVector Goes = Box.GetCenter() - Each.Box.GetCenter();
		Comes(Goes.SizeSquared() < FMath::Square(200.0) ? Box + Box.ShiftBy(3.0 * Goes) : Box, nullptr);
		Each.At = At;
		Each.Box = Box;
	}
	if (About.Now >= MoversAt && About.Now - MoversAt < SomaFluidMoversEvery)
	{
		return;
	}
	MoversAt = About.Now;
	TArray<const UPrimitiveComponent*> Found;
	About.Movable(Round.ExpandBy(SomaFluidMoversRound), Found);
	TMap<const UPrimitiveComponent*, FMover> Had;
	for (const FMover& Each : Movers)
	{
		if (const UPrimitiveComponent* Its = Each.Is.Get())
		{
			Had.Add(Its, Each);
		}
	}
	Movers.Reset(Found.Num());
	for (const UPrimitiveComponent* Its : Found)
	{
		if (const FMover* Was = Had.Find(Its))
		{
			Movers.Add(*Was);
			continue;
		}
		FMover& New = Movers.AddDefaulted_GetRef();
		New.Is = Its;
		New.At = Its->GetComponentTransform();
		New.Box = Its->Bounds.GetBox();
		// (it has come from farther off since, or has only just been made: it is not to lie on what it was not beside before)
		Comes(New.Box, Its);
	}
}

/** Whether what lies there would do the same here: its liquids are what they were, and drawn down as they were. */
static bool SomaFluidSameLiquids(FSomaFluidSolver& There, const FSomaFluidSolver& Here)
{
	static_assert(std::is_trivially_copyable_v<FSomaFluidStuff>);
	if (There.Gravity != Here.Gravity || There.Stuffs.Num() > Here.Stuffs.Num())
	{
		return false;
	}
	if (FMemory::Memcmp(There.Stuffs.GetData(), Here.Stuffs.GetData(), There.Stuffs.Num() * sizeof(FSomaFluidStuff)) == 0)
	{
		return true;
	}
	// (One of them is another now: whether any of that lies there. A number by which some of a liquid was told from the rest may be somebody else's since: USomaFluidComponent::AddApart.)
	for (int32 k = 0; k < There.Stuffs.Num(); ++k)
	{
		if (FMemory::Memcmp(&There.Stuffs[k], &Here.Stuffs[k], sizeof(FSomaFluidStuff)) != 0 && There.Kind.Contains(uint8(k)))
		{
			return false;
		}
	}
	There.Stuffs = Here.Stuffs;
	return true;
}

void FSomaFluidAway::Asks(const FSomaFluidSolver& Live, const FSomaFluidAbout& About, float Ahead, bool bAll)
{
	// (What has come to stand beside them is looked for round one of them at a time, in every fourth frame, and as one comes into view. What stood there and moves is seen at once.)
	++Turn;
	const int32 Looks = Pieces.Num() > 0 && Turn % 4 == 0 ? int32((Turn / 4) % uint32(Pieces.Num())) : INDEX_NONE;
	TArray<uint8> Meets, IsNew;
	Meets.Init(0, Pieces.Num());
	IsNew.Init(0, Pieces.Num());
	for (int32 n = 0; n < Pieces.Num(); ++n)
	{
		FPiece& Each = *Pieces[n];
		const bool bSeen = !About.bUnseenGoes || About.IsSeen(Each.Box, SomaFluidAwaySees);
		IsNew[n] = bSeen && !Each.bSeen ? 1 : 0;
		Each.bSeen = bSeen;
	}
	if (!bAll && Pieces.Num() > 0)
	{
		MeetsLiquid(Live, Ahead, About.Origin, Meets);
		MeetsMovers(About, Meets);
	}
	for (int32 n = 0; n < Pieces.Num(); ++n)
	{
		FPiece& Each = *Pieces[n];
		const EWhy Why = bAll || !SomaFluidSameLiquids(Each.Keeps, Live) ? EWhy::Told
			: Each.bSeen && !(Each.bStill && !Each.bThinned && About.bStillGoes) ? EWhy::Seen
			: Each.IsBy(About.Near, SomaFluidAwayNear) ? EWhy::Near
			: Meets[n] || Each.IsBy(About.PutIn, 2.0 * SomaFluidAwayStirs) || Each.HasMoved() || ((n == Looks || IsNew[n]) && Each.HasCome(About)) ? EWhy::Stirred
			: EWhy::Num;
		if (Why != EWhy::Num)
		{
			Each.bComes = true;
			Each.Why = Why;
			++Came[int32(Why)];
		}
	}
}

void FSomaFluidAway::Coming(TArray<FBox3f>& Out, float Dt) const
{
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		if (Each->bComes)
		{
			TMap<FIntVector, FBox3f> Cells;
			for (const FVector3f& At : Each->Keeps.At)
			{
				Cells.FindOrAdd(SomaFluidAwayCellOf(At), FBox3f(ForceInit)) += At;
			}
			for (const TPair<FIntVector, FBox3f>& Cell : Cells)
			{
				Out.Add(Cell.Value.ExpandBy(Each->Fastest * Dt));
			}
		}
	}
}

void FSomaFluidAway::Coming(TArray<TPair<FVector3f, FVector3f>>& Out, float Dt) const
{
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		const FSomaFluidSolver& In = Each->Keeps;
		for (int32 i = 0; Each->bComes && i < In.Num(); ++i)
		{
			Out.Emplace(In.At[i], In.At[i] + In.Going[i] * Dt);
		}
	}
}

bool FSomaFluidAway::Comes(FSomaFluidSolver& To, const FSomaFluidAbout& About)
{
	bool bAny = false;
	TArray<int32> All;
	for (int32 n = Pieces.Num() - 1; n >= 0; --n)
	{
		FPiece& Each = *Pieces[n];
		if (!Each.bComes)
		{
			continue;
		}
		bAny = bOther = true;
		FSomaFluidSolver& In = Each.Keeps;
		const float For = Each.For(About.Now);
		All.Reset(In.Num());
		for (int32 i = 0; i < In.Num(); ++i)
		{
			All.Add(i);
			// (It has been out, and has lain there, for all that time. What is still in its pipe is not out yet.)
			In.Age[i] += In.Age[i] > 0.f ? For : 0.f;
			In.Lain[i] += In.Lain[i] > 0.f ? For : 0.f;
			// (how it goes is to be watched from now on; and what moves beside it goes on moving, as a rule, and a drip goes on dripping: it would go and come in turn)
			FCalm& Calm = Calms.FindOrAdd(SomaFluidAwayCellOf(In.At[i]));
			Calm.Since = About.Clock;
			Calm.bCreeps = false;
			Calm.Back = About.Now;
			Calm.Looks = Each.Why == EWhy::Stirred ? -SomaFluidAwayWaits : FMath::Min(Calm.Looks, 0);
		}
		In.Gives(All, To, FVector3f::ZeroVector);
		Pieces.RemoveAtSwap(n);
		NumAway -= All.Num();
	}
	return bAny;
}

bool FSomaFluidAway::Goes(FSomaFluidSolver& From, const FSomaFluidAbout& About, TFunctionRef<bool(int32 Particle)> Stays)
{
	LookedAt = About.Now;
	// How it went up to the last look, where that has been found out since.
	TMap<FIntVector, FSomaFluidWent> WentIn;
	const bool bKnown = Finds.IsValid();
	if (bKnown)
	{
		WentIn = MoveTemp(Finds.GetResult());
		Finds = {};
	}
	struct FCell
	{
		FIntVector Key = FIntVector::ZeroValue;
		FBox3f Box = FBox3f(ForceInit);
		int32 Num = 0;
		float Speeds = 0.f;
		float Fastest = 0.f;
		float Youngest = 1.e9f;
		bool bPours = false;
		bool bStays = false;
		bool bDries = false;
	};
	TArray<FCell> Cells;
	TMap<FIntVector, int32> CellAt;
	const int32 Count = From.Num();
	CellOf.SetNumUninitialized(Count, EAllowShrinking::No);
	for (int32 i = 0, Last = INDEX_NONE; i < Count; ++i)
	{
		// (as a rule it lies in the cell of the one before it)
		const FIntVector Key = SomaFluidAwayCellOf(From.At[i]);
		if (Last == INDEX_NONE || Cells[Last].Key != Key)
		{
			int32& Its = CellAt.FindOrAdd(Key, INDEX_NONE);
			if (Its == INDEX_NONE)
			{
				Its = Cells.AddDefaulted();
				Cells[Its].Key = Key;
			}
			Last = Its;
		}
		FCell& Cell = Cells[Last];
		const float Speed = From.Going[i].Size();
		CellOf[i] = Last;
		++Cell.Num;
		Cell.Box += From.At[i];
		Cell.Speeds += Speed;
		Cell.Fastest = FMath::Max(Cell.Fastest, Speed);
		Cell.Youngest = FMath::Min(Cell.Youngest, From.Age[i]);
		Cell.bPours |= From.InPipe(i);
		Cell.bDries |= From.Dries[i] != 0.f || (About.DriesIn > 0.f && From.Age[i] > About.DriesIn);
		Cell.bStays = Cell.bStays || Stays(i);
	}

	// The pieces, of cells that touch: what each comes to on the whole, how it went, and what is remembered of its cells.
	struct FWhole : FCell
	{
		FBox World = FBox(ForceInit);
		TArray<FBox> Boxes;
		FSomaFluidWent Went;
		double Since = -1.e9;
		double Back = -1.e9;
		int32 Looks = MAX_int32;
		int32 NumThen = 0;
		int32 MostIn = 0;
		int32 New = 0;
		EAwake Why = EAwake::Num;
		bool bStill = false;
		bool bCreeps = false;
		/** Which of those that go now it goes with (none: it stays). */
		int32 GoesWith = INDEX_NONE;
	};
	TArray<FWhole> Wholes;
	TArray<int32> PieceOf, Within;
	PieceOf.Init(INDEX_NONE, Cells.Num());
	for (int32 First = 0; First < Cells.Num(); ++First)
	{
		if (PieceOf[First] != INDEX_NONE)
		{
			continue;
		}
		const int32 Piece = Wholes.AddDefaulted();
		FWhole& Whole = Wholes[Piece];
		PieceOf[First] = Piece;
		Within.Reset();
		Within.Add(First);
		for (int32 n = 0; n < Within.Num(); ++n)
		{
			const FCell& Cell = Cells[Within[n]];
			const FBox World(FVector(Cell.Box.Min) + About.Origin, FVector(Cell.Box.Max) + About.Origin);
			Whole.Boxes.Add(World);
			Whole.World += World;
			Whole.Num += Cell.Num;
			Whole.Speeds += Cell.Speeds;
			Whole.Fastest = FMath::Max(Whole.Fastest, Cell.Fastest);
			Whole.Youngest = FMath::Min(Whole.Youngest, Cell.Youngest);
			Whole.bPours |= Cell.bPours;
			Whole.bStays |= Cell.bStays;
			Whole.bDries |= Cell.bDries;
			if (const FCalm* Was = Calms.Find(Cell.Key))
			{
				Whole.Since = FMath::Max(Whole.Since, Was->Since);
				Whole.Back = FMath::Max(Whole.Back, Was->Back);
				Whole.bCreeps |= Was->bCreeps;
				Whole.Looks = FMath::Min(Whole.Looks, Was->Looks);
				Whole.NumThen = Cell.Num > Whole.MostIn ? Was->Num : Whole.NumThen;
				Whole.MostIn = FMath::Max(Whole.MostIn, Cell.Num);
			}
			else
			{
				Whole.New += Cell.Num;
			}
			for (int32 Beside = 0; Beside < 27; ++Beside)
			{
				const FIntVector Key = Cell.Key + FIntVector(Beside % 3 - 1, (Beside / 3) % 3 - 1, Beside / 9 - 1);
				const int32* Next = CellAt.Find(Key);
				if (Next && PieceOf[*Next] == INDEX_NONE)
				{
					PieceOf[*Next] = Piece;
					Within.Add(*Next);
				}
				// (its outline is told at the corners of a grid, which may lie just beyond the cells that it lies in itself)
				if (const FSomaFluidWent* Its = bKnown ? WentIn.Find(Key) : nullptr)
				{
					Whole.Went.Outline = FMath::Max(Whole.Went.Outline, Its->Outline);
					Whole.Went.Flows = FMath::Max(Whole.Went.Flows, Its->Flows);
				}
			}
		}
		// (only of what was there all that time, and had been left alone, is it known how it goes by itself)
		if (bKnown && Whole.Since <= WentFrom && Whole.Youngest > float(About.Clock - WentFrom) - 0.05f)
		{
			Whole.bCreeps = Whole.Went.Outline >= SomaFluidStillOutline || Whole.Went.Flows >= SomaFluidStillFlows;
			Whole.bStill = About.bStillGoes && !Whole.bCreeps && !Whole.bPours && !Whole.bDries;
		}
		Whole.Why = SomaFluidIsBy(Whole.World, Whole.Boxes, About.Near, 1.5 * SomaFluidAwayNear) ? EAwake::Near
			: Whole.bStays ? EAwake::Touched
			: Whole.bStill ? EAwake::Num
			: !About.bUnseenGoes || About.IsSeen(Whole.World, 2.0 * SomaFluidAwaySees) ? EAwake::Seen
			: !Whole.bPours && Whole.Speeds > SomaFluidAwayQuiet * float(Whole.Num) ? EAwake::Moves
			: EAwake::Num;
		Whole.Since = Whole.Why == EAwake::Near || Whole.Why == EAwake::Touched ? About.Clock : Whole.Since;
	}

	// What lies still goes. So does what nobody sees, once it has been fit to for long enough, if there has come to be neither more nor less of it, but for a fiftieth. (But for what
	// may turn out to lie still: that waits until it is known. It is not worked out any more when it is seen again, and the other is.)
	TArray<int32> Goers, Still;
	for (int32 Piece = 0; Piece < Wholes.Num(); ++Piece)
	{
		FWhole& Whole = Wholes[Piece];
		// (a tenth of it lies where none was a look ago: it is another by now)
		Whole.Looks = Whole.New * 10 > Whole.Num ? FMath::Min(Whole.Looks, 0) : Whole.Looks;
		if (Whole.Why != EAwake::Num)
		{
			// (what has been stirred waits all the same)
			Whole.Looks = Whole.Looks < 0 ? Whole.Looks + 1 : 0;
			continue;
		}
		if (Whole.Looks > 0 && FMath::Abs(Whole.Num - Whole.NumThen) > 3 + Whole.NumThen / 50)
		{
			Whole.Looks = 0;
		}
		if (Whole.Looks <= 0)
		{
			Whole.NumThen = Whole.Num;
		}
		if (Whole.bStill && Whole.Looks >= 0)
		{
			Still.Add(Piece);
		}
		else if (!Whole.bStill && Whole.Looks >= SomaFluidAwayLooks && (!About.bStillGoes || Whole.bCreeps || Whole.bPours || Whole.bDries))
		{
			Goers.Add(Piece);
		}
		else
		{
			++Whole.Looks;
		}
	}
	const auto Larger = [&Wholes](int32 A, int32 B) { return Wholes[A].Num > Wholes[B].Num; };
	Goers.Sort(Larger);
	Goers.SetNum(FMath::Min(Goers.Num(), SomaFluidAwayAtOnce));
	int32 Sets = 0;
	for (const int32 Piece : Goers)
	{
		Wholes[Piece].GoesWith = Sets++;
	}
	int32 SkinsLeft = SomaFluidStillPieces, SetsLeft = SomaFluidStillAtOnce;
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		SkinsLeft -= Each->bStill ? 1 : 0;
	}
	struct FSet
	{
		int32 Nth = INDEX_NONE;
		int32 Num = 0;
	};
	TMap<FIntVector, FSet> Few;
	Still.Sort(Larger);
	for (const int32 Piece : Still)
	{
		FWhole& Whole = Wholes[Piece];
		FSet Alone;
		FSet& Set = Whole.Num < SomaFluidStillFew ? Few.FindOrAdd(SomaFluidInCube(FVector3f(Whole.World.GetCenter() - About.Origin), SomaFluidStillTogether)) : Alone;
		if (Set.Nth == INDEX_NONE || Set.Num + Whole.Num > SomaFluidStillFew)
		{
			if (SetsLeft == 0 || SkinsLeft <= 0)
			{
				++Whole.Looks;
				continue;
			}
			--SetsLeft;
			--SkinsLeft;
			Set = { Sets++, 0 };
		}
		Set.Num += Whole.Num;
		Whole.GoesWith = Set.Nth;
	}
	Calms.Reset();
	for (int32 c = 0; c < Cells.Num(); ++c)
	{
		if (const FWhole& Whole = Wholes[PieceOf[c]]; Whole.GoesWith == INDEX_NONE)
		{
			Calms.Add(Cells[c].Key, { Whole.Since, Whole.Looks, Whole.NumThen, Whole.bCreeps, Whole.Back });
		}
	}
	FMemory::Memzero(AwakeFor);
	for (const FWhole& Whole : Wholes)
	{
		if (Whole.GoesWith == INDEX_NONE)
		{
			AwakeFor[int32(Whole.Why == EAwake::Num ? EAwake::Waits : Whole.Why)] += Whole.Num;
		}
	}

	bool bAnyStill = false;
	TArray<int32> Which;
	TMap<uint64, FSomaFluidBeside> Stands;
	for (int32 Set = 0; Set < Sets; ++Set)
	{
		TUniquePtr<FPiece> Its = MakeUnique<FPiece>();
		for (const FWhole& Whole : Wholes)
		{
			if (Whole.GoesWith == Set)
			{
				Its->Box += Whole.World;
				Its->Cells.Append(Whole.Boxes);
				Its->Fastest = FMath::Max(Its->Fastest, Whole.Fastest);
				Its->bStill = Whole.bStill;
			}
		}
		Which.Reset();
		for (int32 i = 0; i < CellOf.Num(); ++i)
		{
			if (Wholes[PieceOf[CellOf[i]]].GoesWith != Set)
			{
				continue;
			}
			Which.Add(i);
			++(From.Touches[i].Solid != INDEX_NONE ? Its->OnThings : Its->InAir);
			if (From.InPipe(i))
			{
				Its->Mouths.Add(FVector(From.At[i] - From.Going[i] * From.Age[i]) + About.Origin);
			}
		}
		Its->Since = About.Now;
		Its->Number = ++NumbersGiven;
		Its->bSeen = !About.bUnseenGoes || About.IsSeen(Its->Box, SomaFluidAwaySees);
		bAnyStill |= Its->bStill;
		Its->FindsBeside(About, Stands);
		for (const TPair<uint64, FSomaFluidBeside>& Each : Stands)
		{
			Its->Beside.Add(Each.Key, Each.Value.At);
			if (Each.Value.Moves.IsValid())
			{
				Its->Movers.Add(Each.Value);
			}
		}
		Its->Keeps.AsIn(From);
		From.Gives(Which, Its->Keeps, FVector3f::ZeroVector, false);
		// (the last take the places of those that went, here as there)
		for (int32 n = Which.Num() - 1; n >= 0; --n)
		{
			CellOf.RemoveAtSwap(Which[n], EAllowShrinking::No);
		}
		NumAway += Which.Num();
		Pieces.Add(MoveTemp(Its));
		bOther = true;
		++Went;
	}

	// How it goes from here on, for the next time; and how it has gone since the last time is found out beside the game, which goes on meanwhile.
	const double Gone = About.Clock - Marked;
	if (!About.bStillGoes)
	{
		Marked = -1.0;
	}
	else if (Marked < 0.0 || Gone < 0.0 || Gone >= SomaFluidStillFor)
	{
		if (Marked >= 0.0 && Gone > 0.0 && Gone < 1.5 * SomaFluidStillFor && From.Num() > 0 && From.MarkedAt.Num() == From.Num())
		{
			WentFrom = Marked;
			Finds = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Was = MoveTemp(From.MarkedAt), Is = From.At, Kind = From.Kind, Spacing = From.Spacing, Seconds = float(Gone)]()
			{
				return SomaFluidWentOf(Was, Is, Kind, Spacing, Seconds, SomaFluidAwayCell);
			});
		}
		From.Marks();
		Marked = About.Clock;
	}
	return bAnyStill;
}

bool FSomaFluidAway::HoldsPour(const FVector& Mouth, double Round) const
{
	return Pieces.ContainsByPredicate([&Mouth, Round](const TUniquePtr<FPiece>& Each)
	{
		return Each->Mouths.ContainsByPredicate([&Mouth, Round](const FVector& Its) { return FVector::DistSquared(Its, Mouth) <= Round * Round; });
	});
}

int32 FSomaFluidAway::Loses(int32 Piece, int32 Most, TFunctionRef<bool(const FSomaFluidSolver& In, int32 Particle)> IsToGo)
{
	FSomaFluidSolver& In = Pieces[Piece]->Keeps;
	int32 May = 0, Gone = 0;
	for (int32 i = 0; i < In.Num(); ++i)
	{
		May += IsToGo(In, i) ? 1 : 0;
	}
	int64 Due = 0;
	for (int32 i = In.Num() - 1; i >= 0 && May > 0; --i)
	{
		if (!IsToGo(In, i))
		{
			continue;
		}
		Due += FMath::Min(Most, May);
		if (Due >= May)
		{
			Due -= May;
			In.Remove(i);
			++Gone;
		}
	}
	NumAway -= Gone;
	Pieces[Piece]->bThinned |= Gone > 0;
	if (In.Num() == 0)
	{
		Pieces.RemoveAtSwap(Piece);
		bOther = true;
	}
	return Gone;
}

int32 FSomaFluidAway::TakesOut(FIsToGo IsToGo, double Now, int32 Most, bool bSeenToo)
{
	Pieces.Sort([](const TUniquePtr<FPiece>& A, const TUniquePtr<FPiece>& B) { return A->bSeen != B->bSeen ? A->bSeen : A->Since > B->Since; });
	bOther = true;
	int32 Gone = 0;
	for (int32 n = Pieces.Num() - 1; n >= 0 && Gone < Most && (bSeenToo || !Pieces[n]->bSeen); --n)
	{
		Gone += Loses(n, Most - Gone, [&IsToGo, For = Pieces[n]->For(Now)](const FSomaFluidSolver& In, int32 i) { return IsToGo(In, i, For); });
	}
	return Gone;
}

void FSomaFluidAway::Wakes(TFunctionRef<bool(FSomaFluidSolver& Keeps, float For)> IsToCome, double Now)
{
	TArray<FPiece*> Seen;
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		if (Each->bSeen && !Each->bComes)
		{
			Seen.Add(Each.Get());
		}
	}
	Seen.Sort([](const FPiece& A, const FPiece& B) { return A.Since < B.Since; });
	for (FPiece* Each : Seen)
	{
		if (IsToCome(Each->Keeps, Each->For(Now)))
		{
			Each->bComes = true;
			Each->Why = EWhy::Told;
			++Came[int32(EWhy::Told)];
		}
	}
}

void FSomaFluidAway::Changes(TFunctionRef<bool(FSomaFluidSolver& Keeps)> Does)
{
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		if (Does(Each->Keeps) && !Each->bComes)
		{
			Each->bComes = true;
			Each->Why = EWhy::Told;
			++Came[int32(EWhy::Told)];
		}
	}
}

void FSomaFluidAway::ForEach(TFunctionRef<void(const FSomaFluidSolver& In, int32 Particle)> Does) const
{
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		for (int32 i = 0; i < Each->Keeps.Num(); ++i)
		{
			Does(Each->Keeps, i);
		}
	}
}

void FSomaFluidAway::ForEachPiece(TFunctionRef<void(const FSomaFluidSolver& In, float For, bool bPours)> Does, double Now) const
{
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		Does(Each->Keeps, Each->For(Now), Each->Mouths.Num() > 0);
	}
}

void FSomaFluidAway::ForEachStill(TFunctionRef<void(int32 Number, FSomaFluidSolver& Keeps)> Does)
{
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		if (Each->bStill && !Each->bComes)
		{
			Does(Each->Number, Each->Keeps);
		}
	}
}

float FSomaFluidAway::AwakeSince(const FBox& Box, const FVector& Origin, double Now) const
{
	const FIntVector First = SomaFluidAwayCellOf(FVector3f(Box.Min - Origin)), Last = SomaFluidAwayCellOf(FVector3f(Box.Max - Origin));
	double Back = -1.e9;
	for (int32 Z = First.Z; Z <= Last.Z; ++Z)
	{
		for (int32 Y = First.Y; Y <= Last.Y; ++Y)
		{
			for (int32 X = First.X; X <= Last.X; ++X)
			{
				const FCalm* Its = Calms.Find(FIntVector(X, Y, Z));
				Back = Its ? FMath::Max(Back, Its->Back) : Back;
			}
		}
	}
	return Back > -1.e8 ? float(FMath::Max(Now - Back, 0.0)) : MAX_flt;
}

void FSomaFluidAway::Where(int32& OutOnThings, int32& OutInAir) const
{
	OutOnThings = OutInAir = 0;
	for (const TUniquePtr<FPiece>& Each : Pieces)
	{
		OutOnThings += Each->OnThings;
		OutInAir += Each->InAir;
	}
}
