#include "SomaLiquidColumnComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "SomaColumnBodies.h"
#include "SomaColumnSheet.h"
#include "SomaFluidComponent.h"
#include "SomaFluidPull.h"
#include "SomaLiquidAsset.h"
#include "SomaLiquidColumnDrops.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquidOutlineComponent.h"
#include "SomaLiquidPipelines.h"
#include "SomaPlainMeshComponent.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<int32> CVarSomaColumnTrace(TEXT("soma.ColumnTrace"), 0,
	TEXT("1: every liquid column writes to the log once a second how long it is, how many places along it are simulated, how many corners its mesh has, and what it takes of the game thread's time in a frame (ms, a mean over some 20 frames in which it ticked)."));

namespace
{
	/** With nothing to do, a column looks so often (s) for bodies within so far of it (cm), and whether anybody sees it from near. */
	constexpr double SomaColumnLooksIn = 0.1, SomaColumnFar = 130.0;
	/** The step of the simulation is never longer than this (s), and a frame has no more of them than so many. */
	constexpr double SomaColumnStep = 1.0 / 50.0;
	constexpr int32 SomaColumnMostSteps = 6;
	/** No drop leaves a place nearer to an end of the path than this (cm): the ends lie in walls. */
	constexpr double SomaColumnEnds = 3.0;
	/** From further away than so many radii its waves are drawn on the coarse mesh. */
	constexpr double SomaColumnFineFor = 330.0;
	/** A column has to be thicker than the first for its water to run on down a body that has left it, and does so for all of RunsOnFor from the second on (cm). A wire of water has too little for that. */
	constexpr double SomaColumnRunsOnOver = 5.0, SomaColumnRunsOnAllAt = 10.0;
	/** Fourier modes of the cross-section, from the ellipse up. */
	constexpr int32 SomaColumnCorners = 4;
	/** A column that falls finds the ground no further down than this; and what is under one place of it is under all others that lie so near beside that (cm). */
	constexpr double SomaColumnFallsAtMost = 5000.0, SomaColumnSameGround = 5.0;

	/** Leaves out the points of a line that lie within Off of the line through the others (Douglas and Peucker). */
	void SomaColumnThins(TConstArrayView<FVector> Line, int32 From, int32 To, double Off, TArray<int32>& Out)
	{
		double Most = 0.0;
		int32 Worst = INDEX_NONE;
		const FVector AB = Line[To] - Line[From];
		for (int32 n = From + 1; n < To; ++n)
		{
			const FVector AP = Line[n] - Line[From];
			const double Share = FMath::Clamp((AP | AB) / FMath::Max(AB.SizeSquared(), 1.e-9), 0.0, 1.0);
			const double Is = (AP - AB * Share).Size();
			if (Is > Most)
			{
				Most = Is;
				Worst = n;
			}
		}
		if (Worst != INDEX_NONE && Most > Off)
		{
			SomaColumnThins(Line, From, Worst, Off, Out);
			SomaColumnThins(Line, Worst, To, Off, Out);
		}
		else
		{
			Out.Add(To);
		}
	}
}

struct FSomaColumnState
{
	FSomaColumnSheet Sheet;
	FSomaColumnSheet::FHow How;
	FSomaColumnRuffles Ruffles;
	FSomaColumnDrops Maker;
	FRandomStream Chance = FRandomStream(7717);
	double Clock = 0.0;
	/** What it was laid out by, and where the component stood then. */
	TArray<FVector> LaidPoints;
	TArray<double> LaidWidths;
	FVector4 LaidAs = FVector4(0.0, 0.0, 0.0, 0.0);
	FTransform Stood = FTransform::Identity;
	bool bRelay = true;
	bool bPut = false;
	/** The axis at rest as a few straight pieces, and boxes round it in which bodies are looked for (all in the component's own space). */
	TArray<FVector> Coarse;
	TArray<FSomaColumnBodies::FBoxed> Boxes;
	FBox Round = FBox(ForceInit);

	/** Who and what is near it; and the rods of these that may be in it, as bodies and as the column's surface reads them. */
	FSomaColumnBodies Near;
	TArray<FSomaColumnBodies::FRod> Bodies;
	TArray<FSomaColumnSheet::FRod> Rods;
	TArray<FSomaColumnSheet::FRod> Shifted;
	double LooksAgain = 0.0;
	FSomaColumnWashes Washes;

	/** Its drops: their liquid's number and its pull in the shared component, and until when it stays awake for them. */
	int32 Kind = INDEX_NONE;
	int32 Pull = INDEX_NONE;
	bool bPulls = false;
	double DropsUntil = 0.0;
	/** (for soma.ColumnTrace: how many it has thrown and taken back since its last line) */
	int32 Threw = 0;
	int32 Took = 0;

	/** Its second look: that it has begun to take that on, from this share of its path to both sides; how far that has run (cm), how fast it runs (cm/s), and that it is all over it. And that one material has both looks: without one it changes from one to the other as it begins. */
	bool bSecond = false;
	double SecondFrom = 0.0;
	double SecondRan = 0.0;
	double SecondPace = 0.0;
	bool bSecondAll = false;
	bool bBothLooks = false;

	/** How much of the first look it has at a distance along a path so long (1 all of it, 0 none). Over: the length over which the one goes over into the other (cm). */
	double FirstAt(double Along, double Long, bool bRing, double Over) const
	{
		if (!bSecond || bSecondAll)
		{
			return bSecond ? 0.0 : 1.0;
		}
		double Off = FMath::Abs(Along - SecondFrom * Long);
		Off = bRing ? FMath::Min(Off, Long - Off) : Off;
		return FMath::SmoothStep(SecondRan - FMath::Max(Over, 0.1), SecondRan, Off);
	}

	/** What it is drawn with: a fine mesh, and a coarse one for a column that nothing disturbs, or that is seen from afar. One of them is shown, and only that one is worked out. */
	struct FDrawn
	{
		FSomaColumnMesh Mesh;
		TArray<FVector2D> Pictures;
		TArray<FVector2D> Places;
		TArray<FColor> Says;
		TArray<FProcMeshTangent> Along;
		/** Its path isn't the one that this was last drawn along; and the mesh's rings aren't on it yet. */
		bool bTurned = false;
		bool bBehind = false;
		/** How far its second look had run as its colours were given last (cm; less than 0: all over it). */
		double Ran = 0.0;
	};
	FDrawn Drawn[2];
	int32 Shown = 0;
	bool bDrawn = false;
	bool bTurned = false;
	/** It isn't any more as it was last drawn; and when it is drawn again although nobody sees it. */
	bool bStale = false;
	double DrawsAgain = 0.0;
	bool bWasWhole = false;
	bool bStarted = false;
	/** What leaves it leaves it as it falls (FallDown), until it is filled again. */
	bool bFell = false;
};

USomaLiquidColumnComponent::USomaLiquidColumnComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	bWantsOnUpdateTransform = true;
	State = MakeShared<FSomaColumnState>();
}

