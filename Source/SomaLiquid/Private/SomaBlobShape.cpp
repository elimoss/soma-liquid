#include "SomaBlobShape.h"

#include "Misc/App.h"
#include "SomaFluidSolver.h"
#include "SomaFluidState.h"
#include "SomaFluidSurface.h"
#include "SomaFluidSurfaceComponent.h"
#include "SomaLiquidLog.h"

int32 FSomaBlobShape::DropsIn(float Volume, float Spacing)
{
	return FMath::Max(FMath::RoundToInt32(Volume / FMath::Cube(FMath::Max(Spacing, 0.05f))), 8);
}

float FSomaBlobShape::RadiusOf(int32 Drops, float Spacing)
{
	return Spacing * FMath::Pow(0.75f * float(Drops) / UE_PI, 1.f / 3.f);
}

/** So many places on a grid, a spacing apart: those that are nearest to a middle, and no more than so many steps to the side of it. Up: from the first layer of them to the last (steps), and how high the middle is over their nought (cm). */
static void SomaBlobPlaces(int32 Drops, float Spacing, int32 Side, float First, int32 Layers, float Over, TArray<FVector3f>& Out)
{
	struct FPlace
	{
		FVector3f At;
		float Off;
	};
	TArray<FPlace> Places;
	Places.Reserve(FMath::Square(2 * Side + 1) * Layers);
	for (int32 z = 0; z < Layers; ++z)
	{
		for (int32 y = -Side; y <= Side; ++y)
		{
			for (int32 x = -Side; x <= Side; ++x)
			{
				const FVector3f At(float(x) * Spacing, float(y) * Spacing, (First + float(z)) * Spacing);
				Places.Add({ At, At.X * At.X + At.Y * At.Y + FMath::Square(At.Z - Over) });
			}
		}
	}
	Places.StableSort([](const FPlace& A, const FPlace& B) { return A.Off < B.Off; });
	Out.Reset(Drops);
	for (int32 n = 0; n < FMath::Min(Drops, Places.Num()); ++n)
	{
		Out.Add(Places[n].At);
	}
}

void FSomaBlobShape::Ball(int32 Drops, float Spacing, TArray<FVector3f>& Out)
{
	// (as an orb is: USomaFluidComponent::Pour)
	const int32 Side = FMath::CeilToInt32(RadiusOf(Drops, 1.f)) + 1;
	SomaBlobPlaces(Drops, Spacing, Side, float(-Side), 2 * Side + 1, 0.f, Out);
}

FSomaFluidPull FSomaBlobShape::PullOf(float Radius, float Tight, float Weighs, int32 Kind)
{
	FSomaFluidPull Is;
	FSomaFluidPull::FRod& Rod = Is.Rods.AddDefaulted_GetRef();
	Rod.WideA = Rod.WideB = Radius;
	Is.Worth = 2.f * Tight * Weighs * Radius;
	Is.Most = 4.f * Tight * Weighs;
	Is.Drag = 0.f;
	Is.Loses = 3.f;
	Is.bToItsMiddle = true;
	Is.SetOnNone();
	Is.SetOn(Kind);
	return Is;
}

void FSomaBlobShape::Reckons(int32 Drops, float Tight, float Spacing)
{
	// Its weight and its skin's pull toward its own middle are together a pull toward a point under that. So it is a plain ball about that point, cut off by the floor. In radii of what it would be as a whole ball (LIQUID.md):
	const float Under = 0.25f / Tight, Cut = FMath::Sqrt(4.f / (3.f * Tight)), Root = FMath::Sqrt(16.f + Cut * Cut * Cut);
	const float High = FMath::Pow(Root + 4.f, 1.f / 3.f) - FMath::Pow(Root - 4.f, 1.f / 3.f), Over = 0.5f * (High - Cut / High);
	const float Out = Over > 0.f ? High - Over : FMath::Sqrt(Cut), Radius = RadiusOf(Drops, Spacing);
	SomaBlobPlaces(Drops, Spacing, FMath::CeilToInt32(Out * Radius / Spacing) + 2, 0.5f, FMath::CeilToInt32(High * Radius / Spacing) + 2, Over * Radius, Reckoned.At);
	Reckoned.Middle = (Over + Under) * Radius;
	Reckoned.Wide = Out * Radius;
	Reckoned.Top = High * Radius;
}

