#include "SomaFluidSolver.h"

#include "Async/ParallelFor.h"
#include "Engine/World.h"
#include "SomaLiquidLog.h"
#include "SomaFluidGpu.h"

// The liquid's steps taken on the graphics chip: what of the liquid and of what is solid it is handed, and how what
// comes back is put in its place. The steps themselves are in Shaders/Private/SomaFluidStep.usf.

static FVector4f SomaFluidFour(const FVector3f& V, float W)
{
	return FVector4f(V.X, V.Y, V.Z, W);
}

static FVector3f SomaFluidThree(const FVector4f& V)
{
	return FVector3f(V.X, V.Y, V.Z);
}

/** A number as the bits of another kind: how the chip is handed whole numbers in the fourth place of a vector. */
static float SomaFluidBits(int32 Number)
{
	return BitCast<float>(Number);
}

static int32 SomaFluidNumber(float Bits)
{
	return BitCast<int32>(Bits);
}

/** Which solid is touched and how much that bends there, in one number (OnAs, OnWhich and OnBends in SomaFluidCommon.ush): FSomaFluidTouch::Solid and Bends. */
static int32 SomaFluidOnAs(int32 Solid, uint8 Bends)
{
	return Solid == INDEX_NONE ? INDEX_NONE : int32((uint32(Solid) & 0xFFFFFFu) | uint32(Bends) << 24);
}

static int32 SomaFluidOnWhich(int32 Is)
{
	return Is == INDEX_NONE ? INDEX_NONE : int32(uint32(Is) & 0xFFFFFFu);
}

static uint8 SomaFluidOnBends(int32 Is)
{
	return Is == INDEX_NONE ? 0 : uint8(uint32(Is) >> 24);
}

/**
 * One core more is called for so many particles, or points, on their way to the chip and back. Each is some dozens of numbers that are copied, and a thousand of them take a core some hundredths of a
 * millisecond: with one to every four thousand, sixteen thousand had five cores at work and no more.
 */
static constexpr int32 SomaFluidPerCore = 1024;
static constexpr int32 SomaFluidPointsPerCore = 2048;