void USomaLiquidColumnComponent::OnRegister()
{
	Super::OnRegister();
	SomaLiquidPipelines::Readies(*this);
#if WITH_EDITORONLY_DATA
	TArray<FVector> Through;
	TArray<double> Widths;
	ReadsPath(Through, Widths);
	FSomaColumnPath Path;
	TArray<FVector> Line;
	double Wide = double(Radius);
	if (Path.Lays(Through, Widths, 6.0, bRing, bSmooth))
	{
		for (const FSomaColumnPath::FPlace& Each : Path.Places)
		{
			Line.Add(Each.At);
		}
		if (bRing)
		{
			const FVector First = Line[0];
			Line.Add(First);
		}
	}
	USomaLiquidOutlineComponent::Shows(*this, Outline, GetLiquid().Look, [Line, Wide](const FTransform& Stands, USomaLiquidOutlineComponent::FLines& Out)
	{
		const FTransform Own(Stands.GetRotation(), Stands.GetLocation());
		for (int32 n = 0; n + 1 < Line.Num(); ++n)
		{
			const FVector A = Own.TransformPosition(Line[n]), B = Own.TransformPosition(Line[n + 1]);
			Out.Add(A, B);
			if (n % 6 == 0)
			{
				// (its thickness, and which way the path goes)
				const FVector Along = (B - A).GetSafeNormal();
				const FVector Aside = ((FMath::Abs(Along.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector) ^ Along).GetSafeNormal() * Wide;
				Out.Add(A - Aside, A + Aside, true);
				Out.Add(A + Aside, A + Along * Wide, true);
				Out.Add(A - Aside, A + Along * Wide, true);
			}
		}
	});
#endif
}

void USomaLiquidColumnComponent::OnUnregister()
{
	FSomaColumnState& Its = *State;
	if (USomaFluidComponent* const Has = Loose.Get())
	{
		if (USomaLiquidColumnDrops* const All = USomaLiquidColumnDrops::Of(this))
		{
			All->Tells(*this, *Has, INDEX_NONE);
		}
		if (Has->IsRegistered())
		{
			if (Its.Pull != INDEX_NONE)
			{
				Has->RemovePull(Its.Pull);
			}
			if (Its.Kind != INDEX_NONE)
			{
				Has->RemoveApart(Its.Kind);
			}
		}
	}
	Loose = nullptr;
	Its.Kind = Its.Pull = INDEX_NONE;
	Super::OnUnregister();
}

void USomaLiquidColumnComponent::BeginPlay()
{
	Super::BeginPlay();
	LaysOut();
	Resolves();
	if (!bFull)
	{
		State->Sheet.LetsGo(0.0, 0.0);
		State->Sheet.Steps(0.001, {}, State->How, [this] { return double(State->Chance.FRand()); });
	}
	else if (State->Sheet.IsLaid() && !State->Sheet.IsWhole())
	{
		// (BeginPlay runs again when the level has been hidden and is shown again. The column had let go by then, or was still running in.)
		Fill(true);
	}
	// (Somebody who has stood in it since before that touches it anew, so that bLetsGoWhenTouched works on them. The rods go by their number in Near.Who.)
	State->Near.Who.Reset();
	State->Bodies.Reset();
	State->Rods.Reset();
	State->LooksAgain = 0.0;
	State->bWasWhole = State->Sheet.IsWhole();
	State->bStarted = true;
	if (bThrowsDrops)
	{
		// (before anybody touches it: making it isn't to cost a frame then)
		MakesLoose();
	}
	Wakes();
}

void USomaLiquidColumnComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
#if WITH_EDITORONLY_DATA
	if (Outline)
	{
		Outline->DestroyComponent();
		Outline = nullptr;
	}
#endif
	if (Surface)
	{
		Surface->DestroyComponent();
		Surface = nullptr;
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void USomaLiquidColumnComponent::OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport)
{
	Super::OnUpdateTransform(Flags, Teleport);
	if (State->bStarted)
	{
		State->bPut |= Teleport != ETeleportType::None;
		Wakes();
	}
}

void USomaLiquidColumnComponent::OnVisibilityChanged()
{
	Super::OnVisibilityChanged();
	if (Surface)
	{
		Surface->SetVisibility(IsVisible() && State->Sheet.GetFilled() > 0.0);
	}
}

FSomaLiquid USomaLiquidColumnComponent::GetLiquid() const
{
	return LiquidAsset ? LiquidAsset->GetLiquid() : Preset == ESomaLiquidPreset::Custom || Preset == ESomaLiquidPreset::ByThickness ? Liquid : USomaLiquids::Preset(Preset);
}

// ---- where it lies

void USomaLiquidColumnComponent::ReadsPath(TArray<FVector>& OutPoints, TArray<double>& OutWidths) const
{
	OutPoints.Reset();
	OutWidths.Reset();
	const AActor* const Has = GetOwner();
	const USplineComponent* Spline = nullptr;
	if (bAlongSpline && Has)
	{
		TInlineComponentArray<USplineComponent*> All;
		Has->GetComponents(All);
		for (const USplineComponent* const Each : All)
		{
			if (SplineTag.IsNone() || Each->ComponentHasTag(SplineTag))
			{
				Spline = Each;
				break;
			}
		}
	}
	if (Spline)
	{
		const FTransform In = Own();
		const double Long = double(Spline->GetSplineLength());
		const int32 Pieces = FMath::Clamp(FMath::CeilToInt32(Long / 8.0), 1, 400);
		const int32 Num = bRing || Spline->IsClosedLoop() ? Pieces : Pieces + 1;
		for (int32 n = 0; n < Num; ++n)
		{
			const float At = float(Long * double(n) / double(Pieces));
			OutPoints.Add(In.InverseTransformPosition(Spline->GetLocationAtDistanceAlongSpline(At, ESplineCoordinateSpace::World)));
			// (the scale of the spline's points across it makes the column thicker or thinner)
			OutWidths.Add(double(Radius) * FMath::Max(Spline->GetScaleAtDistanceAlongSpline(At).Y, 0.05));
		}
		return;
	}
	OutPoints = Points;
	if (Radii.Num() == Points.Num())
	{
		for (const float Each : Radii)
		{
			OutWidths.Add(FMath::Max(double(Each), 0.3));
		}
	}
	else
	{
		OutWidths.Add(FMath::Max(double(Radius), 0.3));
	}
}

void USomaLiquidColumnComponent::LaysOut()
{
	FSomaColumnState& Its = *State;
	const FTransform Stands = Own();
	const bool bLaid = Its.Sheet.IsLaid();
	const FVector4 As(double(CellSize), double(Flares), double(FlaresOver), (bRing ? 1.0 : 0.0) + (bSmooth ? 2.0 : 0.0) + (bOpenStart ? 4.0 : 0.0) + (bOpenEnd ? 8.0 : 0.0) + (bFastAtEnds ? 16.0 : 0.0));
	const bool bAsWas = bLaid && Its.LaidAs == As;
	bool bSame = bAsWas && !Its.bRelay;
	if (bSame && !bAlongSpline)
	{
		const bool bEach = Radii.Num() == Points.Num();
		bSame = Its.LaidPoints == Points && Its.LaidWidths.Num() == (bEach ? Radii.Num() : 1);
		for (int32 k = 0; bSame && k < Its.LaidWidths.Num(); ++k)
		{
			bSame = Its.LaidWidths[k] == FMath::Max(double(bEach ? Radii[k] : Radius), 0.3);
		}
	}
	const bool bMoved = bLaid && !Stands.Equals(Its.Stood, 1.e-5);
	if (Its.Sheet.IsFalling())
	{
		// (it is on no path any more. Another one counts once this has come down)
		if (bMoved)
		{
			Its.Sheet.Follows(FSomaColumnPath(Its.Sheet.GetPath()), Its.Stood.GetRelativeTransform(Stands));
			Its.Stood = Stands;
		}
		Its.bRelay = true;
		return;
	}
	if (bSame && !bMoved)
	{
		return;
	}
	// (from its space as it was to the one of now; what has been put somewhere else takes its liquid along)
	const FTransform Moved = bMoved && !Its.bPut ? Its.Stood.GetRelativeTransform(Stands) : FTransform::Identity;
	Its.bPut = false;
	Its.Stood = Stands;
	if (bSame)
	{
		Its.Sheet.Follows(FSomaColumnPath(Its.Sheet.GetPath()), Moved);
		SetsPull();
		return;
	}
	Its.bRelay = false;
	Its.LaidAs = As;
	ReadsPath(Its.LaidPoints, Its.LaidWidths);
	double Widest = 0.3, Thinnest = 1000.0;
	for (const double Each : Its.LaidWidths)
	{
		Widest = FMath::Max(Widest, Each);
		Thinnest = FMath::Min(Thinnest, Each);
	}
	const double Cell = CellSize > 0.f ? double(CellSize) : FMath::Clamp(1.1 * Thinnest, 1.5, 8.0);
	FSomaColumnPath Path;
	if (!Path.Lays(Its.LaidPoints, Its.LaidWidths, Cell, bRing, bSmooth, bAsWas ? &Its.Sheet.GetPath() : nullptr))
	{
		UE_LOG(LogSomaLiquid, Warning, TEXT("%s: its points give no path, so there is no column"), *GetPathName());
		return;
	}
	Path.bOpenFirst = bOpenStart && !bRing;
	Path.bOpenLast = bOpenEnd && !bRing;
	Path.bFastFirst = bFastAtEnds && !bOpenStart && !bRing;
	Path.bFastLast = bFastAtEnds && !bOpenEnd && !bRing;
	Path.Flares(double(FlaresOver), double(Flares));
	if (bAsWas)
	{
		Its.Sheet.Follows(Path, Moved);
	}
	else
	{
		const bool bGone = bLaid && !Its.Sheet.IsKept();
		Its.Sheet.Lays(Path, SomaColumnCorners);
		if (bGone)
		{
			Its.Sheet.LetsGo(0.0, 0.0);
			Its.Sheet.Steps(0.001, {}, Its.How, [&Its] { return double(Its.Chance.FRand()); });
		}
	}
	const int32 InRound = FMath::Clamp(FMath::RoundToInt32(7.5 + 3.0 * Widest), 10, 48);
	Its.bTurned = Its.Drawn[0].bTurned = Its.Drawn[1].bTurned = true;
	if (!bAsWas || FMath::Abs(InRound - Its.Drawn[0].Mesh.GetRound()) > 3 || !Its.Drawn[Its.Shown].Mesh.Follows(Path))
	{
		Its.Drawn[0].Mesh.Lays(Path, InRound, FMath::Clamp(0.8 * Thinnest, 1.2, 6.0));
		Its.Drawn[1].Mesh.Lays(Path, FMath::Max(InRound * 5 / 6, 10), FMath::Clamp(2.4 * Thinnest, 3.6, 12.0));
		Its.bDrawn = false;
		if (Surface)
		{
			Surface->ClearAllMeshSections();
		}
	}
	Its.Drawn[1 - Its.Shown].bBehind = Its.bDrawn;

	// The axis in a few straight pieces, for the pull on its drops and to look for bodies along it
	Its.Round = Path.Round();
	TArray<FVector> Line;
	Line.Reserve(Path.Places.Num() + 1);
	for (const FSomaColumnPath::FPlace& Each : Path.Places)
	{
		Line.Add(Each.At);
	}
	if (Path.bRing)
	{
		const FVector First = Line[0];
		Line.Add(First);
	}
	TArray<int32> Stay = { 0 };
	SomaColumnThins(Line, 0, Line.Num() - 1, 0.4 * Widest + 0.4, Stay);
	Its.Coarse.Reset();
	for (const int32 n : Stay)
	{
		Its.Coarse.Add(Line[n]);
	}
	Its.Boxes.Reset();
	const int32 InBox = FMath::Max(1, FMath::CeilToInt32(double(Stay.Num() - 1) / 6.0));
	for (int32 n = 0; n + 1 < Stay.Num(); n += InBox)
	{
		const int32 To = FMath::Min(n + InBox, Stay.Num() - 1);
		const FVector Chord = Its.Coarse[To] - Its.Coarse[n];
		const FQuat Turn = FRotationMatrix::MakeFromX(Chord.GetSafeNormal(1.e-6, FVector::ForwardVector)).ToQuat();
		const FTransform Turned(Turn, Its.Coarse[n]);
		FBox In(ForceInit);
		for (int32 k = Stay[n]; k <= Stay[To]; ++k)
		{
			In += Turned.InverseTransformPosition(Line[k]);
		}
		FSomaColumnBodies::FBoxed& One = Its.Boxes.AddDefaulted_GetRef();
		One.In = FTransform(Turn, Turned.TransformPosition(In.GetCenter()));
		One.Half = In.GetExtent() + FVector(Widest);
	}
	SetsPull();
}

void USomaLiquidColumnComponent::Resolves()
{
	FSomaColumnState& Its = *State;
	const FSomaLiquid Now = GetLiquid();
	const bool bOther = !bTold || !USomaLiquids::Same(Now, Told);
	if (bOther || Glow != ToldGlow || GlowDeep != ToldGlowDeep)
	{
		bTold = true;
		Told = Now;
		ToldGlow = Glow;
		ToldGlowDeep = GlowDeep;
		if (!Material && Mine && !bOther)
		{
			// (only its light is another)
			SomaColumnLit(*Mine, Glow, GlowDeep);
		}
		else if (!Material)
		{
			Mine = MakesLooks(Now.Look);
			if (Mine)
			{
				Mine->SetScalarParameterValue(TEXT("ColumnRuns"), Runs);
				Mine->SetScalarParameterValue(TEXT("ColumnRipples"), Ripples * SomaColumnLively(Now.Behaviour));
				Mine->SetScalarParameterValue(TEXT("ColumnFoams"), Foams * SomaColumnLively(Now.Behaviour));
			}
			for (int32 n = 0; n < 2 && Surface && Its.bDrawn && Mine; ++n)
			{
				Surface->SetMaterial(n, Mine);
			}
		}
		// (one for all columns of the same look: their drops are drawn together)
		USomaLiquidColumnDrops* const All = bThrowsDrops && !Now.Material ? USomaLiquidColumnDrops::Of(this) : nullptr;
		Drops = !bThrowsDrops ? nullptr : All ? All->Wears(*this, Now, Glow, GlowDeep) : Now.Material.Get();
		if (USomaFluidComponent* const Has = Loose.Get(); Has && Its.Kind != INDEX_NONE)
		{
			Has->SetLiquid(Its.Kind, SomaColumnLeavesNothing(Told, Drops));
		}
	}
	Its.How = FSomaColumnSheet::FHow::Of(Told.Behaviour, double(Pulls), double(Runs));
	Its.How.Throws = bThrowsDrops ? 1.0 : 0.0;
}

// ---- what it is told

void USomaLiquidColumnComponent::Wakes()
{
	// (at once: with the interval alone it would first wait out the one that it was sleeping by)
	if (GetComponentTickInterval() > 0.f)
	{
		SetComponentTickIntervalAndCooldown(0.f);
	}
	SetComponentTickEnabled(true);
}

void USomaLiquidColumnComponent::SetPoints(const TArray<FVector>& InPoints, bool bInWorld)
{
	Points = InPoints;
	if (bInWorld)
	{
		const FTransform In = Own();
		for (FVector& Each : Points)
		{
			Each = In.InverseTransformPosition(Each);
		}
	}
	bAlongSpline = false;
	Relay();
}

void USomaLiquidColumnComponent::Relay()
{
	State->bRelay = true;
	if (State->bStarted)
	{
		LaysOut();
		Wakes();
	}
}

void USomaLiquidColumnComponent::LetGo(FVector From, float Pace)
{
	FSomaColumnState& Its = *State;
	LaysOut();
	if (!Its.Sheet.IsLaid() || !Its.Sheet.IsKept())
	{
		return;
	}
	double Along = 0.0;
	Its.Sheet.GetPath().Nearest(Own().InverseTransformPosition(From), Along);
	Its.Sheet.LetsGo(Along, FMath::Max(double(Pace > 0.f ? Pace : LetsGoAt), 50.0));
	SetsPull();
	Wakes();
	OnLetsGo.Broadcast(this);
}

void USomaLiquidColumnComponent::FindsEnds(const AActor* Past, TArray<float>& Out) const
{
	const FSomaColumnSheet& Sheet = State->Sheet;
	const UWorld* const World = GetWorld();
	const FTransform In = Own();
	const int32 N = Sheet.Num();
	Out.Init(float(SomaColumnFallsAtMost), N);
	if (!World)
	{
		return;
	}
	TArray<FVector> At;
	TArray<int32> FromTop;
	FBox Round(ForceInit);
	for (int32 n = 0; n < N; ++n)
	{
		At.Add(In.TransformPosition(Sheet.MiddleAt(n)));
		FromTop.Add(n);
		Round += At[n];
	}
	FromTop.Sort([&At](int32 A, int32 B) { return At[A].Z > At[B].Z; });
	TArray<const USomaLiquidComponent*> Pools;
	for (TObjectIterator<USomaLiquidComponent> It; It; ++It)
	{
		if (It->GetWorld() == World && It->IsRegistered() && It->Bounds.GetBox().ExpandBy(10.0).IntersectXY(Round))
		{
			Pools.Add(*It);
		}
	}
	FCollisionObjectQueryParams Solid(ECC_WorldStatic);
	Solid.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams How(SCENE_QUERY_STAT(SomaColumnFalls), false);
	How.AddIgnoredActor(Past);
	// (from the highest place down: what is under one is under all that lie under it as well, up to there)
	struct FUnder
	{
		FVector At;
		double Ground;
	};
	TArray<FUnder> Known;
	for (const int32 n : FromTop)
	{
		const FUnder* const Has = Known.FindByPredicate([&](const FUnder& Each) { return FVector::DistSquaredXY(Each.At, At[n]) < FMath::Square(SomaColumnSameGround) && At[n].Z > Each.Ground; });
		double Ground = Has ? Has->Ground : At[n].Z - SomaColumnFallsAtMost;
		if (!Has)
		{
			// (what counts is what the loose drops of it would lie on: no trigger)
			TArray<FHitResult> Hits;
			World->LineTraceMultiByObjectType(Hits, At[n], FVector(At[n].X, At[n].Y, Ground), Solid, How);
			const FHitResult* const Hit = Hits.FindByPredicate([](const FHitResult& Each)
			{
				const UPrimitiveComponent* const Is = Each.GetComponent();
				return Is && Is->GetCollisionResponseToChannel(ECC_PhysicsBody) == ECR_Block && !Is->ComponentHasTag(USomaFluidComponent::PoursThroughTag);
			});
			if (Hit && Hit->bStartPenetrating)
			{
				Out[n] = -1.f;
				continue;
			}
			Ground = Hit ? Hit->ImpactPoint.Z : Ground;
			for (const USomaLiquidComponent* const Pool : Pools)
			{
				if (const double Level = Pool->IsOver(At[n]) ? double(Pool->GetSurfaceHeight(At[n])) : Ground; Level > Ground && Level < At[n].Z)
				{
					Ground = Level;
				}
			}
			Known.Add({ At[n], Ground });
		}
		Out[n] = float(At[n].Z - Ground);
	}
}

void USomaLiquidColumnComponent::FallDown(const AActor* Past)
{
	LetsFall(FVector::ZeroVector, 0.0, Past);
}

void USomaLiquidColumnComponent::FallDownFrom(FVector From, float Pace, const AActor* Past)
{
	LetsFall(From, FMath::Max(double(Pace > 0.f ? Pace : LetsGoAt), 50.0), Past);
}

void USomaLiquidColumnComponent::LetsFall(const FVector& From, double Pace, const AActor* Past)
{
	FSomaColumnState& Its = *State;
	const FVector Weight(0.0, 0.0, GetWorld() ? double(GetWorld()->GetGravityZ()) : 0.0);
	if (Weight.Z > -10.0)
	{
		// (nothing takes it down there)
		LetGo(Pace > 0.0 ? From : GetComponentLocation(), float(Pace));
		return;
	}
	LaysOut();
	if (!Its.Sheet.IsLaid() || !Its.Sheet.IsKept())
	{
		return;
	}
	Resolves();
	TArray<float> Ends;
	FindsEnds(Past, Ends);
	float Furthest = 0.f;
	for (const float Each : Ends)
	{
		Furthest = FMath::Max(Furthest, Each);
	}
	const FTransform In = Own();
	// (a thick liquid is drawn into threads, and hardly tears)
	double Along = 0.0;
	Pace > 0.0 ? void(Its.Sheet.GetPath().Nearest(In.InverseTransformPosition(From), Along)) : void();
	Its.Sheet.FallsDown(In.InverseTransformVectorNoScale(Weight), MoveTemp(Ends), 0.35 + 0.65 * double(SomaColumnLively(Told.Behaviour)), Its.How, Along, Pace);
	// Somebody may stand anywhere under it
	const FVector Down = In.InverseTransformVectorNoScale(FVector(0.0, 0.0, -double(Furthest)));
	Its.Round += Its.Round.ShiftBy(Down);
	for (FSomaColumnBodies::FBoxed& Each : Its.Boxes)
	{
		FBox All = FBox(-Each.Half, Each.Half).TransformBy(Each.In);
		All += All.ShiftBy(Down);
		Each.In = FTransform(All.GetCenter());
		Each.Half = All.GetExtent();
	}
	Its.LooksAgain = 0.0;
	Its.bRelay = Its.bFell = true;
	SetsPull();
	Wakes();
	OnLetsGo.Broadcast(this);
}

bool USomaLiquidColumnComponent::IsFalling() const
{
	return State->Sheet.IsFalling();
}

void USomaLiquidColumnComponent::Fill(bool bAtOnce)
{
	LaysOut();
	State->Sheet.Comes(double(FillsAt), bAtOnce, bFillsFromBoth);
	// (what was falling goes by the path again, wherever that is now)
	State->bFell = false;
	LaysOut();
	// (Filled at once, the sheet is at rest, and TickComponent draws nothing that rests. But the mesh may still show the column half gone.)
	State->bTurned |= bAtOnce;
	SetsPull();
	Wakes();
}

void USomaLiquidColumnComponent::Empty()
{
	FSomaColumnState& Its = *State;
	LaysOut();
	if (!Its.Sheet.IsLaid())
	{
		return;
	}
	if (Its.Sheet.IsFalling())
	{
		Its.Sheet.Vanishes();
	}
	Its.Sheet.LetsGo(0.0, 0.0);
	Its.Sheet.Steps(0.001, {}, Its.How, [&Its] { return double(Its.Chance.FRand()); });
	if (USomaFluidComponent* const Has = Loose.Get(); Has && Its.Kind != INDEX_NONE)
	{
		const int32 Kind = Its.Kind;
		Has->TakeWhere([Kind](int32 Is, const FVector&, const FVector&, bool) { return Is == Kind; });
	}
	SetsPull();
	Wakes();
}

UMaterialInstanceDynamic* USomaLiquidColumnComponent::MakesLooks(const FSomaLiquidLook& First)
{
	FSomaColumnState& Its = *State;
	Its.bBothLooks = false;
	if (!bSecondLook)
	{
		return SomaColumnLooks(this, ESomaLiquidSurface::Column, First, Glow, GlowDeep);
	}
	// (a metal is solid, and has a material of its own)
	const UMaterialInterface* const Both = USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::ColumnTwoLooks);
	Its.bBothLooks = Both && Both != USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Column) && First.Metal <= 0.5f && SecondLook.Metal <= 0.5f;
	if (!Its.bBothLooks)
	{
		return Its.bSecond ? SomaColumnLooks(this, ESomaLiquidSurface::Column, SecondLook, SecondGlow, SecondGlowDeep) : SomaColumnLooks(this, ESomaLiquidSurface::Column, First, Glow, GlowDeep);
	}
	UMaterialInstanceDynamic* const Made = SomaColumnLooks(this, ESomaLiquidSurface::ColumnTwoLooks, First, Glow, GlowDeep);
	if (Made)
	{
		USomaLiquidMaterials::ApplySecondLook(Made, SecondLook);
		Made->SetVectorParameterValue(TEXT("SecondLitIn"), SecondGlow);
		Made->SetScalarParameterValue(TEXT("SecondLitDeep"), SecondGlowDeep);
	}
	return Made;
}