void FSomaBlobShape::Settles(float Tight, float Spacing, float Cell)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaBlobShape);
	const double Began = FPlatformTime::Seconds();
	const int32 Drops = Reckoned.At.Num();
	const float Radius = RadiusOf(Drops, Spacing);
	FSomaFluidSolver Sim;
	Sim.Spacing = Spacing;
	Sim.MostParticles = Drops;
	Sim.StepsASecond = Sim.FewestSteps();
	Sim.MostSteps = 2;
	Sim.Pulls.Add(PullOf(Radius, Tight, Sim.Gravity.Size(), 0));
	// How thick it is makes no difference to how it lies in the end, only to how soon: about so thick, its wobble dies down within one, and a quarter of a second does it. Nothing about it is sticky as long as it is whole, whatever is in it.
	FSomaFluidStuff& Stuff = Sim.Stuffs.AddDefaulted_GetRef();
	Stuff.Viscosity = 0.05f * FMath::Sqrt(Sim.Pulls[0].Most / Radius) * Radius * Radius;
	Stuff.Coheres = 0.3f;
	Stuff.Clings = Stuff.Stays = 0.f;
	Stuff.Wets = -1.f;
	// Each particle begins a hair beside its place on the grid: they are to lie as in a liquid, and not as in a crystal.
	FRandomStream Chance(7919);
	for (const FVector3f& Place : Reckoned.At)
	{
		const auto Beside = [&Chance, Spacing]() { return (Chance.GetFraction() - 0.5f) * 0.05f * Spacing; };
		const float X = Beside(), Y = Beside(), Z = Beside();
		Sim.Add(Place + FVector3f(X, Y, Z), FVector3f::ZeroVector, 0);
	}
	FSomaFluidPull::FRod& Rod = Sim.Pulls[0].Rods[0];
	Rod.A = Rod.B = FVector3f(0.f, 0.f, Reckoned.Middle);
	FSomaFluidSolids Solids;
	constexpr float Dt = 1.f / 60.f;
	FVector Middle = FVector::ZeroVector;
	double Left = 0.0;
	int32 Frames = 0;
	for (int32 Still = 0; Frames < 120 && Still < 6; ++Frames)
	{
		Solids.Reset();
		FSomaFluidSolids::FShape& Floor = Solids.Shapes.AddDefaulted_GetRef();
		Floor.Kind = FSomaFluidSolids::FShape::EKind::Box;
		Floor.Middle = FVector3f(0.f, 0.f, -10.f);
		Floor.Half = FVector3f(10.f * Radius, 10.f * Radius, 10.f);
		Floor.Round = Floor.Half.Size();
		Floor.Bounds = FBox3f(Floor.Middle - Floor.Half, Floor.Middle + Floor.Half);
		Solids.Sort(Sim.Reach(), Sim.LongestHop());
		Sim.Step(Dt, Solids);
		FVector Goes = FVector::ZeroVector;
		Middle = FVector::ZeroVector;
		Left = 0.0;
		const double Share = 1.0 / double(FMath::Max(Sim.Num(), 1));
		for (int32 i = 0; i < Sim.Num(); ++i)
		{
			Middle += FVector(Sim.At[i]) * Share;
			Goes += FVector(Sim.Going[i]) * Share;
			Left += double(Sim.Going[i].Size()) * Share;
		}
		Rod.GoesA = Rod.GoesB = FVector3f(Goes);
		Rod.A = Rod.B = FVector3f(Middle) + Rod.GoesA * Dt;
		Still = Left < 0.5 ? Still + 1 : 0;
	}
	// From the place on the floor that its middle is over.
	for (FVector3f& Its : Sim.At)
	{
		Its -= FVector3f(float(Middle.X), float(Middle.Y), 0.f);
		Settled.Wide = FMath::Max(Settled.Wide, FVector2f(Its.X, Its.Y).Size() + 0.5f * Spacing);
		Settled.Top = FMath::Max(Settled.Top, Its.Z + 0.5f * Spacing);
	}
	Settled.At = Sim.At;
	Settled.Middle = float(Middle.Z);
	// And its skin, as the liquid's is made each frame.
	Sim.Shape();
	FSomaFluidSurface Surface;
	Surface.CellSize = Cell;
	Surface.Build(Sim.Shaped, Sim.Layered, Sim.Kind, 0);
	const TSharedRef<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> Mesh = MakeShared<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe>();
	SomaFluidSkinMesh(Surface, *Mesh);
	Settled.Skin = Mesh;
	Settled.Box = Surface.Around.IsValid ? FBox(FVector(Surface.Around.Min), FVector(Surface.Around.Max)) : FBox(ForceInit);
	UE_LOG(LogSomaLiquid, Display, TEXT("a blob of %d particles of %.2f cm, %.2f tight, lies %.1f cm wide and %.1f high, its middle %.1f up (reckoned: %.1f, %.1f, %.1f): still after %.2f s (%.1f cm/s), found in %.0f ms"), Drops, Spacing, Tight,
		2.f * Settled.Wide, Settled.Top, Settled.Middle, 2.f * Reckoned.Wide, Reckoned.Top, Reckoned.Middle, float(Frames) * Dt, Left, 1000.0 * (FPlatformTime::Seconds() - Began));
}