/** Copies each of so many. Few of them one core copies by itself: to call another takes about as long. */
template <typename FCopies>
static void SomaFluidCopies(const TCHAR* Name, int32 Num, int32 PerCore, const FCopies& Copies)
{
	ParallelFor(Name, Num, PerCore, Copies, Num < 2048 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
}

/** What is solid, as the chip takes it: clouds' points in the order of their cells, meshes' triangles by their corners. */
static void SomaFluidSolidsForChip(const FSomaFluidSolids& Solids, FSomaFluidGpuSolids& Out)
{
	Out = FSomaFluidGpuSolids();
	int32 NumPoints = 0, NumStarts = 0, NumParts = 0;
	for (int32 c = 0; c < Solids.NumClouds; ++c)
	{
		const FSomaFluidSolids::FCloud& Cloud = Solids.Clouds[c];
		FSomaFluidGpuCloud& Each = Out.Clouds.AddDefaulted_GetRef();
		// (one that has no points sorted is there with a box that nothing is in: the numbers of the others go by it)
		Each.Least = FVector3f(1.f);
		Each.Most = FVector3f(-1.f);
		if (!Cloud.bSorted)
		{
			continue;
		}
		Each.Cell = Cloud.Cell;
		Each.Cells = FIntVector3(Cloud.Speaking.Cells.X, Cloud.Speaking.Cells.Y, Cloud.Speaking.Cells.Z);
		Each.Covers = Cloud.Covers;
		Each.Least = Cloud.Bounds.Min;
		Each.Most = Cloud.Bounds.Max;
		Each.StartFirst = uint32(NumStarts);
		Each.PointFirst = uint32(NumPoints);
		Each.PartFirst = uint32(NumParts);
		// (only those that speak for it are sent)
		NumPoints += Cloud.Speaking.CellPoints.Num();
		NumStarts += Cloud.Speaking.CellStart.Num() + 2 * Cloud.Speaking.CellNear.Num();
		NumParts += Cloud.At.Num();
	}
	Out.CloudStart.SetNumUninitialized(NumStarts);
	Out.CloudAt.SetNumUninitialized(NumPoints);
	Out.CloudFaces.SetNumUninitialized(NumPoints);
	Out.CloudGoing.SetNumUninitialized(NumPoints);
	for (int32 c = 0; c < Solids.NumClouds; ++c)
	{
		const FSomaFluidSolids::FCloud& Cloud = Solids.Clouds[c];
		if (!Cloud.bSorted)
		{
			continue;
		}
		const FSomaFluidSolids::FCloud::FCells& By = Cloud.Speaking;
		const int32 First = int32(Out.Clouds[c].PointFirst);
		FMemory::Memcpy(&Out.CloudStart[Out.Clouds[c].StartFirst], By.CellStart.GetData(), sizeof(int32) * By.CellStart.Num());
		FMemory::Memcpy(&Out.CloudStart[Out.Clouds[c].StartFirst + By.CellStart.Num()], By.CellNear.GetData(), sizeof(uint64) * By.CellNear.Num());
		SomaFluidCopies(TEXT("SomaFluidCloudForChip"), By.CellPoints.Num(), SomaFluidPointsPerCore, [&Out, &Cloud, &By, First](int32 k)
		{
			const int32 p = By.CellPoints[k];
			Out.CloudAt[First + k] = SomaFluidFour(Cloud.At[p], SomaFluidBits(p));
			Out.CloudFaces[First + k] = SomaFluidFour(Cloud.Faces[p], 0.f);
			Out.CloudGoing[First + k] = SomaFluidFour(Cloud.Going[p], 0.f);
		});
	}
	for (const TSharedPtr<const FSomaFluidSolids::FSurface, ESPMode::ThreadSafe>& Mesh : Solids.Surfaces)
	{
		FSomaFluidGpuSurface& Each = Out.Surfaces.AddDefaulted_GetRef();
		Each.Least = FVector3f(1.f);
		Each.Most = FVector3f(-1.f);
		if (!Mesh.IsValid() || !Mesh->bSorted)
		{
			continue;
		}
		Each.Low = Mesh->Low;
		Each.Cell = Mesh->Cell;
		Each.Cells = FIntVector3(Mesh->Cells.X, Mesh->Cells.Y, Mesh->Cells.Z);
		Each.Least = Mesh->Bounds.Min;
		Each.Most = Mesh->Bounds.Max;
		Each.Going = Mesh->Going;
		Each.Turning = Mesh->Turning;
		Each.Middle = Mesh->Middle;
		Each.StartFirst = uint32(Out.SurfaceStart.Num());
		Each.ListFirst = uint32(Out.SurfaceList.Num());
		Each.CornerFirst = uint32(Out.SurfaceCorners.Num());
		Out.SurfaceStart.Append(reinterpret_cast<const uint32*>(Mesh->CellStart.GetData()), Mesh->CellStart.Num());
		Out.SurfaceList.Append(reinterpret_cast<const uint32*>(Mesh->CellTriangles.GetData()), Mesh->CellTriangles.Num());
		Out.SurfaceCorners.Append(Mesh->Corners);
	}
	for (const FSomaFluidSolids::FShape& Shape : Solids.Shapes)
	{
		FSomaFluidGpuShape& Each = Out.Shapes.AddDefaulted_GetRef();
		switch (Shape.Kind)
		{
		case FSomaFluidSolids::FShape::EKind::Ball: Each.Kind = 0; break;
		case FSomaFluidSolids::FShape::EKind::Box: Each.Kind = 1; break;
		case FSomaFluidSolids::FShape::EKind::Rod: Each.Kind = 2; break;
		case FSomaFluidSolids::FShape::EKind::Hull: Each.Kind = 3; break;
		}
		Each.Middle = Shape.Middle;
		Each.Turn = FVector4f(Shape.Turn.X, Shape.Turn.Y, Shape.Turn.Z, Shape.Turn.W);
		Each.Half = Shape.Half;
		Each.Radius = Shape.Radius;
		Each.HalfLength = Shape.HalfLength;
		Each.Going = Shape.Going;
		Each.Turning = Shape.Turning;
		Each.PlaneFirst = uint32(Shape.PlaneFirst);
		Each.PlaneNum = uint32(Shape.PlaneNum);
		Each.Least = Shape.Bounds.Min;
		Each.Most = Shape.Bounds.Max;
	}
	Out.Planes = Solids.Planes;
	Out.ShapesLow = Solids.ShapeCells.Low;
	Out.ShapesPer = Solids.ShapeCells.Per;
	Out.ShapesCells = FIntVector3(Solids.ShapeCells.Cells.X, Solids.ShapeCells.Cells.Y, Solids.ShapeCells.Cells.Z);
	Out.ShapesNear = Solids.ShapeCells.At;
	if (Out.ShapesNear.Num() < 2)
	{
		// (nothing sorted: one cell with nothing in it)
		Out.ShapesCells = FIntVector3(1, 1, 1);
		Out.ShapesNear = { 2, 2 };
	}
	if (Solids.MostPart > 0)
	{
		// (a cloud's by its points' own numbers, not by the order of their cells: what a particle touches is told by those)
		Out.PartsAfter = uint32(NumParts);
		Out.Parts.SetNumZeroed(NumParts);
		for (int32 c = 0; c < Solids.NumClouds; ++c)
		{
			if (const FSomaFluidSolids::FCloud& Cloud = Solids.Clouds[c]; Cloud.bSorted && Cloud.Part.Num() > 0)
			{
				FMemory::Memcpy(&Out.Parts[Out.Clouds[c].PartFirst], Cloud.Part.GetData(), sizeof(int32) * FMath::Min(Cloud.Part.Num(), Cloud.At.Num()));
			}
		}
		for (const TSharedPtr<const FSomaFluidSolids::FSurface, ESPMode::ThreadSafe>& Mesh : Solids.Surfaces)
		{
			Out.Parts.Add(Mesh.IsValid() ? uint32(Mesh->Part) : 0);
		}
		for (const FSomaFluidSolids::FShape& Shape : Solids.Shapes)
		{
			Out.Parts.Add(uint32(Shape.Part));
		}
	}
}

double FSomaFluidSolver::PacksForChip(const FSomaFluidSolids& Solids)
{
	const double Began = FPlatformTime::Seconds();
	if (!ChipSolids.IsValid())
	{
		ChipSolids = MakeShared<FSomaFluidGpuSolids, ESPMode::ThreadSafe>();
	}
	SomaFluidSolidsForChip(Solids, *ChipSolids);
	ChipSolidsMade = Solids.Made;
	return FPlatformTime::Seconds() - Began;
}

bool FSomaFluidSolver::ShapesOnChipAgain()
{
	const bool bDid = SendsToChip(1.f / 60.f, 0, FSomaFluidSolids(), 1) && TakesFromChip();
	bShapedOnChip = false;
	return bDid;
}

bool FSomaFluidSolver::ShapesAtRest(bool bThere, bool bToBeDrawn)
{
	ChipRun.Reset();
	bShapedOnChip = false;
	Carried.Init(FVector3f::ZeroVector, Num());
	if (bThere)
	{
		bOnChip = bShapesOnChip = true;
		bShapesBack = false;
		ChecksChipEvery = 0;
		return SendsToChip(1.f / 60.f, 0, FSomaFluidSolids(), 1);
	}
	Rests();
	Next = At;
	FindNeighbours();
	Shape(bToBeDrawn);
	return true;
}

bool FSomaFluidSolver::SendsToChip(float Dt, int32 Steps, const FSomaFluidSolids& Solids, int32 Of)
{
	check(!ChipRun.IsValid());
	WhyNotOnChip.Reset();
	const int32 Count = Num();
	if (Count == 0 || Dt <= 1.e-6f || (Steps == 0 && !bShapesOnChip))
	{
		return false;
	}
	if (!IsInGameThread())
	{
		WhyNotOnChip = TEXT("its steps are not taken from the game thread");
		return false;
	}
	if (!FSomaFluidGpu::CanRun(&WhyNotOnChip))
	{
		return false;
	}
	const double Began = FPlatformTime::Seconds();
	Rests();
	FSomaFluidGpuFrame Frame;
	Frame.Steps = Steps;
	Frame.OfSteps = Of;
	Frame.Dt = Dt;
	Frame.LastDt = PressedFor;
	Frame.StepWas = StepWas;
	Frame.Spacing = Spacing;
	Frame.RestCrowd = RestCrowd;
	Frame.Rubs = Rubs;
	Frame.TopSpeed = TopSpeed;
	Frame.Gravity = Gravity;
	SeesStrands();
	Frame.bStrands = Steps > 0 && bAnyStrands;
	Frame.StrandsShut = StrandsShut;
	Frame.NumPulls = Pulls.Num();
	Frame.PullsFrom = PullsFrom;
	int32 Rods = 0;
	for (const FSomaFluidPull& Each : Pulls)
	{
		Frame.Pulls.Add(FVector4f(Each.Worth, Each.Most, Each.Drag, Each.Carries));
		// (one without a rod holds nothing)
		const bool bToMiddle = Each.bToItsMiddle && Each.Rods.Num() > 0;
		Frame.bMiddles |= bToMiddle && Steps > 0;
		Frame.Pulls.Add(FVector4f(Each.Loses, SomaFluidBits(Rods), SomaFluidBits(Each.Rods.Num()), bToMiddle ? 1.f : 0.f));
		for (int32 n = 0; n < 8; n += 4)
		{
			Frame.Pulls.Add(FVector4f(SomaFluidBits(int32(Each.Kinds[n])), SomaFluidBits(int32(Each.Kinds[n + 1])), SomaFluidBits(int32(Each.Kinds[n + 2])), SomaFluidBits(int32(Each.Kinds[n + 3]))));
		}
		Rods += Each.Rods.Num();
	}
	for (const FSomaFluidPull& Each : Pulls)
	{
		for (const FSomaFluidPull::FRod& Rod : Each.Rods)
		{
			Frame.Pulls.Add(SomaFluidFour(Rod.A, Rod.WideA));
			Frame.Pulls.Add(SomaFluidFour(Rod.B, Rod.WideB));
			// (and how finely the places and the speeds of what it holds are counted, where their middle is wanted: as finely as whole numbers of 32 bits can hold the sum of them all)
			const auto Counts = [Count](float Furthest, float Finest) { return FMath::Min(FMath::Exp2(FMath::Floor(FMath::Log2(float(1 << 30) / (FMath::Max(Furthest, 1.f) * float(Count))))), Finest); };
			Frame.Pulls.Add(SomaFluidFour(Rod.GoesA, Each.bToItsMiddle ? Counts(Each.Loses * FMath::Max3(Rod.WideA, Rod.WideB, 0.1f), 1024.f) : 0.f));
			Frame.Pulls.Add(SomaFluidFour(Rod.GoesB, Each.bToItsMiddle ? Counts(2.f * TopSpeed, 64.f) : 0.f));
		}
	}
	// (only a few more rounds are asked for than the most any of the last frame's steps took: each costs a little though it comes
	// to nothing. Should these need more, they are solved less exactly this once, and the next are given a good many more.)
	const auto Asks = [](int32 Most, int32 Took, int32 Had) { return Took < 0 ? Most : FMath::Min(Most, Took < Had ? Took + Took / 8 + 2 : Took + Took / 2 + 8); };
	Frame.MostRounds = ChipRoundsAsked = Asks(MostRounds, ChipRounds, ChipRoundsAsked);
	Frame.MostPressRounds = ChipPressRoundsAsked = Asks(MostPressRounds, ChipPressRounds, ChipPressRoundsAsked);
	Frame.PressEnough = PressEnough;
	Frame.HoldEnough = HoldEnough;
	Frame.LetsRest = LetsRest;
	Frame.LeastDoes = LeastDoes;
	Frame.bPartByPart = bPartByPart;
	Frame.bTimes = bTimesChip;
	WaysForChip(Frame.Ways);
	Frame.bShapes = bShapesOnChip;
	Frame.bShapesBack = bShapesOnChip && bShapesBack;
	// (which lie near each: for a liquid that is shaped here, and to be compared)
	Frame.bNearBack = !bShapesOnChip || ChecksChipEvery > 0;
	if (bShapesOnChip && ChipSkins.Num() > 0)
	{
		Frame.Skins = ChipSkins;
		Frame.KindLooks.SetNumUninitialized(ChipLooks.Num() / 4);
		FMemory::Memcpy(Frame.KindLooks.GetData(), ChipLooks.GetData(), Frame.KindLooks.Num() * sizeof(FVector4f));
		Frame.Cell = FMath::Max(ChipCell, 0.02f);
		Frame.bEvenLayers = bChipEvenLayers;
		Frame.bCold = bChipCold;
		// (a corner of the grid that nothing of the liquid can have gone past by the end of the steps: as far as the fastest
		// goes, as far as any is taken along by what it lies on, and as far again as a particle is drawn)
		const FBox3f Lies = Bounds();
		float Along = 0.f;
		for (const FVector3f& On : CarriedOn)
		{
			Along = FMath::Max(Along, On.SizeSquared());
		}
		const float Round = TopSpeed * Dt * float(Steps) + FMath::Sqrt(Along) + 6.f * Spacing + 4.f * Frame.Cell, Block = 8.f * Frame.Cell;
		// (or where it lies about further than its blocks can be counted: the corner of as many as can be, round whoever looks)
		constexpr int32 Counted[3] = { 2048, 2048, 1023 };
		int32 Base[3];
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 First = FMath::FloorToInt32((Lies.Min[Axis] - Round) / Block), Last = FMath::FloorToInt32((Lies.Max[Axis] + Round) / Block);
			Base[Axis] = Last - First < Counted[Axis] ? First : FMath::Clamp(FMath::FloorToInt32(ChipSeen[Axis] / Block) - Counted[Axis] / 2, First, Last - Counted[Axis] + 1);
		}
		Frame.BlockBase = FIntVector3(Base[0], Base[1], Base[2]);
	}
	// (the last one is for a particle whose liquid is not known)
	for (int32 k = 0; k <= Stuffs.Num(); ++k)
	{
		const FSomaFluidStuff& Stuff = Stuffs.IsValidIndex(k) ? Stuffs[k] : Fallback;
		FSomaFluidGpuStuff& Each = Frame.Stuffs.AddDefaulted_GetRef();
		Each.Viscosity = Stuff.Viscosity;
		Each.Coheres = Stuff.Coheres;
		Each.Clings = Stuff.Clings;
		Each.Drags = Stuff.Drags;
		Each.Pins = Stuff.Pins;
		Each.Stays = Stuff.Stays;
		Each.Wets = Stuff.Wets;
		Each.Springs = Stuff.Springs;
		Each.Remembers = Stuff.Remembers;
		Each.Stretches = Stuff.Stretches;
		Each.Tears = Stuff.Tears;
		Each.Knits = Stuff.Knits;
	}
	if (Solids.MostPart > 0)
	{
		Frame.NumPushed = Solids.MostPart + 1;
		Frame.CoatWeighs = CoatWeighs;
		float Heaviest = 0.f;
		for (int32 k = 0; k <= Stuffs.Num(); ++k)
		{
			const FSomaFluidStuff& Stuff = Stuffs.IsValidIndex(k) ? Stuffs[k] : Fallback;
			Heaviest = FMath::Max(Heaviest, Frame.PushMasses.Add_GetRef(Volume() * Stuff.Density * Stuff.Hits));
		}
		// (counted so finely that the most a particle can lose in a step, from as fast as it may go to as fast the other way and as much again, still
		// fits: in powers of two, which the sums are divided by again to the last bit)
		const FBox3f Lies = Bounds();
		const float Fast = 4.f * FMath::Max(TopSpeed, 1.f), Most = FMath::Max(Heaviest, 1.e-6f) * Fast;
		const float Far = FMath::Max(Lies.Min.GetAbsMax(), Lies.Max.GetAbsMax()) + TopSpeed * Dt * float(Steps) + 100.f;
		const auto Finely = [](float Largest) { return FMath::Pow(2.f, FMath::FloorToFloat(FMath::Log2(1.e9f / Largest))); };
		Frame.PushPer = FVector3f(Finely(Most), Finely(Most * Far), Finely(Most * Fast));
	}
	const bool bSheared = Sheared.Num() == Count, bFilm = FilmThick.Num() == Count, bOn = CarriedOn.Num() == Count;
	SortsByPlace();
	FSomaFluidGpuLiquid Liquid;
	Liquid.At.SetNumUninitialized(Count);
	Liquid.Going.SetNumUninitialized(Count);
	Liquid.Sheared.SetNumUninitialized(Count);
	Liquid.Carried.SetNumUninitialized(Count);
	Liquid.CarriedOn.SetNumUninitialized(Count);
	Liquid.TouchFaces.SetNumUninitialized(Count);
	Liquid.TouchGoing.SetNumUninitialized(Count);
	SomaFluidCopies(TEXT("SomaFluidToChip"), Count, SomaFluidPerCore, [this, &Liquid, bSheared, bFilm, bOn](int32 k)
	{
		const int32 i = ByPlace[k];
		const FSomaFluidTouch& Touch = Touches[i];
		Liquid.At[k] = SomaFluidFour(At[i], Age[i]);
		// (what it is, in one number: which liquid, how cold, and whether it is set. KindIn, ColdnessIn, SetIn in SomaFluidCommon.ush)
		Liquid.Going[k] = SomaFluidFour(Going[i], SomaFluidBits(FMath::Min(int32(Kind[i]), Stuffs.Num()) | int32(ColdnessOf(i)) << 8 | (IsSet(i) ? 1 << 16 : 0)));
		Liquid.Sheared[k] = SomaFluidFour(bSheared ? Sheared[i] : FVector3f::ZeroVector, bFilm ? FilmThick[i] : Spacing);
		Liquid.Carried[k] = SomaFluidFour(Carried[i], Lain[i]);
		// (one number for both: a whole one below 2^24 is kept as it is)
		Liquid.CarriedOn[k] = SomaFluidFour(bOn ? CarriedOn[i] : FVector3f::ZeroVector, float(Veins[i]) + 65536.f * float(FMath::RoundToInt32(255.f * (1.f - FMath::Clamp(Shows[i], 0.f, 1.f)))));
		Liquid.TouchFaces[k] = SomaFluidFour(Touch.Faces, Touch.Distance);
		Liquid.TouchGoing[k] = SomaFluidFour(Touch.Going, SomaFluidBits(SomaFluidOnAs(Touch.Solid, Touch.Bends)));
	});
	if (CutFrom.Num() == Count && Frame.Skins.ContainsByPredicate([](const FSomaFluidGpuFrame::FSkin& Each) { return Each.To.IsValid() && Each.To->bCut; }))
	{
		Liquid.CutFrom.SetNumUninitialized(Count);
		ParallelFor(TEXT("SomaFluidCutToChip"), Count, 4096, [this, &Liquid](int32 k) { Liquid.CutFrom[k] = CutFrom[ByPlace[k]]; });
	}
	if (Frame.NumPushed > 0)
	{
		const bool bLeans = LeansOn.Num() == Count && LeansFar.Num() == Count;
		Liquid.Leans.SetNumUninitialized(Count);
		ParallelFor(TEXT("SomaFluidLeansToChip"), Count, 4096, [this, &Liquid, bLeans](int32 k)
		{
			const int32 i = ByPlace[k];
			Liquid.Leans[k] = bLeans ? FVector2f(LeansFar[i], SomaFluidBits(LeansOn[i])) : FVector2f(1.e9f, 0.f);
		});
	}
	if (Frame.bStrands)
	{
		Liquid.Strands.SetNumUninitialized(3 * Count);
		Liquid.Ran.SetNumUninitialized(Count);
		SomaFluidCopies(TEXT("SomaFluidStrandsToChip"), Count, SomaFluidPerCore, [this, &Liquid](int32 k)
		{
			const int32 i = ByPlace[k];
			const FStrands& Has = Strands[i];
			Liquid.Strands[3 * k] = FVector4f(Has.Drawn[0], Has.Drawn[1], Has.Drawn[2], Has.Drawn[3]);
			Liquid.Strands[3 * k + 1] = FVector4f(Has.Drawn[4], Has.Drawn[5], Has.Hold, 0.f);
			Liquid.Strands[3 * k + 2] = SomaFluidFour(Has.Strayed, 0.f);
			Liquid.Ran[k] = SomaFluidFour(Ran[i], StuffOf(i).Springs > 0.f && !IsSet(i) ? Has.Hold : 0.f);
		});
	}
	static_assert(MostWalls == 3);
	const bool bAlso = AlsoTouches.Num() == 2 * Count, bCrowded = Crowded.Num() == Count;
	const bool bHas = Pressed.Num() == Count && PressedFirst.Num() == Count && PressGoes.Num() == Count && PressGoesFirst.Num() == Count;
	const bool bLately = PressedLately.Num() == Count && PressedFirstLately.Num() == Count;
	Liquid.AlsoFaces.SetNumUninitialized(2 * Count);
	Liquid.AlsoGoing.SetNumUninitialized(2 * Count);
	Liquid.PressHas.SetNumUninitialized(Count);
	Liquid.PressDrive.SetNumUninitialized(2 * Count);
	Liquid.Crowding.SetNumUninitialized(Count);
	SomaFluidCopies(TEXT("SomaFluidPressToChip"), Count, SomaFluidPerCore, [this, &Liquid, bAlso, bCrowded, bHas, bLately](int32 k)
	{
		const int32 i = ByPlace[k];
		for (int32 n = 0; n < 2; ++n)
		{
			const FSomaFluidTouch Also = bAlso ? AlsoTouches[2 * i + n] : FSomaFluidTouch();
			Liquid.AlsoFaces[2 * k + n] = SomaFluidFour(Also.Faces, Also.Distance);
			Liquid.AlsoGoing[2 * k + n] = SomaFluidFour(Also.Going, SomaFluidBits(Also.Solid));
		}
		Liquid.PressHas[k] = bHas ? FVector2f(PressedFirst[i], Pressed[i]) : FVector2f::ZeroVector;
		Liquid.PressDrive[2 * k] = SomaFluidFour(bHas ? PressGoesFirst[i] : FVector3f::ZeroVector, bLately ? PressedFirstLately[i] : Liquid.PressHas[k].X);
		Liquid.PressDrive[2 * k + 1] = SomaFluidFour(bHas ? PressGoes[i] : FVector3f::ZeroVector, bLately ? PressedLately[i] : Liquid.PressHas[k].Y);
		Liquid.Crowding[k] = FVector2f(0.f, bCrowded ? Crowded[i] : 1.f);
	});
	FSomaFluidGpuSolids There;
	if (ChipSolids.IsValid() && ChipSolidsMade != 0 && ChipSolidsMade == Solids.Made)
	{
		There = MoveTemp(*ChipSolids);
	}
	else
	{
		SomaFluidSolidsForChip(Solids, There);
	}
	ChipSolidsMade = 0;
	ChipRun = FSomaFluidGpu::Send(Frame, There, Liquid);
	// (with those of all other liquids, as soon as everything of this frame has been ticked)
	static const FDelegateHandle Together = FWorldDelegates::OnWorldPostActorTick.AddStatic([](UWorld*, ELevelTick, float) { FSomaFluidGpu::Goes(); });
	if (bTimesChip && ChipCameAt > 0.0)
	{
		ChipTimes[6] += FPlatformTime::Seconds() - ChipCameAt;
	}
	ChipCameAt = 0.0;
	ChipSteps = Steps;
	ChipDt = Dt;
	ChipSpent[0] += FPlatformTime::Seconds() - Began;
	if (!ChipRun.IsValid())
	{
		WhyNotOnChip = TEXT("the graphics chip did not take them");
		return false;
	}
	return true;
}