void USomaLiquidColumnComponent::TakesSecondLook(FVector From, float Pace)
{
	FSomaColumnState& Its = *State;
	if (!bSecondLook || Its.bSecondAll)
	{
		return;
	}
	LaysOut();
	if (!Its.bSecond)
	{
		double Along = 0.0;
		if (Its.Sheet.IsLaid())
		{
			const FSomaColumnPath& Path = Its.Sheet.GetPath();
			Path.Nearest(Own().InverseTransformPosition(From), Along);
			Along /= FMath::Max(Path.Long, 1.0);
		}
		Its.bSecond = true;
		Its.SecondFrom = Along;
		Its.SecondRan = 0.0;
		// (no material for both: read anew, for the other look)
		bTold &= Its.bBothLooks;
	}
	Its.SecondPace = double(Pace);
	Its.bSecondAll = Pace <= 0.f;
	Its.bStale = true;
	Wakes();
}

void USomaLiquidColumnComponent::TakesFirstLook()
{
	FSomaColumnState& Its = *State;
	if (Its.bSecond)
	{
		Its.bSecond = Its.bSecondAll = false;
		Its.SecondRan = 0.0;
		Its.bStale = true;
		bTold &= Its.bBothLooks;
		Wakes();
	}
}

float USomaLiquidColumnComponent::GetSecondLook() const
{
	const FSomaColumnState& Its = *State;
	if (!Its.bSecond || Its.bSecondAll || !Its.Sheet.IsLaid())
	{
		return Its.bSecondAll ? 1.f : 0.f;
	}
	const double Long = FMath::Max(Its.Sheet.GetPath().Long, 1.0), Ran = FMath::Max(Its.SecondRan - 0.5 * double(SecondLookOver), 0.0);
	return float(FMath::Clamp(bRing ? 2.0 * Ran / Long : (FMath::Min(Ran, Its.SecondFrom * Long) + FMath::Min(Ran, (1.0 - Its.SecondFrom) * Long)) / Long, 0.0, 1.0));
}