/** A shape that is kept, by what it goes by. */
struct FSomaBlobShapeKept
{
	int32 Drops = 0;
	float Tight = 1.f;
	float Spacing = 0.f;
	float Cell = 0.f;
	TSharedRef<FSomaBlobShape, ESPMode::ThreadSafe> Is;
};

TSharedRef<FSomaBlobShape, ESPMode::ThreadSafe> FSomaBlobShape::Of(float Volume, float Tight, float Spacing, float Cell)
{
	check(IsInGameThread());
	// (never taken down: a task may still be at one of them as the program ends)
	static TArray<FSomaBlobShapeKept>& Kept = *new TArray<FSomaBlobShapeKept>();
	const int32 Drops = DropsIn(Volume, Spacing);
	const int32 Has = Kept.IndexOfByPredicate([&](const FSomaBlobShapeKept& Each)
	{
		return Each.Drops == Drops && FMath::IsNearlyEqual(Each.Tight, Tight, 1.e-4f) && FMath::IsNearlyEqual(Each.Spacing, Spacing, 1.e-4f) && FMath::IsNearlyEqual(Each.Cell, Cell, 1.e-4f);
	});
	if (Has != INDEX_NONE)
	{
		return Kept[Has].Is;
	}
	// (A few dozen that no blob has any more are kept, for the next that is of their size.)
	for (int32 n = 0; Kept.Num() >= 32 && n < Kept.Num(); ++n)
	{
		if (Kept[n].Is.IsUnique())
		{
			Kept.RemoveAt(n--);
		}
	}
	const TSharedRef<FSomaBlobShape, ESPMode::ThreadSafe> Made = MakeShared<FSomaBlobShape, ESPMode::ThreadSafe>();
	Made->Reckons(Drops, Tight, Spacing);
	Made->Found = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Made, Tight, Spacing, Cell]() { Made->Settles(Tight, Spacing, Cell); }, UE::Tasks::ETaskPriority::BackgroundNormal);
	Kept.Add({ Drops, Tight, Spacing, Cell, Made });
	return Made;
}

bool FSomaBlobShape::IsAtRest(bool bWait) const
{
	// (with a fixed time step, as in a test or a film, it is waited for in any case: the same run then gives the same result every time)
	return bWait || FApp::UseFixedTimeStep() ? Found.Wait() : Found.IsCompleted();
}