bool FSomaFluidSolver::IsSentToChip() const
{
	return ChipRun.IsValid() && FSomaFluidGpu::IsSent(*ChipRun);
}

bool FSomaFluidSolver::IsDoneOnChip() const
{
	return ChipRun.IsValid() && FSomaFluidGpu::IsDone(*ChipRun);
}

void FSomaFluidSolver::WaitsForChip() const
{
	if (ChipRun.IsValid())
	{
		FSomaFluidGpu::Waits(*ChipRun);
	}
}

bool FSomaFluidSolver::TakesFromChip()
{
	if (!ChipRun.IsValid())
	{
		return false;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidFromChip);
	const TSharedPtr<FSomaFluidGpuRun, ESPMode::ThreadSafe> Run = MoveTemp(ChipRun);
	ChipRun.Reset();
	if (ChipSteps > 0)
	{
		// (should the chip not have done them, nobody is pushed by the frame before a second time)
		PushOf.Reset();
	}
	const int32 Count = Num();
	FSomaFluidGpuLeft Liquid;
	if (!FSomaFluidGpu::Take(*Run, Liquid) || Liquid.At.Num() != Count || ByPlace.Num() != Count)
	{
		WhyNotOnChip = TEXT("the graphics chip did not do them");
		return false;
	}
	const double Came = FPlatformTime::Seconds();
	ChipSkinsSaid = Liquid.SkinsSaid;
	ChipSpent[1] += Liquid.SentIn;
	ChipSpent[2] += Liquid.WaitedFor;
	if (bTimesChip)
	{
		ChipTimes[0] += Liquid.SetOutAt - Liquid.AskedAt;
		ChipTimes[1] += Liquid.SentAt - Liquid.SetOutAt;
		ChipTimes[2] += Liquid.ClearAt - Liquid.SentAt;
		ChipTimes[3] += Liquid.ThereAt - FMath::Max(Liquid.ClearAt, Liquid.SentAt);
		ChipTimes[4] += Liquid.WantedAt - Liquid.AskedAt;
		ChipTimes[5] += Came - Liquid.ThereAt;
		ChipCameAt = Came;
		++ChipTimed;
	}
	if (ChipSteps == 0)
	{
		return true;
	}
	const bool bFilm = FilmThick.Num() == Count, bNear = Liquid.Near.Num() > 0;
	Next.SetNumUninitialized(Count, EAllowShrinking::No);
	Sheared.SetNumUninitialized(Count, EAllowShrinking::No);
	if (!bFilm)
	{
		FilmThick.Init(Spacing, Count);
	}
	Crowded.SetNumUninitialized(Count, EAllowShrinking::No);
	Bared.SetNumUninitialized(Count, EAllowShrinking::No);
	// (which lie near each is not known here unless it was asked for: a step taken here looks for itself)
	NearNum.SetNumUninitialized(bNear ? Count : 0, EAllowShrinking::No);
	Near.SetNumUninitialized(bNear ? Count * MostNear : 0, EAllowShrinking::No);
	NearWays.Reset();
	static_assert(MostNear == FSomaFluidGpuLiquid::MostNear);
	SomaFluidCopies(TEXT("SomaFluidFromChip"), Count, SomaFluidPerCore, [this, &Liquid, bNear](int32 k)
	{
		const int32 i = ByPlace[k];
		FSomaFluidTouch& Touch = Touches[i];
		At[i] = Next[i] = SomaFluidThree(Liquid.At[k]);
		Age[i] = Liquid.At[k].W;
		Going[i] = SomaFluidThree(Liquid.Going[k]);
		Sheared[i] = SomaFluidThree(Liquid.Sheared[k]);
		Lain[i] = Liquid.Carried[k].W;
		Touch.Faces = SomaFluidThree(Liquid.TouchFaces[k]);
		Touch.Distance = Liquid.TouchFaces[k].W;
		Touch.Going = SomaFluidThree(Liquid.TouchGoing[k]);
		Touch.Solid = SomaFluidOnWhich(SomaFluidNumber(Liquid.TouchGoing[k].W));
		Touch.Bends = SomaFluidOnBends(SomaFluidNumber(Liquid.TouchGoing[k].W));
		Touch.Element = int32(Liquid.TouchPart[k]);
		Neighbours[i] = uint8(Liquid.NearNum[k]);
		if (bNear)
		{
			NearNum[i] = Neighbours[i];
			for (int32 n = 0; n < NearNum[i]; ++n)
			{
				Near[i * MostNear + n] = ByPlace[Liquid.Near[FSomaFluidGpuLeft::NearAt(k, n)]];
			}
		}
		Crowded[i] = Liquid.Crowding[k].Y;
		Bared[i] = Liquid.WasGoing[k].W;
	});
	StepWas = ChipDt;
	if (Liquid.Strands.Num() == 3 * Count && Liquid.Ran.Num() == Count)
	{
		SomaFluidCopies(TEXT("SomaFluidStrandsFromChip"), Count, SomaFluidPerCore, [this, &Liquid](int32 k)
		{
			const int32 i = ByPlace[k];
			const FVector4f &One = Liquid.Strands[3 * k], &Two = Liquid.Strands[3 * k + 1];
			FStrands& Has = Strands[i];
			Has.Drawn[0] = One.X;
			Has.Drawn[1] = One.Y;
			Has.Drawn[2] = One.Z;
			Has.Drawn[3] = One.W;
			Has.Drawn[4] = Two.X;
			Has.Drawn[5] = Two.Y;
			Has.Hold = Two.Z;
			Has.Strayed = SomaFluidThree(Liquid.Strands[3 * k + 2]);
			Ran[i] = SomaFluidThree(Liquid.Ran[k]);
		});
	}
	if (Liquid.PressHas.Num() == Count && Liquid.PressDrive.Num() == 2 * Count && Liquid.AlsoFaces.Num() == 2 * Count && Liquid.AlsoGoing.Num() == 2 * Count)
	{
		AlsoTouches.SetNum(2 * Count, EAllowShrinking::No);
		Pressed.SetNumUninitialized(Count, EAllowShrinking::No);
		PressedFirst.SetNumUninitialized(Count, EAllowShrinking::No);
		PressGoes.SetNumUninitialized(Count, EAllowShrinking::No);
		PressGoesFirst.SetNumUninitialized(Count, EAllowShrinking::No);
		PressedLately.SetNumUninitialized(Count, EAllowShrinking::No);
		PressedFirstLately.SetNumUninitialized(Count, EAllowShrinking::No);
		SomaFluidCopies(TEXT("SomaFluidPressFromChip"), Count, SomaFluidPerCore, [this, &Liquid](int32 k)
		{
			const int32 i = ByPlace[k];
			for (int32 n = 0; n < 2; ++n)
			{
				FSomaFluidTouch& Also = AlsoTouches[2 * i + n];
				Also = FSomaFluidTouch();
				Also.Faces = SomaFluidThree(Liquid.AlsoFaces[2 * k + n]);
				Also.Distance = Liquid.AlsoFaces[2 * k + n].W;
				Also.Going = SomaFluidThree(Liquid.AlsoGoing[2 * k + n]);
				Also.Solid = SomaFluidNumber(Liquid.AlsoGoing[2 * k + n].W);
			}
			PressedFirst[i] = Liquid.PressHas[k].X;
			Pressed[i] = Liquid.PressHas[k].Y;
			PressGoesFirst[i] = SomaFluidThree(Liquid.PressDrive[2 * k]);
			PressGoes[i] = SomaFluidThree(Liquid.PressDrive[2 * k + 1]);
			PressedFirstLately[i] = Liquid.PressDrive[2 * k].W;
			PressedLately[i] = Liquid.PressDrive[2 * k + 1].W;
		});
		PressedFor = ChipDt;
		PressRounds += Liquid.PressRoundsUsed;
		PressSteady += Liquid.PressSteady;
	}
	PushOf.Init(FPush(), Liquid.Pushed.Num() / 7);
	for (int32 Part = 0; Part < PushOf.Num(); ++Part)
	{
		const double* Said = &Liquid.Pushed[7 * Part];
		FPush& Push = PushOf[Part];
		for (int32 n = 0; n < 3; ++n)
		{
			Push.Push[n] = Said[n];
			Push.Turns[n] = Said[3 + n];
		}
		Push.Brings = Said[6];
	}
	if (Liquid.Leans.Num() == Count)
	{
		LeansOn.SetNumUninitialized(Count, EAllowShrinking::No);
		LeansFar.SetNumUninitialized(Count, EAllowShrinking::No);
		ParallelFor(TEXT("SomaFluidLeansFromChip"), Count, 4096, [this, &Liquid](int32 k)
		{
			const int32 i = ByPlace[k];
			LeansFar[i] = Liquid.Leans[k].X;
			LeansOn[i] = SomaFluidNumber(Liquid.Leans[k].Y);
		});
	}
	bShapedOnChip = bShapesOnChip && Liquid.Lies.Num() == Count && Liquid.LiesGoing.Num() == Count && Liquid.LiesOn.Num() == Count && Liquid.Deep.Num() == Count;
	if (bShapedOnChip)
	{
		// What lies on a solid, for the next frame to take along (Shape() says so when it is done here).
		Rides.SetNumUninitialized(Count, EAllowShrinking::No);
		RideOff.SetNumUninitialized(Count, EAllowShrinking::No);
		RideGoing.SetNumUninitialized(Count, EAllowShrinking::No);
		RideSolid.SetNumUninitialized(Count, EAllowShrinking::No);
		RideElement.SetNumUninitialized(Count, EAllowShrinking::No);
		const bool bBack = Liquid.BlobAt.Num() == Count && Liquid.LayerDeep.Num() == Count;
		Shaped.SetNumUninitialized(bBack ? Count : 0, EAllowShrinking::No);
		Layered.SetNumUninitialized(bBack ? Count : 0, EAllowShrinking::No);
		SomaFluidCopies(TEXT("SomaFluidShapedFromChip"), Count, SomaFluidPerCore, [this, &Liquid, bBack](int32 k)
		{
			const int32 i = ByPlace[k];
			const FVector4f& Lies = Liquid.Lies[k];
			Rides[i] = Liquid.LiesGoing[k].W;
			RideOff[i] = SomaFluidThree(Lies) * -Lies.W;
			RideGoing[i] = SomaFluidThree(Liquid.LiesGoing[k]);
			RideSolid[i] = SomaFluidOnWhich(Liquid.LiesOn[k].X);
			RideElement[i] = Liquid.LiesOn[k].Y;
			FilmThick[i] = Rides[i] > 0.05f ? Liquid.Deep[k].Y : Spacing;
			if (bBack)
			{
				FSomaFluidBlob& Blob = Shaped[i];
				Blob.At = SomaFluidThree(Liquid.BlobAt[k]);
				Blob.Counts = Liquid.BlobAt[k].W;
				Blob.Xx = Liquid.BlobWide[k].X;
				Blob.Yy = Liquid.BlobWide[k].Y;
				Blob.Zz = Liquid.BlobWide[k].Z;
				Blob.Xy = Liquid.BlobWide[k].W;
				Blob.Xz = Liquid.BlobSkew[k].X;
				Blob.Yz = Liquid.BlobSkew[k].Y;
				FSomaFluidLayer& Layer = Layered[i];
				Layer.On = SomaFluidThree(Liquid.LayerOn[k]);
				Layer.Reach = Liquid.LayerOn[k].W;
				Layer.Faces = SomaFluidThree(Liquid.LayerFaces[k]);
				Layer.Share = Liquid.LayerFaces[k].W;
				Layer.Volume = Liquid.LayerDeep[k].X;
				Layer.Top = Liquid.LayerDeep[k].Y;
				Layer.Deep = Liquid.LayerDeep[k].Z;
				Layer.Film = Liquid.LayerDeep[k].W;
			}
		});
	}
	float Quickest = 0.f, Most = 0.f;
	for (int32 i = 0; i < Count; ++i)
	{
		Quickest = FMath::Max(Quickest, Going[i].SizeSquared());
		Most = FMath::Max(Most, Crowded[i]);
	}
	Fastest = FMath::Sqrt(Quickest);
	Densest = Most;
	LastRounds = Liquid.MostRoundsUsed;
	ChipRounds = Liquid.RoundsUsed > 0 ? Liquid.MostRoundsUsed : ChipRounds;
	ChipPressRounds = Liquid.PressRoundsUsed > 0 ? Liquid.MostPressRoundsUsed : ChipPressRounds;
	RoundsDone += Liquid.RoundsUsed;
	// (where the time went: handing it over and taking it back; setting the work out for the chip, which the drawing
	// thread does; and standing still for it)
	ChipSpent[0] += FPlatformTime::Seconds() - Came;
	return true;
}