void USomaLiquidColumnComponent::Stir(FVector At, FVector Velocity, float Swells, float Over)
{
	FSomaColumnState& Its = *State;
	LaysOut();
	if (!Its.Sheet.IsLaid())
	{
		return;
	}
	const FTransform In = Own();
	double Along = 0.0;
	Its.Sheet.GetPath().Nearest(In.InverseTransformPosition(At), Along);
	Its.Sheet.Strikes(Along, In.InverseTransformVectorNoScale(Velocity), double(Swells), double(Over));
	Wakes();
}

// ---- what it says

bool USomaLiquidColumnComponent::IsWhole() const
{
	return State->Sheet.IsLaid() && State->Sheet.IsWhole();
}

float USomaLiquidColumnComponent::GetFilled() const
{
	return State->Sheet.IsLaid() ? float(State->Sheet.GetFilled()) : 0.f;
}

float USomaLiquidColumnComponent::GetDistance(FVector At, float& OutAlong) const
{
	double Along = 0.0;
	const double Is = State->Sheet.OffFrom(Own().InverseTransformPosition(At), Along);
	OutAlong = float(Along);
	return float(Is);
}

float USomaLiquidColumnComponent::GetLength() const
{
	return State->Sheet.IsLaid() ? float(State->Sheet.GetPath().Long) : 0.f;
}

FVector USomaLiquidColumnComponent::GetPlaceAt(float Along, FVector& OutDirection, float& OutRadius) const
{
	if (!State->Sheet.IsLaid())
	{
		OutDirection = GetForwardVector();
		OutRadius = Radius;
		return GetComponentLocation();
	}
	const FSomaColumnPath::FPlace Is = State->Sheet.GetPath().Of(double(Along));
	const FTransform In = Own();
	OutDirection = In.TransformVectorNoScale(Is.Along);
	OutRadius = float(Is.Wide);
	return In.TransformPosition(Is.At);
}

FVector USomaLiquidColumnComponent::GetLiquidAt(float Along, FVector& OutVelocity, float& OutRadius) const
{
	const FSomaColumnSheet& Sheet = State->Sheet;
	OutVelocity = FVector::ZeroVector;
	OutRadius = 0.f;
	if (!Sheet.IsLaid())
	{
		return GetComponentLocation();
	}
	const double At = double(Along) / Sheet.GetPath().Step;
	const int32 One = Sheet.GetPath().Wraps(FMath::FloorToInt32(At)), Two = Sheet.GetPath().Wraps(FMath::FloorToInt32(At) + 1);
	const double Share = At - FMath::FloorToDouble(At);
	const FTransform In = Own();
	OutVelocity = In.TransformVectorNoScale(FMath::Lerp(Sheet.VelocityAt(One), Sheet.VelocityAt(Two), Share));
	OutRadius = float(FMath::Lerp(Sheet.WideAt(One), Sheet.WideAt(Two), Share) * Sheet.GetPath().CapAt(double(Along)));
	return In.TransformPosition(FMath::Lerp(Sheet.MiddleAt(One), Sheet.MiddleAt(Two), Share));
}

// ---- who is there