void FSomaFluidSolver::ChecksChip(float Dt, const FSomaFluidSolids& Solids, int32 Of)
{
	const int32 Count = Num();
	if (Count == 0 || !IsInGameThread())
	{
		return;
	}
	// The liquid as it is, to be put back twice.
	SeesStrands();
	const TArray<FVector3f> AtWas = At, GoingWas = Going, ShearedWas = Sheared;
	const TArray<FStrands> StrandsWas = Strands;
	const TArray<FVector3f> RanWas = Ran;
	const TArray<float> AgeWas = Age, LainWas = Lain, FilmWas = FilmThick;
	const TArray<FSomaFluidTouch> TouchesWas = Touches, AlsoWas = AlsoTouches;
	const TArray<float> PressedWas = Pressed, PressedFirstWas = PressedFirst, LatelyWas = PressedLately, FirstLatelyWas = PressedFirstLately, CrowdedWas = Crowded;
	const TArray<FVector3f> PressGoesWas = PressGoes, PressGoesFirstWas = PressGoesFirst;
	const TArray<uint8> NeighboursWas = Neighbours, NearNumWas = NearNum;
	const TArray<int32> LeansOnWas = LeansOn;
	const TArray<float> LeansFarWas = LeansFar;
	const TArray<FPush> PushOfWas = PushOf;
	const TArray<int32> NearWas = Near;
	const TArray<float> RidesWas = Rides;
	const TArray<FVector3f> RideOffWas = RideOff, RideGoingWas = RideGoing;
	const TArray<int32> RideSolidWas = RideSolid, RideElementWas = RideElement;
	const float FastestWas = Fastest, DensestWas = Densest, PressedForWas = PressedFor, StepWasWas = StepWas;
	const bool bShapesWas = bShapesOnChip, bBackWas = bShapesBack;
	const TArray<FSomaFluidGpuFrame::FSkin> SkinsWas = MoveTemp(ChipSkins);
	ChipSkins.Reset();
	bShapesOnChip = bShapesBack = true;
	const int32 RoundsWas = LastRounds, RoundsDoneWas = RoundsDone, PressRoundsWas = PressRounds, PressSteadyWas = PressSteady;
	double SpentWas[8];
	FMemory::Memcpy(SpentWas, Spent, sizeof(Spent));
	const auto Back = [&]()
	{
		At = AtWas;
		Going = GoingWas;
		Sheared = ShearedWas;
		Strands = StrandsWas;
		Ran = RanWas;
		Age = AgeWas;
		Lain = LainWas;
		FilmThick = FilmWas;
		Touches = TouchesWas;
		AlsoTouches = AlsoWas;
		Pressed = PressedWas;
		PressedFirst = PressedFirstWas;
		PressGoes = PressGoesWas;
		PressGoesFirst = PressGoesFirstWas;
		PressedLately = LatelyWas;
		PressedFirstLately = FirstLatelyWas;
		PressedFor = PressedForWas;
		StepWas = StepWasWas;
		Crowded = CrowdedWas;
		Neighbours = NeighboursWas;
		LeansOn = LeansOnWas;
		LeansFar = LeansFarWas;
		NearNum = NearNumWas;
		Near = NearWas;
		Rides = RidesWas;
		RideOff = RideOffWas;
		RideGoing = RideGoingWas;
		RideSolid = RideSolidWas;
		RideElement = RideElementWas;
	};
	const auto Settings = [&]()
	{
		bShapesOnChip = bShapesWas;
		bShapesBack = bBackWas;
		bShapedOnChip = false;
		ChipSkins = SkinsWas;
	};
	LastRounds = 0;
	// (as many rounds as there may be)
	const int32 ChipRoundsWere = ChipRounds, ChipPressRoundsWere = ChipPressRounds, ChipRoundsAskedWere = ChipRoundsAsked, ChipPressRoundsAskedWere = ChipPressRoundsAsked;
	ChipRounds = ChipPressRounds = INDEX_NONE;
	const double Asked = FPlatformTime::Seconds();
	const bool bThere = SendsToChip(Dt, 1, Solids, Of) && TakesFromChip();
	ChipRounds = ChipRoundsWere;
	ChipPressRounds = ChipPressRoundsWere;
	ChipRoundsAsked = ChipRoundsAskedWere;
	ChipPressRoundsAsked = ChipPressRoundsAskedWere;
	if (!bThere)
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("fluid check: no step on the graphics chip: %s"), *WhyNotOnChip);
		LastRounds = RoundsWas;
		Settings();
		return;
	}
	const double ChipTook = FPlatformTime::Seconds() - Asked;
	const TArray<FSomaFluidBlob> ShapedThere = Shaped;
	const TArray<FSomaFluidLayer> LayeredThere = Layered;
	const TArray<float> RidesThere = Rides, FilmThere = FilmThick;
	bShapedOnChip = false;
	const TArray<FVector3f> AtThere = At, GoingThere = Going;
	const TArray<FStrands> StrandsThere = Strands;
	const TArray<FVector3f> RanThere = Ran;
	const TArray<FSomaFluidTouch> TouchesThere = Touches;
	const TArray<uint8> NearNumThere = NearNum;
	const TArray<float> CrowdedThere = Crowded, BaredThere = Bared, PressedThere = Pressed, PressedFirstThere = PressedFirst, LatelyThere = PressedLately, FirstLatelyThere = PressedFirstLately;
	const TArray<FSomaFluidTouch> AlsoThere = AlsoTouches;
	const TArray<FPush> PushOfThere = PushOf;
	const int32 RoundsThere = LastRounds, PressRoundsThere = PressRounds - PressRoundsWas, PressSteadyThere = PressSteady - PressSteadyWas;
	PressRounds = PressRoundsWas;
	PressSteady = PressSteadyWas;
	Back();
	// (both find the neighbours afresh at the start of the step)
	NearNum.Reset();
	LastRounds = 0;
	const double Here = FPlatformTime::Seconds();
	SortsByPlace();
	PushOf.Init(FPush(), Solids.MostPart > 0 ? Solids.MostPart + 1 : 0);
	Substep(Dt, Solids, 0, Of);
	const double HereTook = FPlatformTime::Seconds() - Here;
	// (shaped here from where the step here left it, which is where the one there did, to the last few digits)
	Shape(true, &Solids);
	const double ShapeTook = FPlatformTime::Seconds() - Here - HereTook;
	double OffSum = 0.0, SpeedSum = 0.0;
	float OffMost = 0.f, SpeedMost = 0.f, CrowdMost = 0.f, BareMost = 0.f;
	int32 OtherSolid = 0, OtherNear = 0, Worst = 0;
	for (int32 i = 0; i < Count; ++i)
	{
		const float Off = FVector3f::Dist(At[i], AtThere[i]), Speed = FVector3f::Dist(Going[i], GoingThere[i]);
		OffSum += double(Off);
		SpeedSum += double(Speed);
		if (Off > OffMost)
		{
			OffMost = Off;
			Worst = i;
		}
		SpeedMost = FMath::Max(SpeedMost, Speed);
		CrowdMost = FMath::Max(CrowdMost, FMath::Abs(Crowded[i] - CrowdedThere[i]));
		BareMost = FMath::Max(BareMost, FMath::Abs(Bared[i] - BaredThere[i]));
		OtherSolid += Touches[i].Solid != TouchesThere[i].Solid ? 1 : 0;
		OtherNear += NearNum[i] != NearNumThere[i] ? 1 : 0;
	}
	UE_LOG(LogSomaLiquid, Display, TEXT("fluid check: one step of %d particles, here and on the graphics chip: %.5f cm apart on average and %.5f at the most (particle %d: %d near it here, %d there, solid %d and %d), speeds %.4f cm/s and %.3f; crowding %.5f and bareness %.5f at the most; %d touch another solid, %d have another number near them; %d rounds here, %d there; %.2f ms here, %.2f there with handing over"),
		Count, OffSum / double(Count), OffMost, Worst, int32(NearNum[Worst]), int32(NearNumThere[Worst]), Touches[Worst].Solid, TouchesThere[Worst].Solid,
		SpeedSum / double(Count), SpeedMost, CrowdMost, BareMost, OtherSolid, OtherNear, LastRounds, RoundsThere, 1000.0 * HereTook, 1000.0 * ChipTook);
	if (PushOf.Num() > 0 && PushOf.Num() == PushOfThere.Num())
	{
		// (as the changes of momentum they are, all parts' together and where the two are furthest apart)
		double All = 0.0, Apart = 0.0, Turned = 0.0, TurnedApart = 0.0;
		int32 WorstPart = 0;
		for (int32 Part = 0; Part < PushOf.Num(); ++Part)
		{
			const FPush &One = PushOf[Part], &Other = PushOfThere[Part];
			double Off = 0.0, TurnsOff = 0.0, Pushed = 0.0, Turns = 0.0;
			for (int32 n = 0; n < 3; ++n)
			{
				Off += FMath::Square(One.Push[n] - Other.Push[n]);
				TurnsOff += FMath::Square(One.Turns[n] - Other.Turns[n]);
				Pushed += FMath::Square(One.Push[n]);
				Turns += FMath::Square(One.Turns[n]);
			}
			WorstPart = Off > Apart ? Part : WorstPart;
			Apart = FMath::Max(Apart, Off);
			TurnedApart = FMath::Max(TurnedApart, TurnsOff);
			All += FMath::Sqrt(Pushed);
			Turned += FMath::Sqrt(Turns);
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("fluid check: the pushes here and there: %.5f g cm/s apart at the most (part %d), where all of them together come to %.4f; what they turn %.4f g cm2/s, of %.3f"),
			FMath::Sqrt(Apart), WorstPart, All, FMath::Sqrt(TurnedApart), Turned);
	}
	if (bAnyStrands)
	{
		double DrawnSum = 0.0;
		float DrawnMost = 0.f, HoldMost = 0.f, StrayedMost = 0.f, RanMost = 0.f, Furthest = 0.f;
		int32 Hold = 0;
		for (int32 i = 0; i < Count; ++i)
		{
			const FStrands &One = Strands[i], &Other = StrandsThere[i];
			float Off = 0.f;
			for (int32 n = 0; n < 6; ++n)
			{
				Off = FMath::Max(Off, FMath::Abs(One.Drawn[n] - Other.Drawn[n]));
			}
			DrawnSum += double(Off);
			DrawnMost = FMath::Max(DrawnMost, Off);
			Furthest = FMath::Max(Furthest, One.Drawn[0] + One.Drawn[1] + One.Drawn[2]);
			HoldMost = FMath::Max(HoldMost, FMath::Abs(One.Hold - Other.Hold));
			StrayedMost = FMath::Max(StrayedMost, FVector3f::Dist(One.Strayed, Other.Strayed));
			RanMost = FMath::Max(RanMost, FVector3f::Dist(Ran[i], RanThere[i]));
			Hold += One.Hold > 0.f && StuffOf(i).Springs > 0.f ? 1 : 0;
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("fluid check: the strands here and there: how far they are drawn %.6f apart on average and %.5f at the most, where it is %.3f at the most; how much of them holds %.6f, how far each has strayed %.6f cm, how fast it went %.4f cm/s at the most; %d hold any"),
			DrawnSum / double(Count), DrawnMost, Furthest, HoldMost, StrayedMost, RanMost, Hold);
	}
	if (Pressed.Num() == Count && PressedThere.Num() == Count && LatelyThere.Num() == Count && AlsoTouches.Num() == 2 * Count && AlsoThere.Num() == 2 * Count)
	{
		// (as high as a column of the liquid so many centimetres deep; what it has been of late with it)
		const float InColumn = 1.f / FMath::Max(Gravity.Size() * Dt, 1.e-6f);
		float Highest = 0.f, FirstMost = 0.f, SecondMost = 0.f;
		double FirstSum = 0.0, SecondSum = 0.0;
		int32 OtherFirst = 0, OtherSecond = 0, HasFirst = 0, HasSecond = 0;
		for (int32 i = 0; i < Count; ++i)
		{
			const float First = FMath::Max(FMath::Abs(PressedFirst[i] - PressedFirstThere[i]), FMath::Abs(PressedFirstLately[i] - FirstLatelyThere[i])) * InColumn;
			const float Second = FMath::Max(FMath::Abs(Pressed[i] - PressedThere[i]), FMath::Abs(PressedLately[i] - LatelyThere[i])) * InColumn;
			Highest = FMath::Max(Highest, FMath::Abs(PressedFirst[i] + Pressed[i]) * InColumn);
			FirstMost = FMath::Max(FirstMost, First);
			SecondMost = FMath::Max(SecondMost, Second);
			FirstSum += double(First);
			SecondSum += double(Second);
			HasFirst += AlsoTouches[2 * i].Solid != INDEX_NONE ? 1 : 0;
			HasSecond += AlsoTouches[2 * i + 1].Solid != INDEX_NONE ? 1 : 0;
			OtherFirst += AlsoTouches[2 * i].Solid != AlsoThere[2 * i].Solid ? 1 : 0;
			OtherSecond += AlsoTouches[2 * i + 1].Solid != AlsoThere[2 * i + 1].Solid ? 1 : 0;
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("fluid check: the pressure here and there, in cm of the liquid: for its weight %.5f apart on average and %.5f at the most, for the evened speeds %.5f and %.5f, where it is %.3f at the most; %d rounds here, %d there; %d touch a second solid (%d another one there) and %d a third (%d); %d and %d times in steady steps"),
			FirstSum / double(Count), FirstMost, SecondSum / double(Count), SecondMost, Highest, PressRounds - PressRoundsWas, PressRoundsThere, HasFirst, OtherFirst, HasSecond, OtherSecond, PressSteady - PressSteadyWas, PressSteadyThere);
	}
	if (ShapedThere.Num() == Count && LayeredThere.Num() == Count && Shaped.Num() == Count && Layered.Num() == Count)
	{
		// And the shaping: where each is drawn, how wide (by its reaches), what it counts for; its place, share and thickness in a layer.
		double AtSum = 0.0, OnSum = 0.0;
		float AtMost = 0.f, WideMost = 0.f, CountsMost = 0.f, OnMost = 0.f, ShareMost = 0.f, DeepMost = 0.f, ReachMost = 0.f, RideMost = 0.f, FilmMost = 0.f;
		int32 OtherLayer = 0, InLayers = 0, WorstShape = 0;
		for (int32 i = 0; i < Count; ++i)
		{
			const FSomaFluidBlob &A = Shaped[i], &B = ShapedThere[i];
			const FSomaFluidLayer &C = Layered[i], &D = LayeredThere[i];
			const float Off = FVector3f::Dist(A.At, B.At);
			AtSum += double(Off);
			if (Off > AtMost)
			{
				AtMost = Off;
				WorstShape = i;
			}
			const float Size = FMath::Max3(A.Xx, A.Yy, A.Zz);
			WideMost = FMath::Max(WideMost, FMath::Max3(FMath::Abs(A.Xx - B.Xx), FMath::Abs(A.Yy - B.Yy), FMath::Abs(A.Zz - B.Zz)) / Size);
			WideMost = FMath::Max(WideMost, FMath::Max3(FMath::Abs(A.Xy - B.Xy), FMath::Abs(A.Xz - B.Xz), FMath::Abs(A.Yz - B.Yz)) / Size);
			CountsMost = FMath::Max(CountsMost, FMath::Abs(A.Counts - B.Counts));
			RideMost = FMath::Max(RideMost, FMath::Abs(Rides[i] - RidesThere[i]));
			FilmMost = FMath::Max(FilmMost, FMath::Abs(FilmThick[i] - FilmThere[i]));
			OtherLayer += (C.Share > 0.5f) != (D.Share > 0.5f) ? 1 : 0;
			if (C.Share > 0.01f && D.Share > 0.01f)
			{
				++InLayers;
				OnSum += double(FVector3f::Dist(C.On, D.On));
				OnMost = FMath::Max(OnMost, FVector3f::Dist(C.On, D.On));
				ShareMost = FMath::Max(ShareMost, FMath::Abs(C.Share - D.Share));
				DeepMost = FMath::Max(DeepMost, FMath::Abs(C.Deep - D.Deep));
				ReachMost = FMath::Max(ReachMost, FMath::Abs(C.Reach - D.Reach));
			}
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("fluid check: shaped here and there: drawn %.5f cm apart on average and %.5f at the most (particle %d), their reaches %.5f of themselves and what they count for %.5f at the most; %d in layers in both (%d in one alone), the places under them %.5f cm apart on average and %.5f at the most, their shares %.5f, how thick the layer is %.5f cm, how wide each is spread %.5f; how far each is taken along %.5f and how thick the film is %.5f cm at the most; %.2f ms here"),
			AtSum / double(Count), AtMost, WorstShape, WideMost, CountsMost, InLayers, OtherLayer, OnSum / double(FMath::Max(InLayers, 1)), OnMost, ShareMost, DeepMost, ReachMost, RideMost, FilmMost, 1000.0 * ShapeTook);
	}
	Settings();
	Back();
	Fastest = FastestWas;
	Densest = DensestWas;
	LastRounds = RoundsWas;
	RoundsDone = RoundsDoneWas;
	PushOf = PushOfWas;
	PressRounds = PressRoundsWas;
	PressSteady = PressSteadyWas;
	FMemory::Memcpy(Spent, SpentWas, sizeof(Spent));
}