bool USomaLiquidColumnComponent::Gathers(double Dt)
{
	FSomaColumnState& Its = *State;
	// (liquid that is being pulled after its path lies outside of the box round it)
	const double Lags = 0.1 * Its.Sheet.GetFastest();
	const bool bNear = Its.Near.Gathers(Own(), Dt, Its.Clock, SomaColumnFar, 15.0, [&Its, Lags](const FVector& P) { return FMath::Sqrt(Its.Round.ComputeSquaredDistanceToPoint(P)) - Lags; }, Its.Bodies);
	Its.Rods.Reset();
	for (const FSomaColumnBodies::FRod& Each : Its.Bodies)
	{
		FSomaColumnSheet::FRod& Rod = Its.Rods.AddDefaulted_GetRef();
		Rod.A = Each.A;
		Rod.B = Each.B;
		Rod.GoesA = Each.GoesA;
		Rod.GoesB = Each.GoesB;
		Rod.Radius = Each.Radius;
	}
	return bNear;
}

// ---- its drops

bool USomaLiquidColumnComponent::MakesLoose()
{
	FSomaColumnState& Its = *State;
	if (!Loose.IsValid() || !Loose->IsRegistered())
	{
		USomaLiquidColumnDrops* const All = bThrowsDrops ? USomaLiquidColumnDrops::Of(this) : nullptr;
		Loose = All ? All->Joins(*this, DropSize) : nullptr;
		Its.Kind = Its.Pull = INDEX_NONE;
	}
	USomaFluidComponent* const Has = Loose.Get();
	if (Has && Its.Kind == INDEX_NONE)
	{
		const FSomaLiquid Is = SomaColumnLeavesNothing(Told, Drops);
		Its.Kind = Has->AddApart(Has->AddLiquidOf(Is), Is);
		if (Its.Kind != INDEX_NONE)
		{
			USomaLiquidColumnDrops::Of(this)->Tells(*this, *Has, Its.Kind, [this](const FVector& At, const FVector& Going, double Dt) { return Catches(At, Going, Dt); });
			SetsPull();
		}
	}
	return Has && Its.Kind != INDEX_NONE;
}

void USomaLiquidColumnComponent::SetsPull()
{
	FSomaColumnState& Its = *State;
	USomaFluidComponent* const Has = Loose.Get();
	if (!Has || Its.Kind == INDEX_NONE || !Its.Sheet.IsLaid())
	{
		return;
	}
	FSomaFluidPull Pull;
	Pull.SetOnNone();
	if (Its.Sheet.IsKept())
	{
		Pull.SetOn(Its.Kind);
	}
	// (Of the same strength at any distance: what it is worth is never what bounds it. Within its reach it takes the place of the world's gravity.)
	Pull.Worth = 1.e6f;
	Pull.Most = Pulls;
	Pull.Drag = 0.f;
	Pull.Carries = 1.f;
	// (Catches takes the drops back, and what it can't reach dries up: neither is done to what a pull holds)
	Pull.bHolds = false;
	Pull.Loses = FMath::Max(Reach / FMath::Max(Radius, 0.5f), 2.f);
	const FTransform In = Own();
	for (int32 n = 0; n + 1 < Its.Coarse.Num(); ++n)
	{
		FSomaFluidPull::FRod& Rod = Pull.Rods.AddDefaulted_GetRef();
		Rod.A = FVector3f(In.TransformPosition(Its.Coarse[n]));
		Rod.B = FVector3f(In.TransformPosition(Its.Coarse[n + 1]));
		Rod.WideA = Rod.WideB = FMath::Max(Radius, 0.5f);
	}
	if (Its.Pull == INDEX_NONE)
	{
		Its.Pull = Has->AddPull(Pull);
	}
	else
	{
		Has->SetPull(Its.Pull, Pull);
	}
}

void USomaLiquidColumnComponent::Throws(double From, double Dt)
{
	FSomaColumnState& Its = *State;
	// (for whom would it splash round somebody who lies in it, once every player is somewhere else? What lets go falls all the same.)
	if (!bThrowsDrops || Its.Sheet.GetThrown().Num() == 0 || (Its.Sheet.IsKept() && !IsSeen()) || !MakesLoose())
	{
		return;
	}
	USomaFluidComponent* const To = Loose.Get();
	const FTransform In = Own();
	const FSomaColumnPath& Path = Its.Sheet.GetPath();
	TArray<FSomaColumnSheet::FThrown> Leaves;
	Leaves.Reserve(Its.Sheet.GetThrown().Num());
	for (const FSomaColumnSheet::FThrown& Each : Its.Sheet.GetThrown())
	{
		const double Along = double(Each.Place) * Path.Step;
		if (Path.bRing || ((Path.bOpenFirst || Along > SomaColumnEnds) && (Path.bOpenLast || Along < Path.Long - SomaColumnEnds)))
		{
			Leaves.Add(Each);
		}
	}
	// (all of a column that lets go is there once: only what is struck out of it is to look like more than it is)
	const double Times = Its.Sheet.IsKept() ? double(Splashes) : FMath::Clamp(double(Falls), 0.0, 1.0);
	const int32 Before = Its.Threw;
	// (where a column strikes something as it falls there are many at once: they hold together in strands, or they would be a cloud of dust)
	Its.Maker.Falls = Its.bFell ? 980.0 : 0.0;
	Its.Maker.Seconds = Dt;
	Its.Maker.Makes(Leaves, double(DropSize), Times, Its.Clock, [&Its] { return double(Its.Chance.FRand()); }, [&](const FVector& At, const FVector& Goes, double When)
	{
		// (it leaves so long after the frame's beginning, and the drops' own steps let it go then)
		const double In2 = From + Dt * When;
		const FVector Going = In.TransformVectorNoScale(Goes);
		Its.Threw += To->AddParticle(Its.Kind, In.TransformPosition(At) - Going * In2, Going, float(In2)) ? 1 : 0;
	});
	if (Its.Threw != Before)
	{
		To->SetComponentTickEnabled(true);
		Its.DropsUntil = Its.Clock + 4.0;
	}
}

bool USomaLiquidColumnComponent::Catches(const FVector& At, const FVector& Going, double Dt)
{
	FSomaColumnState& Its = *State;
	if (!Its.Sheet.IsKept())
	{
		return false;
	}
	const FTransform In = Own();
	const FVector Is = In.InverseTransformPosition(At);
	const double Went = Going.Size() * Dt + 3.0 * double(Radius) + 0.1 * Its.Sheet.GetFastest();
	if (Its.Round.ComputeSquaredDistanceToPoint(Is) > Went * Went)
	{
		return false;
	}
	const bool bTakes = Its.Sheet.Takes(Is, In.InverseTransformVectorNoScale(Going), FMath::Cube(double(DropSize)) / FMath::Max(double(Splashes), 1.0), Dt);
	Its.Took += bTakes ? 1 : 0;
	return bTakes;
}

// ---- its picture

double USomaLiquidColumnComponent::SeenFrom() const
{
	const UWorld* const World = GetWorld();
	double Nearest = -1.0;
	if (!Surface || !World || !FApp::CanEverRender() || !Surface->WasRecentlyRendered(0.4f))
	{
		return Nearest;
	}
	const FTransform In = Own();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (const APlayerController* const Player = It->Get(); Player && Player->PlayerCameraManager)
		{
			const double Is = FMath::Sqrt(State->Round.ComputeSquaredDistanceToPoint(In.InverseTransformPosition(Player->PlayerCameraManager->GetCameraLocation())));
			Nearest = Nearest < 0.0 ? Is : FMath::Min(Nearest, Is);
		}
	}
	return Nearest;
}

bool USomaLiquidColumnComponent::IsSeen() const
{
	return !FApp::CanEverRender() || SeenFrom() >= 0.0;
}

void USomaLiquidColumnComponent::Draws(bool bCoarse)
{
	AActor* const Has = GetOwner();
	FSomaColumnState& Its = *State;
	if (!Has || !Its.Sheet.IsLaid() || !FApp::CanEverRender())
	{
		return;
	}
	if (!Surface)
	{
		Surface = NewObject<USomaPlainMeshComponent>(Has);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCastShadow(false);
		Surface->SetUsingAbsoluteScale(true);
		Surface->SetupAttachment(this);
		Surface->RegisterComponent();
	}
	const bool bThere = Its.Sheet.GetFilled() > 0.0 && IsVisible();
	if (Surface->GetVisibleFlag() != bThere)
	{
		Surface->SetVisibility(bThere);
	}
	const int32 Which = bCoarse ? 1 : 0;
	const TArray<FVector2D> None;
	for (int32 n = 0; n < 2; ++n)
	{
		// (both are made at once, so that the first touch makes nothing anew)
		FSomaColumnState::FDrawn& Is = Its.Drawn[n];
		if (Its.bDrawn && n != Which)
		{
			continue;
		}
		if (Its.bDrawn && Is.bBehind)
		{
			Is.Mesh.Follows(Its.Sheet.GetPath());
		}
		Is.bBehind = false;
		// (a strand of honey has a few long beads at the most)
		Its.Sheet.Shows(Is.Mesh, Its.Ruffles, Its.Clock, double(Runs), double(Ruffles) * (0.3 + 0.7 * double(SomaColumnLively(Told.Behaviour))));
		const int32 Num = Is.Mesh.Corners.Num(), Across = Is.Mesh.GetRound() + 1;
		// (for the material: how much liquid lies behind each point of the surface (cm) and how far the column is off its line there, as a share of its radius; and where on the column that is)
		Is.Pictures.SetNumUninitialized(Num);
		for (int32 Ring = 0, k = 0; Ring < Is.Mesh.GetRings(); ++Ring)
		{
			const FVector2D Said(2.0 * double(Is.Mesh.Wides[Ring]), FMath::Clamp(0.5 * double(Is.Mesh.Off[Ring].Size()) / FMath::Max(double(Radius), 0.5) - 0.15, 0.0, 1.0));
			for (int32 j = 0; j < Across; ++j, ++k)
			{
				Is.Pictures[k] = Said;
			}
		}
		if (!Its.bDrawn || Is.bTurned)
		{
			Is.Along.SetNum(Num);
			Is.Places.SetNumUninitialized(Num);
			for (int32 k = 0; k < Num; ++k)
			{
				Is.Along[k] = FProcMeshTangent(Is.Mesh.DirectionOf(k / Across), false);
				Is.Places[k] = FVector2D(Is.Mesh.AlongOf(k / Across), UE_DOUBLE_TWO_PI * double(k % Across) / double(Across - 1));
			}
		}
		// (how much of its first look each of its rings has, for the material: told as it changes)
		const double Ran = !Its.bSecond ? 0.0 : Its.bSecondAll ? -1.0 : Its.SecondRan;
		const bool bSays = !Its.bDrawn || Is.Says.Num() != Num || Is.Ran != Ran || (Is.bTurned && Ran > 0.0);
		if (bSays)
		{
			const FSomaColumnPath& Path = Its.Sheet.GetPath();
			Is.Ran = Ran;
			Is.Says.SetNumUninitialized(Num);
			for (int32 Ring = 0, k = 0; Ring < Is.Mesh.GetRings(); ++Ring)
			{
				const FColor First(uint8(FMath::RoundToInt32(255.0 * Its.FirstAt(Is.Mesh.AlongOf(Ring), Path.Long, Path.bRing, double(SecondLookOver)))), 255, 255, 255);
				for (int32 j = 0; j < Across; ++j, ++k)
				{
					Is.Says[k] = First;
				}
			}
		}
		if (!Its.bDrawn)
		{
			Surface->CreateMeshSection(n, Is.Mesh.Corners, Is.Mesh.Triangles, Is.Mesh.Normals, Is.Pictures, Is.Places, None, None, Is.Says, Is.Along, false);
			Surface->SetMeshSectionVisible(n, n == Which);
			if (UMaterialInterface* const In = Material ? Material.Get() : static_cast<UMaterialInterface*>(Mine.Get()))
			{
				Surface->SetMaterial(n, In);
			}
		}
		else
		{
			const bool bAll = Is.bTurned;
			Surface->UpdateMeshSection(n, Is.Mesh.Corners, Is.Mesh.Normals, Is.Pictures, bAll ? Is.Places : None, None, None, bSays ? Is.Says : TArray<FColor>(), bAll ? Is.Along : TArray<FProcMeshTangent>());
		}
		Is.bTurned = false;
	}
	if (Its.bDrawn && Its.Shown != Which)
	{
		Surface->SetMeshSectionVisible(Which, true);
		Surface->SetMeshSectionVisible(1 - Which, false);
	}
	Its.Shown = Which;
	Its.bDrawn = true;
	Its.bTurned = false;
}

// ---- its time

void USomaLiquidColumnComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (DeltaTime <= 0.f)
	{
		return;
	}
	const double Began = FPlatformTime::Seconds();
	// (whoever is told of something at the end may take this away)
	const TSharedPtr<FSomaColumnState> Lasts = State;
	FSomaColumnState& Its = *Lasts;
	LaysOut();
	Resolves();
	if (!Its.Sheet.IsLaid())
	{
		SetComponentTickEnabled(false);
		return;
	}
	// (after a rest its first step is a frame long, and not as long as the rest was)
	const double Dt = FMath::Min(double(DeltaTime), 0.05);
	Its.Clock += double(DeltaTime);
	Its.Sheet.Begins(double(DeltaTime));
	bool bNear = false;
	const bool bTouches = bParts && (Its.Sheet.IsKept() || Its.Sheet.IsFalling());
	if (bParts && Its.Clock >= Its.LooksAgain)
	{
		Its.LooksAgain = Its.Clock + SomaColumnLooksIn;
		Its.Near.Looks(*this, Own(), Its.Boxes, SomaColumnFar, Its.Clock);
	}
	if (Its.Near.Who.Num() > 0)
	{
		bNear = Gathers(Dt);
	}

	// Steps short enough for no limb to pass through the column between two of them
	double Fewest = Dt / SomaColumnStep;
	const double Wide = FMath::Max(double(Radius), 0.5);
	for (const FSomaColumnSheet::FRod& Rod : Its.Rods)
	{
		Fewest = FMath::Max(Fewest, (FMath::Sqrt(FMath::Max(Rod.GoesA.SizeSquared(), Rod.GoesB.SizeSquared())) + Its.Sheet.GetFastest()) * Dt / (0.8 * (Rod.Radius + Wide)));
	}
	const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Fewest - 0.05), 1, SomaColumnMostSteps);
	const double Each = Dt / double(Steps);
	TArray<FSomaColumnTouch, TInlineAllocator<2>> Told2;
	bool bLets = false;
	FVector LetsFrom = FVector::ZeroVector;
	const FTransform In = Own();
	// (for each of Near.Who: where in the world the column runs round them in this frame)
	const bool bWashesNow = bWashes && Told.Behaviour.bRinses && Its.Washes.IsDue(Its.Clock);
	TArray<FBox, TInlineAllocator<4>> RunsRound;
	RunsRound.Init(FBox(ForceInit), bWashesNow ? Its.Near.Who.Num() : 0);
	for (int32 n = 0; n < Steps; ++n)
	{
		const double Ago = Each * double(Steps - 1 - n);
		Its.Shifted.Reset();
		if (bTouches)
		{
			for (const FSomaColumnSheet::FRod& Rod : Its.Rods)
			{
				FSomaColumnSheet::FRod& Then = Its.Shifted.Add_GetRef(Rod);
				Then.A -= Rod.GoesA * Ago;
				Then.B -= Rod.GoesB * Ago;
			}
		}
		if (Its.Sheet.IsStill() && Its.Shifted.Num() == 0)
		{
			break;
		}
		Its.Sheet.Steps(Each, Its.Shifted, Its.How, [&Its] { return double(Its.Chance.FRand()); });
		Throws(Each * double(n), Each);
		for (const FSomaColumnSheet::FTouch& Touch : Its.Sheet.GetTouches())
		{
			const FSomaColumnBodies::FRod& Of = Its.Bodies[Touch.Rod];
			FSomaColumnBodies::FWho& Whose = Its.Near.Who[Of.Whose];
			const bool bNew = Its.Clock - Whose.Touched > double(TouchesAgainIn);
			const FBox Round = FBox::BuildAABB(In.TransformPosition(Touch.At), FVector(Of.Radius, Of.Radius, 0.0));
			Whose.Touched = Its.Clock;
			Whose.Ran = bNew ? FBox(ForceInit) : Whose.Ran;
			Whose.RunsRound(Round);
			if (RunsRound.IsValidIndex(Of.Whose))
			{
				RunsRound[Of.Whose] += Round;
			}
			if (!bNew)
			{
				continue;
			}
			Whose.Since = Its.Clock;
			FSomaColumnTouch& Is = Told2.AddDefaulted_GetRef();
			Its.Near.Names(Of, Is);
			Is.Along = float(Touch.Along);
			Is.At = In.TransformPosition(Touch.At);
			Is.Going = In.TransformVectorNoScale((Its.Shifted[Touch.Rod].GoesA + Its.Shifted[Touch.Rod].GoesB) * 0.5);
			Is.Flowing = In.TransformVectorNoScale(Touch.Goes);
			if (bLetsGoWhenTouched && !bLets && Its.Sheet.IsKept())
			{
				bLets = true;
				LetsFrom = Is.At;
			}
		}
	}
	const float WashTakes = bWashesNow ? Its.Washes.Takes(Its.Clock, WashesBy) : 0.f;
	const double RunsOn = bWashes && Told.Behaviour.bRinses ? double(RunsOnFor) * FMath::Clamp((2.0 * Wide - SomaColumnRunsOnOver) / (SomaColumnRunsOnAllAt - SomaColumnRunsOnOver), 0.0, 1.0) : 0.0;
	bool bRunsOn = false;
	for (int32 n = 0; n < Its.Near.Who.Num(); ++n)
	{
		FSomaColumnBodies::FWho& Whose = Its.Near.Who[n];
		// (out of the column, the body has the water on it for a while, wherever it goes)
		const bool bOut = Whose.HasRunning(Its.Clock, RunsOn);
		if (bOut)
		{
			bRunsOn = true;
			Whose.Seen = Its.Clock;
		}
		AActor* const Is = bWashesNow && (bOut || RunsRound[n].IsValid) ? Whose.HasSkin() : nullptr;
		if (!Is)
		{
			continue;
		}
		// The water parts round the limbs that it meets, and runs down the body from there
		FSomaLiquidWash By = FSomaColumnWashes::RunsDown(bOut ? Whose.RanRound() : RunsRound[n], Its.Clock - Whose.Since, Wide + 2.0);
		By.Takes = WashTakes;
		Its.Washes.Add(Is, By, Its.Clock);
	}
	const bool bMoves = !Its.Sheet.IsStill();
	const bool bRunsOver = Its.bSecond && !Its.bSecondAll;
	if (bRunsOver)
	{
		// (its second look runs on, until the end that is furthest from where it began has it)
		const double Long = Its.Sheet.GetPath().Long, Furthest = bRing ? 0.5 * Long : FMath::Max(Its.SecondFrom, 1.0 - Its.SecondFrom) * Long;
		Its.SecondRan += Its.SecondPace * FMath::Min(double(DeltaTime), 0.25);
		Its.bSecondAll = Its.SecondRan >= Furthest + FMath::Max(double(SecondLookOver), 0.1);
		Its.bStale = true;
	}
	const double From = SeenFrom();
	const bool bRuffles = Ruffles > 0.f && Its.Sheet.GetFilled() > 0.0 && From >= 0.0 && From < double(RufflesFor);
	Its.bStale |= bMoves || bRuffles || !Its.bDrawn || Its.bTurned || (Surface && Surface->GetVisibleFlag() != (Its.Sheet.GetFilled() > 0.0 && IsVisible()));
	if (Its.bStale && (From >= 0.0 || Its.bTurned || !Its.Sheet.IsKept() || !Its.bDrawn || Its.Clock >= Its.DrawsAgain))
	{
		// (Out of sight only now and then, for it to be known where it is and come into sight there. One whose path moves, or that falls, may swing into the picture at any moment.)
		Draws(!bMoves || From < 0.0 || From > SomaColumnFineFor * Wide);
		Its.bStale = false;
		Its.DrawsAgain = Its.Clock + SomaColumnLooksIn;
	}
	const bool bWhole = Its.Sheet.IsWhole(), bNowWhole = bWhole && !Its.bWasWhole;
	Its.bWasWhole = Its.Sheet.IsKept() && (bWhole || Its.bWasWhole);
	CostMs = FMath::Lerp(CostMs, float((FPlatformTime::Seconds() - Began) * 1000.0), CostMs > 0.f ? 0.05f : 1.f);
	if (CVarSomaColumnTrace.GetValueOnGameThread() > 0 && FMath::FloorToInt64(Its.Clock) != FMath::FloorToInt64(Its.Clock - double(DeltaTime)))
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("column %s of %s: %.0f cm, %d places, %d corners, %s%s, threw %d drops and took %d back, %.3f ms"), *GetName(), *GetNameSafe(GetOwner()), double(GetLength()), Its.Sheet.Num(), Its.Drawn[Its.Shown].Mesh.Corners.Num(),
			bMoves ? TEXT("moves") : bRuffles ? TEXT("ruffles alone") : TEXT("rests"), bNear ? TEXT(", somebody near") : TEXT(""), Its.Threw, Its.Took, CostMs);
		Its.Threw = Its.Took = 0;
	}
	if (bMoves || bNear || bRunsOn || bRuffles || bRunsOver || Its.bStale || Its.Clock < Its.DropsUntil)
	{
		SetComponentTickInterval(0.f);
	}
	else if (bParts || (Ruffles > 0.f && FApp::CanEverRender()))
	{
		SetComponentTickInterval(float(SomaColumnLooksIn));
	}
	else
	{
		SetComponentTickEnabled(false);
	}

	// Last of all: whoever hears of it may take the component away
	if (!Its.Washes.Gives(Told, [this, &Lasts] { return State == Lasts && IsRegistered(); }))
	{
		return;
	}
	for (const FSomaColumnTouch& Is : Told2)
	{
		OnTouched.Broadcast(this, Is);
		if (State != Lasts || !IsRegistered())
		{
			return;
		}
	}
	if (bLets && Its.Sheet.IsKept())
	{
		LetGo(LetsFrom);
	}
	if (bNowWhole && IsRegistered())
	{
		OnWhole.Broadcast(this);
	}
}
