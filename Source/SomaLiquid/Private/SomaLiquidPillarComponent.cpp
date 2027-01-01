#include "SomaLiquidPillarComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "SomaColumnBodies.h"
#include "SomaColumnCrown.h"
#include "SomaFluidComponent.h"
#include "SomaFluidPull.h"
#include "SomaLiquidAsset.h"
#include "SomaLiquidColumnDrops.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquidOutlineComponent.h"
#include "SomaLiquidPipelines.h"
#include "SomaPillarBubbles.h"
#include "SomaPillarSheet.h"
#include "SomaPlainMeshComponent.h"

static TAutoConsoleVariable<int32> CVarSomaPillarTrace(TEXT("soma.PillarTrace"), 0,
	TEXT("1: every wide column of liquid writes to the log once a second how far it reaches out, how many bubbles and drops of it there are, and what it takes of the game thread's time in a frame (ms, a mean over some 20 frames in which it ticked)."));

namespace
{
	/** With nothing to do, it looks so often (s) for bodies within so far of it (cm), and whether anybody sees it. */
	constexpr double SomaPillarLooksIn = 0.1, SomaPillarFar = 170.0;
	/** A step of its surface is never longer than this (s), and a frame has no more of them than so many. */
	constexpr double SomaPillarStep = 1.0 / 45.0;
	constexpr int32 SomaPillarMostSteps = 3;
	/** Its grid: points about the axis, and the distance between two rows (cm). */
	constexpr int32 SomaPillarRound = 96;
	constexpr double SomaPillarApart = 3.5;
	/** Liquid that spreads over a body is up to its full height over a part of that so long after it has come there (s), and falls off it within so long. */
	constexpr double SomaPillarRises = 0.13, SomaPillarFalls = 0.12;
	/** From further away than so many radii it is drawn with the coarse mesh, and with the coarsest. */
	constexpr double SomaPillarFineFor = 14.0, SomaPillarCoarseFor = 30.0;
	/** Nobody sees bubbles from further away than so many times their radius. */
	constexpr double SomaPillarBubblesFor = 1400.0;
	/** The view from within is laid over the picture of a camera that is no further from it than this (cm): as far as one gets in a frame or two. */
	constexpr double SomaPillarWithinFrom = 70.0;
	/** Closer to its surface than this (cm) an eye sees bubbles that are rounder. */
	constexpr double SomaPillarRoundFor = 220.0;
	/** How much closer its points lie on the side to which it reaches out far. */
	constexpr double SomaPillarCloser = 2.3;
	/** Its lamps' light falls off by this power of what is left of the way to where that ends (UPointLightComponent::LightFalloffExponent). */
	constexpr float SomaPillarShinesOff = 2.f;
	/** A swirl in it turns a line of sight by so much at the most (radians). By more the light behind it is torn into rings, and those are a shape. */
	constexpr float SomaPillarBends = 0.5f;
	/** Its bubbles drag its short waves up with them so fast (cm/s). */
	constexpr float SomaPillarRuns = 9.f;
	/** What others have of it (MakePart) gives off light of its own from right beside the side on: at so many times the distances from which its own arms do. */
	constexpr float SomaPillarPartsFrom = 0.f;
	/** What mirrors them shows them by so much only, and as a soft light as wide as this share of the column's radius: as points of light, or with a sharp edge, they are a white glare in every pool beside it. */
	constexpr float SomaPillarGlints = 0.06f, SomaPillarLampWide = 0.8f;
	/** Drops of a column that glows show so much of the liquid's own colour in the light of lamps, as a share of what they otherwise do. */
	constexpr float SomaPillarDropsShow = 0.15f;
	/**
	 * And of what the column glows with they show so much, in a colour that is by so much nearer to white, over so many times their own width: little of it in their middle, for a drop is a lens that shows what is behind it, and most at
	 * their rims. As bright all over as the column is deep they were flakes of paper.
	 */
	constexpr float SomaPillarDropsGlow = 0.45f, SomaPillarDropsWhite = 0.25f, SomaPillarDropsDeep = 6.f;
	/** Its fall (Collapse): once all of it is down the sheet flows on more slowly by a factor of e in the first of these times, gets shallower by one in the second, and sinks into the floor from the third to the fourth, by so much (s, and cm). */
	constexpr double SomaPillarFallStops = 0.3, SomaPillarFallThins = 0.42, SomaPillarFallSinks = 0.9, SomaPillarFallGone = 3.2, SomaPillarFallSunk = 1.6;
	/** As it begins its side gets so many dents and lumps, at up to so many cm/s, and what draws it to its axis is only this much any more (cm/s2): they grow for as long as it falls. */
	constexpr int32 SomaPillarFallLumps = 46;
	constexpr double SomaPillarFallLumpsAt = 75.0, SomaPillarFallPulls = 20.0;
	/** Walls and edges are looked for in every second direction of its grid, so high over the floor and in such steps outward (cm). A floor that lies lower by more than the last one ends there. */
	constexpr double SomaPillarFallOver = 14.0, SomaPillarFallStep = 35.0, SomaPillarFallEdge = 11.0;

	double SomaPillarEases(double X)
	{
		X = FMath::Clamp(X, 0.0, 1.0);
		return X * X * (3.0 - 2.0 * X);
	}
}

struct FSomaPillarState
{
	FSomaPillarSheet Sheet;
	FSomaPillarSheet::FHow How;
	FSomaPillarSheet::FShape Laid;
	FSomaPillarBubbles Air;
	FSomaPillarBubbles::FHow AirHow;
	FSomaColumnDrops Maker;
	FRandomStream Chance = FRandomStream(4409);
	double Clock = 0.0;

	/** Who and what is near it; the rods of these that may be in it; and those together with its arm, as its surface reads them. */
	FSomaColumnBodies Near;
	TArray<FSomaColumnBodies::FRod> Bodies;
	TArray<FSomaPillarSheet::FRod> Rods;
	TArray<FSomaPillarSheet::FRod> Shifted;
	double LooksAgain = 0.0;

	/** Somebody whom the liquid spreads over: from where (its own space), how fast, since when, and since when it is letting them off. */
	struct FGrip
	{
		TWeakObjectPtr<AActor> Who;
		FVector From = FVector::ZeroVector;
		double Pace = 600.0;
		double OutTo = 0.0;
		double Since = 0.0;
		double Left = -1.0;
		/** For each of their shapes, how long the liquid takes to come there (s; less than 0: not worked out yet). */
		TArray<float> Takes;
	};
	TArray<FGrip> Grips;
	FSomaColumnWashes Washes;
	/** Its arm: to where (its own space), and how thick at both ends. */
	bool bArm = false;
	FVector ArmTo = FVector::ZeroVector;
	double ArmRoot = 26.0;
	double ArmTip = 15.0;
	/** So much of the foam that comes of it. */
	double ArmFoams = 1.0;
	/** Its second look: from where it spreads (its own space), how far it has come (cm; 0: nowhere), how fast that goes, and whether it spreads or draws back. */
	FVector DyedFrom = FVector::ZeroVector;
	double DyedTo = 0.0;
	double DyesAt = 0.0;
	bool bDyes = false;
	/** (its drops have it) */
	bool bDropsDyed = false;
	/** The swirl in it (Bend): its middle and half of its length (its own space), how far it reaches (cm), and how much it bends (0: there is none). */
	FVector SwirlAt = FVector::ZeroVector;
	FVector SwirlAlong = FVector::ZeroVector;
	double SwirlWide = 18.0;
	double SwirlBends = 0.0;
	/** Lamps beside it, and the colours that they had before (LampsBeside). */
	TArray<TPair<TWeakObjectPtr<ULightComponent>, FLinearColor>> LampsWere;
	/** The side on which its grid lies closer (radians), and how much. */
	double Toward = 0.0;
	double Closer = 1.0;

	/** Crowns that it is throwing up (Splash). */
	TArray<FSomaColumnCrown> Crowns;

	double Filled = 1.0;
	double FillsTo = 1.0;
	double FillsBy = 0.0;

	/** It falls (Collapse): how fast it comes down (cm/s), how long all of it has been down (s; less than 0: not yet), how far its sheet gets at the most (cm), and how many drops it throws for each cm that it comes down, and in all. */
	bool bFalls = false;
	double FallsAt = 0.0;
	double FallsLies = -1.0;
	double FallsOut = 300.0;
	double FallsDrops = 0.0;
	double FallsOwes = 0.0;
	int32 FallsLeft = 0;
	FSomaPillarSheet::FSpill Spill;

	/** Its drops: their liquid's number and its pull in the shared component, and until when it stays awake for them. */
	int32 Kind = INDEX_NONE;
	int32 Pull = INDEX_NONE;
	double DropsUntil = 0.0;
	/** (for soma.PillarTrace: how many it has thrown and taken back since its last line) */
	int32 Threw = 0;
	int32 Took = 0;

	struct FDrawn
	{
		FSomaPillarSheet::FMesh Mesh;
		TArray<FVector2D> Pictures;
		TArray<FProcMeshTangent> Along;
	};
	FDrawn Drawn[3];
	int32 Shown = 0;
	bool bDrawn = false;
	/** It isn't any more as it was last drawn; and when it is drawn again although nobody sees it. */
	bool bStale = false;
	double DrawsAgain = 0.0;
	/** Its bubbles, plain and round. */
	FSomaPillarBubbles::FMesh AirMesh[2];
	int32 AirShown = 0;
	bool bAirDrawn = false;
	/** They moved in its last frame. Where nobody sees them they rest, and none are added: those would gather, and come out through its side all at once as soon as it is seen again. */
	bool bAirRuns = false;
	bool bStarted = false;
};

USomaLiquidPillarComponent::USomaLiquidPillarComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	bWantsOnUpdateTransform = true;
	State = MakeShared<FSomaPillarState>();
}

void USomaLiquidPillarComponent::OnRegister()
{
	Super::OnRegister();
	SomaLiquidPipelines::Readies(*this);
#if WITH_EDITORONLY_DATA
	USomaLiquidOutlineComponent::Shows(*this, Outline, GetLiquid().Look, [Wide = double(Radius), High = double(Height), Top = FMath::Min(double(RoundedTop), double(Height)), Foot = double(Flares)](const FTransform& Stands, USomaLiquidOutlineComponent::FLines& Out)
	{
		const FTransform In(Stands.GetRotation(), Stands.GetLocation());
		constexpr int32 Round = 32;
		const auto Ring = [&](double Radius2, double Z, bool bFaint)
		{
			TArray<FVector> Places;
			for (int32 k = 0; k < Round; ++k)
			{
				const double Turn = UE_DOUBLE_TWO_PI * double(k) / double(Round);
				Places.Add(In.TransformPosition(FVector(Radius2 * FMath::Cos(Turn), Radius2 * FMath::Sin(Turn), Z)));
			}
			Out.Around(Places, bFaint);
		};
		Ring(Wide + Foot, 0.0, false);
		Ring(Wide, 0.5 * (High - Top), true);
		Ring(Wide, High - Top, false);
		for (int32 k = 0; k < 4; ++k)
		{
			const double Turn = UE_DOUBLE_HALF_PI * double(k);
			const FVector Way(FMath::Cos(Turn), FMath::Sin(Turn), 0.0);
			Out.Add(In.TransformPosition(Way * (Wide + Foot)), In.TransformPosition(Way * Wide + FVector(0.0, 0.0, 2.0 * Foot)));
			Out.Add(In.TransformPosition(Way * Wide + FVector(0.0, 0.0, 2.0 * Foot)), In.TransformPosition(Way * Wide + FVector(0.0, 0.0, High - Top)));
			for (int32 n = 0; n < 6 && Top > 0.0; ++n)
			{
				const double One = UE_DOUBLE_HALF_PI * double(n) / 6.0, Two = UE_DOUBLE_HALF_PI * double(n + 1) / 6.0;
				Out.Add(In.TransformPosition(Way * (Wide * FMath::Cos(One)) + FVector(0.0, 0.0, High - Top + Top * FMath::Sin(One))), In.TransformPosition(Way * (Wide * FMath::Cos(Two)) + FVector(0.0, 0.0, High - Top + Top * FMath::Sin(Two))));
			}
		}
	});
#endif
}

void USomaLiquidPillarComponent::OnUnregister()
{
	FSomaPillarState& Its = *State;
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

void USomaLiquidPillarComponent::BeginPlay()
{
	Super::BeginPlay();
	FSomaPillarState& Its = *State;
	StopsFalling();
	Its.Filled = Its.FillsTo = bFull ? 1.0 : 0.0;
	Its.FillsBy = 0.0;
	Its.Grips.Reset();
	Its.bArm = false;
	TakesFirstLook();
	// (Laid anew: one whose level was away and comes back still had the arm stretched out that it had as it went)
	Its.Laid.Radius = 0.0;
	LaysOut();
	Resolves();
	Its.Sheet.Fills(Its.Filled);
	Its.Air.Fills(Its.AirHow, [&Its] { return double(Its.Chance.FRand()); });
	Its.bStarted = true;
	if (bThrowsDrops)
	{
		// (before anybody touches it: making it isn't to cost a frame then)
		MakesLoose();
	}
	Wakes();
}

void USomaLiquidPillarComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// (the lamps beside it are the game's own, and may go on without it)
	for (const auto& Each : State->LampsWere)
	{
		if (ULightComponent* const Lamp = Each.Key.Get())
		{
			Lamp->SetLightColor(Each.Value);
		}
	}
	State->LampsWere.Reset();
	Super::EndPlay(EndPlayReason);
}

void USomaLiquidPillarComponent::RemovesParts()
{
	for (USceneComponent* const Each : TArray<USceneComponent*>{ Surface.Get(), Airs.Get(), Within.Get() })
	{
		if (Each)
		{
			Each->DestroyComponent();
		}
	}
	Surface = Airs = nullptr;
	Within = nullptr;
	for (UPointLightComponent* const Each : Lamps)
	{
		if (Each)
		{
			Each->DestroyComponent();
		}
	}
	Lamps.Reset();
}

void USomaLiquidPillarComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
#if WITH_EDITORONLY_DATA
	if (Outline)
	{
		Outline->DestroyComponent();
		Outline = nullptr;
	}
#endif
	RemovesParts();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void USomaLiquidPillarComponent::OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport)
{
	Super::OnUpdateTransform(Flags, Teleport);
	if (State->bStarted)
	{
		SetsPull();
		Wakes();
	}
}

void USomaLiquidPillarComponent::OnVisibilityChanged()
{
	Super::OnVisibilityChanged();
	const bool bThere = IsVisible() && State->Filled > 0.0;
	for (USceneComponent* const Each : TArray<USceneComponent*>{ Surface.Get(), Airs.Get() })
	{
		if (Each)
		{
			Each->SetVisibility(bThere);
		}
	}
	SetsLights();
}

FSomaLiquid USomaLiquidPillarComponent::GetLiquid() const
{
	return LiquidAsset ? LiquidAsset->GetLiquid() : Preset == ESomaLiquidPreset::Custom || Preset == ESomaLiquidPreset::ByThickness ? Liquid : USomaLiquids::Preset(Preset);
}

void USomaLiquidPillarComponent::LaysOut()
{
	FSomaPillarState& Its = *State;
	FSomaPillarSheet::FShape Shape;
	Shape.Radius = double(Radius);
	Shape.High = double(Height);
	Shape.Dome = double(RoundedTop);
	Shape.Foot = double(Flares);
	Shape.FootOver = double(FlaresOver);
	if (Its.Sheet.IsLaid() && Its.Laid == Shape)
	{
		return;
	}
	Its.Laid = Shape;
	// (the rows of a tall or wide one lie further apart: the surface takes the same time)
	const double Apart = SomaPillarApart * FMath::Max(1.0, FMath::Sqrt(double(Radius) * double(Height) / (60.0 * 320.0)));
	Its.Sheet.Lays(Shape, SomaPillarRound, Apart);
	Its.Sheet.Fills(Its.Filled);
	Its.Air.Lays(Shape);
	for (int32 n = 0; n < 3; ++n)
	{
		Its.Sheet.LaysMesh(Its.Drawn[n].Mesh, 1 << n);
	}
	Its.bDrawn = false;
	if (Surface)
	{
		Surface->ClearAllMeshSections();
	}
	SetsPull();
}

void USomaLiquidPillarComponent::Resolves()
{
	FSomaPillarState& Its = *State;
	const FSomaLiquid Now = GetLiquid();
	FSomaLiquid Second;
	Second.Look = SecondLook;
	const bool bOther = !bTold || !USomaLiquids::Same(Now, Told) || bSecondLook != bToldSecond || (bSecondLook && (!USomaLiquids::Same(Second, ToldSecond) || SecondGlow != ToldSecondGlow || SecondGlowDeep != ToldSecondGlowDeep));
	if (bOther || Glow != ToldGlow || GlowDeep != ToldGlowDeep)
	{
		bTold = true;
		Told = Now;
		ToldGlow = Glow;
		ToldGlowDeep = GlowDeep;
		bToldSecond = bSecondLook;
		ToldSecond = Second;
		ToldSecondGlow = SecondGlow;
		ToldSecondGlowDeep = SecondGlowDeep;
		if (!Material && Mine && !bOther)
		{
			// (only its light is another)
			SomaColumnLit(*Mine, Glow, GlowDeep);
		}
		else if (!Material)
		{
			Mine = SomaColumnLooks(this, HasBoth() ? ESomaLiquidSurface::ColumnTwoLooks : ESomaLiquidSurface::Column, Now.Look, Glow, GlowDeep);
			if (Mine)
			{
				Mine->SetScalarParameterValue(TEXT("ColumnRipples"), Ripples * SomaColumnLively(Now.Behaviour));
				Mine->SetScalarParameterValue(TEXT("ColumnFoams"), Foams * SomaColumnLively(Now.Behaviour));
				Dyes(Mine);
			}
			for (int32 n = 0; n < 3 && Surface && Its.bDrawn && Mine; ++n)
			{
				Surface->SetMaterial(n, Mine);
			}
		}
		if (MineOfAir)
		{
			MineOfAir->SetVectorParameterValue(TEXT("BubbleLit"), Glow);
			MineOfAir->SetScalarParameterValue(TEXT("BubbleDeep"), GlowDeep);
			Dyes(MineOfAir);
		}
		DressesDrops();
		TellsParts(false);
	}
	if (Mine)
	{
		// (what stands still has waves of its own, which the bubbles drag up with them)
		Mine->SetScalarParameterValue(TEXT("ColumnRuns"), Bubbles > 0 ? SomaPillarRuns : 0.f);
		Mine->SetScalarParameterValue(TEXT("ColumnWide"), Radius);
	}
	Its.How = FSomaPillarSheet::FHow::Of(Told.Behaviour, Its.bFalls ? SomaPillarFallPulls : double(Pulls), double(Swells));
	Its.AirHow.Many = Bubbles;
	Its.AirHow.Size = double(BubbleSize);
	Its.AirHow.Thick = FMath::Max(double(Told.Behaviour.Viscosity), 0.01);
}

void USomaLiquidPillarComponent::DressesDrops()
{
	const FSomaPillarState& Its = *State;
	USomaLiquidColumnDrops* const All = bThrowsDrops && !Told.Material ? USomaLiquidColumnDrops::Of(this) : nullptr;
	// (a drop shows what lights the column, whichever way that lies: it is lit as the column is on the average, over its own few cm)
	const FLinearColor Lit = Its.bDropsDyed ? SecondGlow : Glow;
	const float Most = Lit.GetMax();
	const FLinearColor DropsGlow = FMath::Lerp(Lit, FLinearColor(Most, Most, Most, Lit.A), SomaPillarDropsWhite) * (SomaPillarDropsGlow * (1.f + 0.25f * (GlowAtFoot + GlowAtTop)));
	// (and what is lit that way needs little of the colour by which a drop shows in the light of lamps: with all of it they flew about the column as white flakes, for its own lamps are close)
	FSomaLiquid Flies = Told;
	if (Its.bDropsDyed)
	{
		Flies.Look = SecondLook;
	}
	if (Most > 0.f)
	{
		Flies.Look.ShowsInAir *= SomaPillarDropsShow;
		Flies.Look.ShowsThin *= SomaPillarDropsShow;
	}
	Drops = !bThrowsDrops ? nullptr : All ? All->Wears(*this, Flies, DropsGlow, SomaPillarDropsDeep * DropSize) : Told.Material.Get();
	if (USomaFluidComponent* const Has = Loose.Get(); Has && Its.Kind != INDEX_NONE)
	{
		Has->SetLiquid(Its.Kind, SomaColumnLeavesNothing(Told, Drops));
	}
}

void USomaLiquidPillarComponent::Wakes()
{
	// (at once: with the interval alone it would first wait out the one that it was sleeping by)
	if (GetComponentTickInterval() > 0.f)
	{
		SetComponentTickIntervalAndCooldown(0.f);
	}
	SetComponentTickEnabled(true);
}

// ---- what it is told

void USomaLiquidPillarComponent::Fill(float Share, float Over)
{
	FSomaPillarState& Its = *State;
	if (Its.bFalls)
	{
		if (Share <= 0.f)
		{
			// (it is about to be)
			return;
		}
		StopsFalling();
		Its.Filled = 0.0;
	}
	Its.FillsTo = FMath::Clamp(double(Share), 0.0, 1.0);
	Its.FillsBy = Over > 0.001f ? FMath::Abs(Its.FillsTo - Its.Filled) / double(Over) : 0.0;
	if (Its.FillsBy <= 0.0)
	{
		Its.Filled = Its.FillsTo;
		Its.Sheet.Fills(Its.Filled);
	}
	SetsPull();
	Wakes();
}

float USomaLiquidPillarComponent::GetFilled() const
{
	return float(State->Filled * (State->bFalls ? FMath::Max(1.0 - State->Spill.Down / FMath::Max(double(Height), 1.0), 0.0) : 1.0));
}

// ---- its fall

void USomaLiquidPillarComponent::Collapse(float Out, int32 MostDrops)
{
	FSomaPillarState& Its = *State;
	LaysOut();
	if (!Its.Sheet.IsLaid() || Its.Filled <= 0.0 || Its.bFalls)
	{
		return;
	}
	Its.bFalls = true;
	Its.FallsAt = Its.FallsOwes = 0.0;
	Its.FallsLies = -1.0;
	Its.FillsTo = Its.Filled;
	Its.FillsBy = 0.0;
	Its.bArm = false;
	Its.Grips.Reset();
	Its.Crowns.Reset();
	Resolves();
	const double Lively = double(SomaColumnLively(Told.Behaviour));
	Its.FallsOut = FMath::Max(double(Out), 1.0) * (0.3 + 0.7 * Lively);
	Its.FallsLeft = bThrowsDrops ? FMath::RoundToInt32(double(FMath::Max(MostDrops, 0)) * double(FMath::Min(Splashes, 1.f)) * Lively) : 0;
	Its.FallsDrops = double(Its.FallsLeft) / FMath::Max(double(Height), 1.0);
	Its.Toward = 0.0;
	Its.Closer = 1.0;
	Its.Sheet.Faces(Its.Toward, Its.Closer);
	// (what held it did so evenly: as it lets go no part of the side goes on as the next does)
	for (int32 n = 0; n < SomaPillarFallLumps; ++n)
	{
		const double Turn = UE_DOUBLE_TWO_PI * double(Its.Chance.FRand()), Up = double(Height) * (0.05 + 0.95 * double(Its.Chance.FRand()));
		Its.Sheet.Strikes(FVector(double(Radius) * FMath::Cos(Turn), double(Radius) * FMath::Sin(Turn), Up), SomaPillarFallLumpsAt * (double(Its.Chance.FRand()) - 0.4) * (0.35 + 0.65 * Lively), 0.0, 7.0 + 15.0 * double(Its.Chance.FRand()));
	}
	Its.Spill = FSomaPillarSheet::FSpill();
	FindsFloor();
	Its.Sheet.Spills(&Its.Spill);
	SetsPull();
	Wakes();
}

bool USomaLiquidPillarComponent::IsCollapsing() const
{
	return State->bFalls;
}

void USomaLiquidPillarComponent::StopsFalling()
{
	FSomaPillarState& Its = *State;
	Its.bFalls = false;
	Its.Sheet.Spills(nullptr);
	if (Airs)
	{
		Airs->SetRelativeLocation(FVector::ZeroVector);
	}
}

void USomaLiquidPillarComponent::FindsFloor()
{
	FSomaPillarState& Its = *State;
	const int32 Round = Its.Sheet.GetRound();
	Its.Spill.Shares.Init(1.f, Round);
	Its.Spill.Ends.Init(1.e6f, Round);
	Its.Spill.Falls.Init(0.f, Round);
	// (no liquid that is poured out gets as far in one direction as in the next)
	const double A = UE_DOUBLE_TWO_PI * double(Its.Chance.FRand()), B = UE_DOUBLE_TWO_PI * double(Its.Chance.FRand()), C = UE_DOUBLE_TWO_PI * double(Its.Chance.FRand());
	for (int32 i = 0; i < Round; ++i)
	{
		const double Turn = Its.Sheet.GetAngle(i);
		Its.Spill.Shares[i] = float(1.0 + 0.10 * FMath::Sin(2.0 * Turn + A) + 0.09 * FMath::Sin(5.0 * Turn + B) + 0.06 * FMath::Sin(11.0 * Turn + C) + 0.05 * (double(Its.Chance.FRand()) - 0.5));
	}
	const UWorld* const World = GetWorld();
	if (!World)
	{
		return;
	}
	const FTransform In = Own();
	const FCollisionObjectQueryParams Static(ECC_WorldStatic);
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(SomaPillarFalls), false);
	const double From = double(Radius + Flares), Most = From * (1.0 + 1.35 * Its.FallsOut / FMath::Max(double(Radius), 1.0));
	const auto Meets = [&](const FVector& One, const FVector& Two, FHitResult& Hit)
	{
		return World->LineTraceSingleByObjectType(Hit, In.TransformPosition(One), In.TransformPosition(Two), Static, Params) && !Hit.bStartPenetrating;
	};
	for (int32 i = 0; i < Round; i += 2)
	{
		const double Turn = Its.Sheet.GetAngle(i);
		const FVector Way(FMath::Cos(Turn), FMath::Sin(Turn), 0.0), Over(0.0, 0.0, SomaPillarFallOver);
		double End = Most, Falls = 0.0;
		FHitResult Hit;
		if (Meets(Over, Way * Most + Over, Hit))
		{
			End = FMath::Max(double(Hit.Distance) - 1.0, 1.0);
		}
		for (double Far = From; Far < End; Far += SomaPillarFallStep)
		{
			const FVector At = Way * Far;
			if (Meets(At + Over, At - FVector(0.0, 0.0, SomaPillarFallEdge), Hit))
			{
				continue;
			}
			// (three times halfway between the last place with a floor and the first without)
			double Has = FMath::Max(Far - SomaPillarFallStep, 0.0), Not = Far;
			for (int32 n = 0; n < 3; ++n)
			{
				const double Half = 0.5 * (Has + Not);
				(Meets(Way * Half + Over, Way * Half - FVector(0.0, 0.0, SomaPillarFallEdge), Hit) ? Has : Not) = Half;
			}
			End = Not;
			Falls = Meets(Way * (End + 6.0) + Over, Way * (End + 6.0) - FVector(0.0, 0.0, 300.0), Hit) ? FMath::Max(double(Hit.Distance) - SomaPillarFallOver, SomaPillarFallEdge) : 300.0;
			break;
		}
		if (End < Most)
		{
			Its.Spill.Ends[i] = float(End);
			Its.Spill.Falls[i] = float(Falls);
		}
	}
	for (int32 i = 1; i < Round; i += 2)
	{
		// (between a direction in which it ends and one in which it doesn't it ends where the nearer one does)
		const int32 One = i - 1, Two = (i + 1) % Round, Near = Its.Spill.Ends[One] < Its.Spill.Ends[Two] ? One : Two;
		const bool bBoth = FMath::Max(Its.Spill.Ends[One], Its.Spill.Ends[Two]) < 1.e5f;
		Its.Spill.Ends[i] = bBoth ? 0.5f * (Its.Spill.Ends[One] + Its.Spill.Ends[Two]) : Its.Spill.Ends[Near];
		Its.Spill.Falls[i] = Its.Spill.Falls[Near];
	}
}

bool USomaLiquidPillarComponent::FallsOn(double Dt)
{
	FSomaPillarState& Its = *State;
	FSomaPillarSheet::FSpill& Is = Its.Spill;
	const double High = double(Height);
	if (Its.FallsLies < 0.0)
	{
		const UWorld* const World = GetWorld();
		Its.FallsAt += FMath::Max(World ? -double(World->GetGravityZ()) : 980.0, 50.0) * Dt;
		Is.Down += Its.FallsAt * Dt;
		Its.FallsLies = Is.Down >= High ? 0.0 : -1.0;
	}
	else
	{
		Its.FallsLies += Dt;
		Its.FallsAt *= FMath::Exp(-Dt / SomaPillarFallStops);
		Is.Down += Its.FallsAt * Dt;
	}
	const double Lies = FMath::Max(Its.FallsLies, 0.0);
	Is.Out = Its.FallsOut * (1.0 - FMath::Exp(-Is.Down / Its.FallsOut));
	Is.Deep = FMath::Exp(-Lies / SomaPillarFallThins);
	Is.Sunk = SomaPillarFallSunk * SomaPillarEases((Lies - SomaPillarFallSinks) / (SomaPillarFallGone - SomaPillarFallSinks));
	Its.Sheet.Spills(&Is);
	if (Airs)
	{
		// (its bubbles go down with it, and through the floor)
		Airs->SetRelativeLocation(FVector(0.0, 0.0, -FMath::Min(Is.Down, High)));
	}
	if (Lies >= SomaPillarFallGone)
	{
		StopsFalling();
		Its.Filled = Its.FillsTo = 0.0;
		Its.Sheet.Fills(0.0);
		SetsPull();
		return true;
	}
	ThrowsFalling(Dt);
	return false;
}

void USomaLiquidPillarComponent::ThrowsFalling(double Dt)
{
	FSomaPillarState& Its = *State;
	if (Its.FallsLeft <= 0)
	{
		return;
	}
	Its.FallsOwes += Its.FallsAt * Dt * Its.FallsDrops;
	const int32 Many = FMath::Min(FMath::FloorToInt32(Its.FallsOwes), Its.FallsLeft);
	Its.FallsOwes -= double(FMath::Max(Many, 0));
	if (Many <= 0)
	{
		return;
	}
	Its.FallsLeft -= Many;
	if (!IsSeen() || !MakesLoose())
	{
		return;
	}
	const FTransform In = Own();
	const auto Any = [&Its](double From, double To) { return FMath::Lerp(From, To, double(Its.Chance.FRand())); };
	const double Standing = double(Height) - Its.Spill.Down, Goes = Its.FallsAt * FMath::Exp(-Its.Spill.Down / Its.FallsOut), Size = double(DropSize);
	for (int32 n = 0; n < Many; ++n)
	{
		const int32 Point = FMath::Min(int32(Any(0.0, double(Its.Sheet.GetRound()))), Its.Sheet.GetRound() - 1);
		const double Turn = Its.Sheet.GetAngle(Point);
		const FVector Way(FMath::Cos(Turn), FMath::Sin(Turn), 0.0), Beside(-Way.Y, Way.X, 0.0);
		FVector At, Going;
		if (Standing > 20.0 && Any(0.0, 1.0) < 0.35)
		{
			// Torn off the side of what falls: it lags behind that.
			At = Way * (double(Radius) + Size) + FVector(0.0, 0.0, Any(0.25, 1.05) * Standing + 0.4 * double(Radius));
			Going = Way * Any(15.0, 95.0) + Beside * Any(-30.0, 30.0) - FVector(0.0, 0.0, Its.FallsAt * Any(0.45, 0.95));
		}
		else
		{
			// Thrown up by the sheet's edge, in the direction in which that runs; against a wall straight up, and a little back.
			double Deep = 0.0;
			const double Edge = Its.Sheet.GetEdge(Point, Deep), End = double(Its.Spill.Ends[Point]);
			const bool bWall = Its.Spill.Falls[Point] <= 0.f && Edge >= End - 1.0;
			At = Way * FMath::Max(Edge - Any(0.0, 8.0) - (bWall ? 3.0 : 0.0), 1.0) + FVector(0.0, 0.0, Size + Any(0.2, 1.0) * Deep);
			const double Up = FMath::Pow(Any(0.0, 1.0), 1.7) * (90.0 + 0.55 * Its.FallsAt);
			Going = bWall ? Way * Any(-70.0, 0.0) + Beside * Any(-60.0, 60.0) + FVector(0.0, 0.0, 40.0 + 1.3 * Up) : Way * (Goes * Any(0.35, 1.1)) + Beside * Any(-45.0, 45.0) + FVector(0.0, 0.0, 30.0 + Up);
		}
		Its.Threw += Loose->AddParticle(Its.Kind, In.TransformPosition(At), In.TransformVectorNoScale(Going), float(Any(0.0, Dt))) ? 1 : 0;
	}
	Loose->SetComponentTickEnabled(true);
	Its.DropsUntil = Its.Clock + 4.0;
}

void USomaLiquidPillarComponent::ReachFor(FVector To, float RootRadius, float TipRadius, float Froth)
{
	FSomaPillarState& Its = *State;
	if (Its.bFalls)
	{
		return;
	}
	Its.bArm = true;
	Its.ArmTo = Own().InverseTransformPosition(To);
	Its.ArmRoot = FMath::Max(double(RootRadius), 2.0);
	Its.ArmTip = FMath::Max(double(TipRadius), 2.0);
	Its.ArmFoams = FMath::Clamp(double(Froth), 0.0, 1.0);
	Wakes();
}

void USomaLiquidPillarComponent::EndReach()
{
	State->bArm = false;
}

void USomaLiquidPillarComponent::TakesSecondLook(FVector From, float Pace)
{
	if (!bSecondLook)
	{
		return;
	}
	FSomaPillarState& Its = *State;
	if (Its.DyedTo <= 0.0)
	{
		const FVector At = Own().InverseTransformPosition(From);
		Its.DyedFrom = FVector(FVector2D(At).GetClampedToMaxSize(double(Radius)), FMath::Clamp(At.Z, 0.0, double(Height)));
		// (so little that nothing is seen of it yet)
		Its.DyedTo = 0.01;
	}
	Its.bDyes = true;
	Its.DyesAt = FMath::Max(double(Pace), 0.0);
	if (Its.DyesAt <= 0.0)
	{
		Spreads(0.0);
	}
	Wakes();
}

void USomaLiquidPillarComponent::TakesFirstLook(float Pace)
{
	FSomaPillarState& Its = *State;
	if (Its.DyedTo > 0.0)
	{
		Its.bDyes = false;
		Its.DyesAt = FMath::Max(double(Pace), 0.0);
		if (Its.DyesAt <= 0.0)
		{
			Spreads(0.0);
		}
		Wakes();
	}
}

float USomaLiquidPillarComponent::GetSecondLook() const
{
	return bSecondLook ? float(SomaPillarEases(State->DyedTo / DyesAll())) : 0.f;
}

void USomaLiquidPillarComponent::Engulf(AActor* Who, FVector From, float Pace, float OutTo)
{
	if (!Who || State->bFalls)
	{
		return;
	}
	FSomaPillarState& Its = *State;
	FSomaPillarState::FGrip* Grip = Its.Grips.FindByPredicate([Who](const FSomaPillarState::FGrip& Each) { return Each.Who == Who; });
	if (Grip && Grip->Left < 0.0)
	{
		Grip->OutTo = FMath::Max(double(OutTo), 0.0);
		return;
	}
	if (!Grip)
	{
		Grip = &Its.Grips.AddDefaulted_GetRef();
	}
	*Grip = FSomaPillarState::FGrip();
	Grip->Who = Who;
	Grip->From = Own().InverseTransformPosition(From);
	Grip->Pace = FMath::Max(double(Pace), 20.0);
	Grip->OutTo = FMath::Max(double(OutTo), 0.0);
	Grip->Since = Its.Clock;
	if (USkeletalMeshComponent* const Mesh = SomaLiquidGuests::Of(*Who))
	{
		// (whether or not the next look finds them)
		Its.Near.Knows(*this, *Mesh, Who, Its.Clock);
	}
	Wakes();
}

void USomaLiquidPillarComponent::LetOff(AActor* Who)
{
	for (FSomaPillarState::FGrip& Each : State->Grips)
	{
		if (Each.Who == Who && Each.Left < 0.0)
		{
			Each.Left = State->Clock;
		}
	}
	Wakes();
}

void USomaLiquidPillarComponent::Stir(FVector At, float Pace, float Swelling, float Over)
{
	LaysOut();
	State->Sheet.Strikes(Own().InverseTransformPosition(At), double(Pace), double(Swelling), double(Over));
	Wakes();
}

void USomaLiquidPillarComponent::Splash(const FVector& At, const FVector& Way, const FVector& Along, float Pace, float Opens, float Over, float Much)
{
	FSomaPillarState& Its = *State;
	LaysOut();
	if (!Its.Sheet.IsLaid() || Its.Filled <= 0.0 || Its.bFalls)
	{
		return;
	}
	const FTransform In = Own();
	const FVector Here = In.InverseTransformPosition(At);
	FVector Out;
	Its.Sheet.OffFrom(Here, &Out);
	Its.Sheet.Strikes(Here, -0.4 * double(Pace), 0.0, double(Over));
	// (while the liquid lies over a body, it is that body that does this)
	Its.Sheet.Foams(Here, 1.3 * double(Over), 0.5 * (Its.Grips.Num() > 0 ? double(FMath::Clamp(FoamsAtBodies, 0.f, 1.f)) : 1.0));
	if (bThrowsDrops && Much * Splashes > 0.f && IsSeen())
	{
		FSomaColumnCrown& Is = Its.Crowns.AddDefaulted_GetRef();
		Is.At = Here;
		Is.Way = In.InverseTransformVectorNoScale(Way).GetSafeNormal(UE_SMALL_NUMBER, Out);
		Is.Along = In.InverseTransformVectorNoScale(Along);
		Is.Ring = FMath::Clamp(double(Over), 2.0, 100.0);
		Is.Pace = FMath::Clamp(double(Pace), 40.0, 2000.0);
		Is.Opens = FMath::DegreesToRadians(FMath::Clamp(double(Opens), 0.0, 100.0));
		Is.Much = double(Much * Splashes);
		Is.Began = Its.Clock;
	}
	Wakes();
}

void USomaLiquidPillarComponent::Breathe(FVector At, FVector Velocity, int32 Many, float Size)
{
	FSomaPillarState& Its = *State;
	LaysOut();
	if (!Its.bAirRuns)
	{
		return;
	}
	const FTransform In = Own();
	Its.Air.Bursts(In.InverseTransformPosition(At), In.InverseTransformVectorNoScale(Velocity), 4.0, FMath::Min(Many, 200), double(Size), [&Its] { return double(Its.Chance.FRand()); });
}

void USomaLiquidPillarComponent::Bend(const FVector& At, const FVector& Along, float Wide, float Much, FVector Going)
{
	FSomaPillarState& Its = *State;
	const double Was = Its.SwirlBends;
	const FTransform In = Own();
	Its.SwirlAt = In.InverseTransformPosition(At);
	Its.SwirlAlong = In.InverseTransformVectorNoScale(Along);
	Its.SwirlWide = FMath::Max(double(Wide), 1.0);
	Its.SwirlBends = FMath::Clamp(double(Much), 0.0, 1.0);
	Its.AirHow.Swirl = { Its.SwirlAt, Its.SwirlAlong, In.InverseTransformVectorNoScale(Going), Its.SwirlWide };
	if (Was > 0.0 || Its.SwirlBends > 0.0)
	{
		Bent();
	}
}

void USomaLiquidPillarComponent::Bent() const
{
	const FSomaPillarState& Its = *State;
	if (Mine)
	{
		const FTransform In = Own();
		Mine->SetVectorParameterValue(TEXT("ColumnSwirl"), FLinearColor(In.TransformPosition(Its.SwirlAt)));
		Mine->SetVectorParameterValue(TEXT("ColumnSwirlAlong"), FLinearColor(In.TransformVectorNoScale(Its.SwirlAlong)));
		Mine->SetScalarParameterValue(TEXT("ColumnSwirlWide"), float(Its.SwirlWide));
		Mine->SetScalarParameterValue(TEXT("ColumnSwirlBends"), SomaPillarBends * float(Its.SwirlBends));
	}
}

// ---- what it says

float USomaLiquidPillarComponent::GetShareInside(const AActor* Who, float Margin) const
{
	const FTransform In = Own();
	double All = 0.0, Inside = 0.0;
	for (const FSomaColumnBodies::FWho& Each : State->Near.Who)
	{
		if (!Each.IsOf(Who) || Each.WasA.Num() != Each.Is.Shapes.Num())
		{
			continue;
		}
		for (int32 k = 0; k < Each.WasA.Num(); ++k)
		{
			const double Wide = Each.Is.Shapes[k].Radius, Room = double(Radius) + double(Margin) - Wide;
			const FVector A = In.InverseTransformPosition(Each.WasA[k]), B = In.InverseTransformPosition(Each.WasB[k]);
			const double Much = Wide * Wide * (FVector::Dist(A, B) + 4.0 / 3.0 * Wide);
			All += Much;
			for (const FVector& P : { A, B })
			{
				Inside += P.Size2D() < Room && P.Z > -Wide && P.Z < double(Height) - 0.4 * double(RoundedTop) ? 0.5 * Much : 0.0;
			}
		}
	}
	return All > 0.0 ? float(Inside / All) : 0.f;
}

float USomaLiquidPillarComponent::GetDistance(FVector At, FVector& OutOutward) const
{
	const FTransform In = Own();
	FVector Way = FVector::UpVector;
	const double Is = State->Sheet.IsLaid() && !State->bFalls ? State->Sheet.OffFrom(In.InverseTransformPosition(At), &Way) : UE_BIG_NUMBER;
	OutOutward = In.TransformVectorNoScale(Way);
	return float(Is);
}

FVector USomaLiquidPillarComponent::GetFlowAt(FVector At) const
{
	const FTransform In = Own();
	return State->Air.IsLaid() ? In.TransformVectorNoScale(State->Air.FlowAt(In.InverseTransformPosition(At))) : FVector::ZeroVector;
}

// ---- who is there

bool USomaLiquidPillarComponent::Gathers(double Dt)
{
	FSomaPillarState& Its = *State;
	Its.Grips.RemoveAllSwap([&Its](const FSomaPillarState::FGrip& Each) { return !Each.Who.IsValid() || (Each.Left >= 0.0 && Its.Clock - Each.Left > SomaPillarFalls); });
	const double Wide = double(Radius) + double(Flares), High = double(Height);
	const auto Off = [Wide, High](const FVector& P)
	{
		// (from its box, more or less)
		return FMath::Max(P.Size2D() - Wide, FMath::Max(-P.Z, P.Z - High));
	};
	// (of whoever it lies over, all that there is of them; so far as it can reach, and no further)
	const double Close = Its.Grips.Num() > 0 ? 300.0 : 25.0 + Its.Sheet.GetReach();
	const bool bNear = Its.Near.Gathers(Own(), Dt, Its.Clock, Its.Grips.Num() > 0 ? 300.0 : SomaPillarFar, Close, Off, Its.Bodies);
	Its.Rods.Reset();
	for (const FSomaColumnBodies::FRod& Each : Its.Bodies)
	{
		FSomaPillarSheet::FRod& Rod = Its.Rods.AddDefaulted_GetRef();
		Rod.A = Each.A;
		Rod.B = Each.B;
		Rod.GoesA = Each.GoesA;
		Rod.GoesB = Each.GoesB;
		Rod.Radius = Each.Radius;
		const FSomaColumnBodies::FWho& Whose = Its.Near.Who[Each.Whose];
		FSomaPillarState::FGrip* const Grip = Its.Grips.FindByPredicate([&Whose](const FSomaPillarState::FGrip& One) { return Whose.IsOf(One.Who.Get()); });
		if (!Grip)
		{
			continue;
		}
		if (Grip->Takes.Num() != Whose.Is.Shapes.Num())
		{
			Grip->Takes.Init(-1.f, Whose.Is.Shapes.Num());
		}
		float& Takes = Grip->Takes[Each.Shape];
		if (Takes < 0.f)
		{
			const FVector AB = Each.B - Each.A;
			const double Share = FMath::Clamp(((Grip->From - Each.A) | AB) / FMath::Max(AB.SizeSquared(), 1.e-6), 0.0, 1.0);
			// (from the side of the part that is nearest to the middle of it)
			Takes = float((0.5 * FVector::Dist(Grip->From, Each.A + AB * Share) + 0.5 * FVector::Dist(Grip->From, (Each.A + Each.B) * 0.5)) / Grip->Pace);
		}
		Rod.OutTo = Grip->OutTo;
		Rod.Held = SomaPillarEases((Its.Clock - Grip->Since - double(Takes)) / SomaPillarRises);
		if (Grip->Left >= 0.0)
		{
			Rod.Held *= 1.0 - SomaPillarEases((Its.Clock - Grip->Left) / SomaPillarFalls);
		}
	}
	if (Its.bArm)
	{
		FSomaPillarSheet::FRod& Rod = Its.Rods.AddDefaulted_GetRef();
		Rod.B = Its.ArmTo;
		Rod.A = FVector(0.0, 0.0, FMath::Clamp(Its.ArmTo.Z, Its.ArmRoot, FMath::Max(double(Height - RoundedTop), Its.ArmRoot)));
		Rod.Radius = Its.ArmRoot;
		Rod.RadiusB = Its.ArmTip;
		Rod.Held = 1.0;
		Rod.bGhost = true;
	}
	return bNear;
}

void USomaLiquidPillarComponent::Washes()
{
	FSomaPillarState& Its = *State;
	const FTransform In = Own();
	const float Takes = Its.Washes.Takes(Its.Clock, WashesBy);
	for (int32 n = 0; n < Its.Near.Who.Num(); ++n)
	{
		FSomaColumnBodies::FWho& Whose = Its.Near.Who[n];
		const bool bOut = Whose.HasRunning(Its.Clock, RunsOnFor);
		AActor* const Is = bOut || Whose.Touched == Its.Clock ? Whose.HasSkin() : nullptr;
		if (!Is)
		{
			continue;
		}
		if (bOut)
		{
			// (what came over the body in there goes on running down it)
			FSomaLiquidWash Runs = FSomaColumnWashes::RunsDown(Whose.RanRound(), Its.Clock - Whose.Since, 4.0);
			Runs.Takes = Takes;
			Its.Washes.Add(Is, Runs, Its.Clock);
			continue;
		}
		// (all that is inside of the column, and as far out as the liquid lies over the limbs of whoever it engulfs)
		double Wide = double(Radius) * FMath::Sqrt(Its.Filled);
		for (int32 k = 0; k < Its.Bodies.Num(); ++k)
		{
			if (const FSomaPillarSheet::FRod& Rod = Its.Rods[k]; Its.Bodies[k].Whose == n && Rod.Held > 0.5)
			{
				const double Out = FMath::Max(Rod.A.Size2D(), Rod.B.Size2D()) + Rod.Radius;
				Wide = FMath::Max(Wide, Rod.OutTo > 0.0 ? FMath::Min(Out, double(Radius) + 0.5 * Rod.OutTo) : Out);
			}
		}
		for (int32 k = 0; k < Its.Bodies.Num(); ++k)
		{
			if (const FSomaPillarSheet::FRod& Rod = Its.Rods[k]; Its.Bodies[k].Whose == n && FMath::Min(Rod.A.Size2D(), Rod.B.Size2D()) < Wide + Rod.Radius)
			{
				Whose.RunsRound(FBox::BuildAABB(In.TransformPosition(Rod.A), FVector(Rod.Radius)) + FBox::BuildAABB(In.TransformPosition(Rod.B), FVector(Rod.Radius)));
			}
		}
		FSomaLiquidWash By;
		By.From = In.TransformPosition(FVector(0.0, 0.0, double(Height)));
		// (a wash thins out over the last 8 cm of its length, and the soles are to have all of it)
		By.To = In.TransformPosition(FVector(0.0, 0.0, -14.0));
		By.Radius = float(Wide);
		By.Fades = 4.f;
		By.Streaks = 0.f;
		By.Takes = Takes;
		Its.Washes.Add(Is, By, Its.Clock);
	}
}

void USomaLiquidPillarComponent::Faces(double Dt)
{
	FSomaPillarState& Its = *State;
	FVector2D Middle = FVector2D::ZeroVector;
	double Far = 0.0;
	for (const FSomaPillarSheet::FRod& Rod : Its.Rods)
	{
		if (Rod.Held > 0.05)
		{
			for (const FVector& P : { Rod.A, Rod.B })
			{
				const double Flat = P.Size2D(), Over = Rod.OutTo > 0.0 ? FMath::Min(Flat - double(Radius), Rod.OutTo) : Flat - double(Radius);
				if (Over > 0.0)
				{
					Middle += FVector2D(P.X, P.Y) * (Over / Flat);
					Far = FMath::Max(Far, Over);
				}
			}
		}
	}
	// (what falls back is still out on the same side)
	Far = FMath::Max(Far, Its.Sheet.GetReach() - 25.0);
	const double Want = 1.0 + (SomaPillarCloser - 1.0) * SomaPillarEases(Far / (1.2 * double(Radius)));
	if (Middle.SizeSquared() > 1.0)
	{
		const double Is = FMath::Atan2(Middle.Y, Middle.X);
		if (Its.Closer < 1.02)
		{
			Its.Toward = Is;
		}
		else
		{
			double By = Is - Its.Toward;
			By -= UE_DOUBLE_TWO_PI * FMath::FloorToDouble(By / UE_DOUBLE_TWO_PI + 0.5);
			Its.Toward += By * (1.0 - FMath::Exp(-Dt / 0.06));
		}
	}
	Its.Closer += FMath::Clamp(Want - Its.Closer, -2.0 * Dt, 12.0 * Dt);
	Its.Sheet.Faces(Its.Toward, Its.Closer);
}

// ---- its drops

bool USomaLiquidPillarComponent::MakesLoose()
{
	FSomaPillarState& Its = *State;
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
			USomaLiquidColumnDrops::Of(this)->Tells(*this, *Has, Its.Kind, [this](const FVector& At, const FVector& Going, double) { return Catches(At, Going); });
			SetsPull();
		}
	}
	return Has && Its.Kind != INDEX_NONE;
}

void USomaLiquidPillarComponent::SetsPull()
{
	FSomaPillarState& Its = *State;
	USomaFluidComponent* const Has = Loose.Get();
	if (!Has || Its.Kind == INDEX_NONE)
	{
		return;
	}
	FSomaFluidPull Pull;
	Pull.SetOnNone();
	if (Its.Filled > 0.0 && !Its.bFalls)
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
	Pull.Loses = (Radius + Reach) / FMath::Max(Radius, 1.f);
	const FTransform In = Own();
	FSomaFluidPull::FRod& Rod = Pull.Rods.AddDefaulted_GetRef();
	Rod.A = FVector3f(In.TransformPosition(FVector(0.0, 0.0, 0.0)));
	Rod.B = FVector3f(In.TransformPosition(FVector(0.0, 0.0, FMath::Max(double(Height) - (RoundedTop > 0.f ? double(FMath::Max(RoundedTop, Radius)) : 0.0), 1.0))));
	Rod.WideA = Rod.WideB = Radius;
	if (Its.Pull == INDEX_NONE)
	{
		Its.Pull = Has->AddPull(Pull);
	}
	else
	{
		Has->SetPull(Its.Pull, Pull);
	}
}

void USomaLiquidPillarComponent::Throws(double From, double Dt)
{
	FSomaPillarState& Its = *State;
	// (for whom would it splash round somebody who floats in it, once every player is somewhere else?)
	if (!bThrowsDrops || Its.Sheet.GetThrown().Num() == 0 || !IsSeen() || !MakesLoose())
	{
		return;
	}
	USomaFluidComponent* const To = Loose.Get();
	const FTransform In = Own();
	const int32 Before = Its.Threw;
	Its.Maker.Falls = double(Pulls);
	Its.Maker.Seconds = Dt;
	Its.Maker.Makes(Its.Sheet.GetThrown(), double(DropSize), double(Splashes), Its.Clock + From, [&Its] { return double(Its.Chance.FRand()); }, [&](const FVector& At, const FVector& Goes, double When)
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

void USomaLiquidPillarComponent::ThrowsCrowns(double Dt)
{
	FSomaPillarState& Its = *State;
	if (Its.Crowns.Num() == 0)
	{
		return;
	}
	if (!MakesLoose())
	{
		Its.Crowns.Reset();
		return;
	}
	const FTransform In = Own();
	const double Clear = 0.7 * double(DropSize);
	const int32 Before = Its.Threw;
	Its.Crowns.RemoveAll([&](FSomaColumnCrown& Each)
	{
		return !Each.Throws(Dt, double(DropSize), double(Pulls), [&Its] { return double(Its.Chance.FRand()); }, [&](const FVector& From, const FVector& Goes, double Since)
		{
			// (out of the surface, wherever that is by now, and not out of anybody's body)
			FVector Out;
			const double Off = Its.Sheet.OffFrom(From, &Out);
			FVector Is = From + Out * (Clear - Off) + Goes * Since;
			for (const FSomaPillarSheet::FRod& Rod : Its.Rods)
			{
				if (Rod.bGhost)
				{
					continue;
				}
				const FVector AB = Rod.B - Rod.A, Beside = Is - (Rod.A + AB * FMath::Clamp(((Is - Rod.A) | AB) / FMath::Max(AB.SizeSquared(), 1.e-6), 0.0, 1.0));
				if (const double Far = Beside.Size(); Far < Rod.Radius + Clear)
				{
					Is += Beside * ((Rod.Radius + Clear) / FMath::Max(Far, 0.1) - 1.0);
				}
			}
			Its.Threw += Loose->AddParticle(Its.Kind, In.TransformPosition(Is), In.TransformVectorNoScale(Goes), 0.f) ? 1 : 0;
		});
	});
	if (Its.Threw != Before)
	{
		Loose->SetComponentTickEnabled(true);
		Its.DropsUntil = Its.Clock + 4.0;
	}
}

void USomaLiquidPillarComponent::Boils()
{
	FSomaPillarState& Its = *State;
	const FTransform In = Own();
	const int32 Before = Its.Threw;
	for (const FSomaPillarBubbles::FBubble& Each : Its.Air.GetGone())
	{
		// (the larger the bubble, the higher and the wider it lifts the surface as it goes)
		const double Size = double(Each.Size), Much = FMath::Min(Size / 1.1, 2.0) * double(Seethes);
		Its.Sheet.Strikes(Each.At, 70.0 * Much, 0.3 * Size, 3.5 + 2.2 * Size);
		if (!bThrowsDrops || double(Its.Chance.FRand()) > 0.55 * Much || !MakesLoose())
		{
			continue;
		}
		FVector Out;
		Its.Sheet.OffFrom(Each.At, &Out);
		const FVector Side = (Out ^ FVector(0.37, 0.11, 0.92)).GetSafeNormal(1.e-6, FVector(1.0, 0.0, 0.0)), Other = Out ^ Side;
		const double Turn = UE_DOUBLE_TWO_PI * double(Its.Chance.FRand()), Aside = 45.0 * double(Its.Chance.FRand());
		const FVector Goes = Out * (70.0 + 120.0 * double(Its.Chance.FRand()) * FMath::Min(Much, 1.5)) + (Side * FMath::Cos(Turn) + Other * FMath::Sin(Turn)) * Aside;
		Its.Threw += Loose->AddParticle(Its.Kind, In.TransformPosition(Each.At + Out * (Size + 0.6 * double(DropSize))), In.TransformVectorNoScale(Goes), 0.f) ? 1 : 0;
	}
	if (Its.Threw != Before)
	{
		Loose->SetComponentTickEnabled(true);
		Its.DropsUntil = Its.Clock + 4.0;
	}
}

bool USomaLiquidPillarComponent::Catches(const FVector& At, const FVector& Going)
{
	FSomaPillarState& Its = *State;
	if (!Its.Sheet.IsLaid() || Its.Filled <= 0.0 || Its.bFalls)
	{
		return false;
	}
	const FTransform In = Own();
	const FVector Is = In.InverseTransformPosition(At);
	const double Most = double(Radius + Flares) + Its.Sheet.GetReach() + 12.0;
	if (Is.SizeSquared2D() > Most * Most || Is.Z > double(Height) + Its.Sheet.GetReach() + 12.0)
	{
		return false;
	}
	FVector Out;
	const FVector Goes = In.InverseTransformVectorNoScale(Going);
	if (Its.Sheet.OffFrom(Is, &Out) > 0.25 * double(DropSize) || (Goes | Out) > 15.0)
	{
		return false;
	}
	Its.Sheet.Takes(Is, Goes, FMath::Cube(double(DropSize)) / FMath::Max(double(Splashes), 1.0));
	++Its.Took;
	return true;
}

// ---- its picture

double USomaLiquidPillarComponent::SeenFrom(FVector* OutEye) const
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
			const FVector P = In.InverseTransformPosition(Player->PlayerCameraManager->GetCameraLocation());
			const double Is = FMath::Max3(P.Size2D() - double(Radius), -P.Z, P.Z - double(Height));
			if (Nearest < 0.0 || Is < Nearest)
			{
				Nearest = FMath::Max(Is, 0.0);
				if (OutEye)
				{
					*OutEye = P;
				}
			}
		}
	}
	return Nearest;
}

bool USomaLiquidPillarComponent::IsSeen() const
{
	return !FApp::CanEverRender() || SeenFrom() >= 0.0;
}

void USomaLiquidPillarComponent::Draws(int32 Which)
{
	AActor* const Has = GetOwner();
	FSomaPillarState& Its = *State;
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
	const bool bThere = Its.Filled > 0.0 && IsVisible();
	if (Surface->GetVisibleFlag() != bThere)
	{
		Surface->SetVisibility(bThere);
	}
	const TArray<FVector2D> None;
	for (int32 n = 0; n < 3; ++n)
	{
		// (all are made at once, so that the first touch makes nothing anew)
		if (Its.bDrawn && n != Which)
		{
			continue;
		}
		FSomaPillarState::FDrawn& Is = Its.Drawn[n];
		Its.Sheet.Shows(Is.Mesh);
		const int32 Num = Is.Mesh.Corners.Num();
		// (for the material: how much liquid lies behind each point of the surface (cm), less of it in what is stretched out; and how stirred it is there)
		Is.Pictures.SetNumUninitialized(Num);
		Is.Along.SetNum(Num);
		const double Thick = 2.0 * double(Radius) * FMath::Sqrt(Its.Filled), Thin = FMath::Min(34.0, Thick);
		for (int32 k = 0; k < Num; ++k)
		{
			const double Behind = Is.Mesh.Deeps.Num() == Num ? double(Is.Mesh.Deeps[k]) : FMath::Lerp(Thick, Thin, SomaPillarEases((double(Is.Mesh.Outs[k]) - 6.0) / 34.0));
			Is.Pictures[k] = FVector2D(Behind, FMath::Clamp(double(Is.Mesh.Stirs[k]), 0.0, 1.0));
			Is.Along[k] = FProcMeshTangent(Is.Mesh.Along[k], false);
		}
		if (!Its.bDrawn)
		{
			TArray<FColor> Says;
			Says.Init(FColor::White, Num);
			Surface->CreateMeshSection(n, Is.Mesh.Corners, Is.Mesh.Triangles, Is.Mesh.Normals, Is.Pictures, Is.Mesh.Places, None, None, Says, Is.Along, false);
			Surface->SetMeshSectionVisible(n, n == Which);
			if (UMaterialInterface* const In = Material ? Material.Get() : static_cast<UMaterialInterface*>(Mine.Get()))
			{
				Surface->SetMaterial(n, In);
			}
		}
		else
		{
			Surface->UpdateMeshSection(n, Is.Mesh.Corners, Is.Mesh.Normals, Is.Pictures, Is.Mesh.Places, None, None, TArray<FColor>(), Is.Along);
		}
	}
	if (Its.bDrawn && Its.Shown != Which)
	{
		Surface->SetMeshSectionVisible(Which, true);
		Surface->SetMeshSectionVisible(Its.Shown, false);
	}
	Its.Shown = Which;
	Its.bDrawn = true;
	Shapes(Mine, TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"));
	if (Its.SwirlBends > 0.0)
	{
		// (it goes along with the column, and into a look that is made anew)
		Bent();
	}
	TellsParts(true);
}

void USomaLiquidPillarComponent::DrawsBubbles(double From, const FVector& Eye)
{
	AActor* const Has = GetOwner();
	FSomaPillarState& Its = *State;
	if (!Has || !FApp::CanEverRender())
	{
		return;
	}
	const bool bThere = Bubbles > 0 && Its.Filled > 0.0 && IsVisible() && !(Its.bFalls && Its.FallsLies >= 0.0);
	if (!Airs)
	{
		if (!bThere)
		{
			return;
		}
		Airs = NewObject<USomaPlainMeshComponent>(Has);
		Airs->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Airs->SetCastShadow(false);
		Airs->SetUsingAbsoluteScale(true);
		Airs->SetupAttachment(this);
		Airs->RegisterComponent();
		Its.bAirDrawn = false;
	}
	if (Airs->GetVisibleFlag() != bThere)
	{
		Airs->SetVisibility(bThere);
	}
	const bool bClose = From >= 0.0 && From < SomaPillarRoundFor;
	const int32 Most = FMath::CeilToInt32(double(Bubbles) * 1.5) + 90, Which = bClose ? 1 : 0;
	const TArray<FVector2D> None;
	if (!Its.bAirDrawn || Its.AirMesh[0].Most < Bubbles)
	{
		if (!BubbleMaterial && !MineOfAir)
		{
			if (UMaterialInterface* const Base = USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Bubble))
			{
				MineOfAir = UMaterialInstanceDynamic::Create(Base, this);
				MineOfAir->SetVectorParameterValue(TEXT("BubbleLit"), Glow);
				MineOfAir->SetScalarParameterValue(TEXT("BubbleDeep"), GlowDeep);
				Dyes(MineOfAir);
			}
		}
		for (int32 n = 0; n < 2; ++n)
		{
			FSomaPillarBubbles::FMesh& Mesh = Its.AirMesh[n];
			Mesh.bRound = n == 1;
			Its.Air.LaysMesh(Mesh, Most);
			Its.Air.Shows(Mesh, bClose ? &Eye : nullptr);
			TArray<FColor> Says;
			Says.Init(FColor::White, Mesh.Corners.Num());
			TArray<FProcMeshTangent> Along;
			Along.Init(FProcMeshTangent(0.f, 0.f, 1.f), Mesh.Corners.Num());
			TArray<FVector2D> Places;
			Places.Init(FVector2D::ZeroVector, Mesh.Corners.Num());
			Airs->CreateMeshSection(n, Mesh.Corners, Mesh.Triangles, Mesh.Normals, Places, None, None, None, Says, Along, false);
			Airs->SetMeshSectionVisible(n, n == Which);
			if (UMaterialInterface* const In = BubbleMaterial ? BubbleMaterial.Get() : static_cast<UMaterialInterface*>(MineOfAir.Get()))
			{
				Airs->SetMaterial(n, In);
			}
		}
		Its.bAirDrawn = true;
	}
	else
	{
		FSomaPillarBubbles::FMesh& Mesh = Its.AirMesh[Which];
		Its.Air.Shows(Mesh, bClose ? &Eye : nullptr);
		Airs->UpdateMeshSection(Which, Mesh.Corners, Mesh.Normals, None, None, None, None, TArray<FColor>(), TArray<FProcMeshTangent>());
		if (Its.AirShown != Which)
		{
			Airs->SetMeshSectionVisible(Which, true);
			Airs->SetMeshSectionVisible(Its.AirShown, false);
		}
	}
	Its.AirShown = Which;
	Shapes(MineOfAir, TEXT("BubbleAt"), TEXT("BubbleUp"), TEXT("BubbleSize"), TEXT("BubbleEnds"));
}

void USomaLiquidPillarComponent::Shapes(UMaterialInstanceDynamic* In, FName At, FName Up, FName Size, FName Ends) const
{
	if (!In)
	{
		return;
	}
	// (each is set only if it is another than before)
	const FTransform Stands = Own();
	const float High = State->bFalls ? FMath::Max(Height - float(State->Spill.Down), 1.f) : Height;
	In->SetVectorParameterValue(At, FLinearColor(FVector(Stands.GetLocation())));
	In->SetVectorParameterValue(Up, FLinearColor(Stands.GetUnitAxis(EAxis::Z)));
	In->SetVectorParameterValue(Size, FLinearColor(Radius * FMath::Sqrt(float(State->Filled)), High, FMath::Min(RoundedTop, High)));
	In->SetVectorParameterValue(Ends, FLinearColor(GlowAtFoot, GlowAtTop, GlowEndsOver));
}

// ---- its second look

double USomaLiquidPillarComponent::DyesAll() const
{
	const FVector& From = State->DyedFrom;
	return FVector2D(double(Radius) + FVector2D(From).Size(), FMath::Max(From.Z, double(Height) - From.Z)).Size() + 2.0 * FMath::Max(double(SecondLookOver), 1.0);
}

bool USomaLiquidPillarComponent::HasBoth() const
{
	// (a metal is solid, and has a material of its own)
	const UMaterialInterface* const Both = bSecondLook && !Material ? USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::ColumnTwoLooks) : nullptr;
	return Both && Both != USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Column) && Told.Look.Metal <= 0.5f && SecondLook.Metal <= 0.5f;
}

void USomaLiquidPillarComponent::Dyes(UMaterialInstanceDynamic* In) const
{
	if (In && bSecondLook)
	{
		USomaLiquidMaterials::ApplySecondLook(In, SecondLook);
		In->SetVectorParameterValue(TEXT("SecondLitIn"), SecondGlow);
		In->SetScalarParameterValue(TEXT("SecondLitDeep"), SecondGlowDeep);
		Dyed(In);
	}
}

void USomaLiquidPillarComponent::Dyed(UMaterialInstanceDynamic* In) const
{
	if (In)
	{
		In->SetVectorParameterValue(TEXT("SecondFrom"), FLinearColor(Own().TransformVectorNoScale(State->DyedFrom)));
		In->SetScalarParameterValue(TEXT("SecondTo"), bSecondLook ? float(State->DyedTo) : 0.f);
		In->SetScalarParameterValue(TEXT("SecondOver"), FMath::Max(SecondLookOver, 1.f));
	}
}

void USomaLiquidPillarComponent::Spreads(double Dt)
{
	FSomaPillarState& Its = *State;
	const double Was = Its.DyedTo, All = DyesAll();
	if (Its.bDyes)
	{
		Its.DyedTo = Its.DyesAt > 0.0 ? FMath::Min(Its.DyedTo + Its.DyesAt * Dt, All) : All;
	}
	else
	{
		Its.DyedTo = Its.DyesAt > 0.0 ? FMath::Max(Its.DyedTo - Its.DyesAt * Dt, 0.0) : 0.0;
	}
	if (Its.DyedTo == Was)
	{
		return;
	}
	if (Was <= 0.01)
	{
		Its.LampsWere.Reset();
		for (ULightComponent* const Each : LampsBeside)
		{
			if (Each)
			{
				Its.LampsWere.Emplace(Each, Each->GetLightColor());
			}
		}
	}
	const float Share = GetSecondLook();
	for (const auto& Each : Its.LampsWere)
	{
		if (ULightComponent* const Lamp = Each.Key.Get())
		{
			Lamp->SetLightColor(FMath::Lerp(Each.Value, SecondShinesIn, Share));
		}
	}
	Dyed(Mine);
	Dyed(MineOfAir);
	Dyed(MineOfWithin);
	for (const TWeakObjectPtr<UMaterialInstanceDynamic>& Each : Lent)
	{
		Dyed(Each.Get());
	}
	if (const bool bNow = Share > 0.4f; bNow != Its.bDropsDyed)
	{
		Its.bDropsDyed = bNow;
		DressesDrops();
	}
}

// ---- what others have of it

void USomaLiquidPillarComponent::Dresses(UMaterialInstanceDynamic& Part) const
{
	USomaLiquidMaterials::ApplyLook(&Part, Told.Look);
	SomaColumnLit(Part, Glow, GlowDeep);
	const float Lively = SomaColumnLively(Told.Behaviour);
	Part.SetScalarParameterValue(TEXT("ColumnRipples"), Ripples * Lively);
	Part.SetScalarParameterValue(TEXT("ColumnFoams"), Foams * Lively);
	Dyes(&Part);
	Shapes(&Part, TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"));
}

void USomaLiquidPillarComponent::TellsParts(bool bPlace)
{
	const FTransform Stands = Own();
	for (int32 k = Lent.Num() - 1; k >= 0; --k)
	{
		UMaterialInstanceDynamic* const Part = Lent[k].Get();
		if (!Part)
		{
			Lent.RemoveAtSwap(k);
			continue;
		}
		if (bPlace)
		{
			Shapes(Part, TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"));
		}
		else
		{
			Dresses(*Part);
		}
		Dyed(Part);
		Part->SetVectorParameterValue(TEXT("ColumnAhead"), FLinearColor(Stands.GetUnitAxis(EAxis::X)));
		Part->SetScalarParameterValue(TEXT("ColumnJoinsRuns"), Bubbles > 0 ? SomaPillarRuns : 0.f);
	}
}

UMaterialInstanceDynamic* USomaLiquidPillarComponent::MakePart(UObject* Outer, float Wide, float Joins, float Runs, float Brighter, float Denser)
{
	if (!FApp::CanEverRender())
	{
		return nullptr;
	}
	if (!bTold && IsRegistered())
	{
		Resolves();
	}
	UMaterialInterface* const Base = Material ? Material.Get() : USomaLiquidMaterials::BaseMaterial(HasBoth() ? ESomaLiquidSurface::ColumnTwoLooks : ESomaLiquidSurface::Column);
	UMaterialInstanceDynamic* const Part = Base ? UMaterialInstanceDynamic::Create(Base, Outer ? Outer : this) : nullptr;
	if (Part)
	{
		Dresses(*Part);
		Part->SetScalarParameterValue(TEXT("ColumnWide"), FMath::Max(Wide, 0.5f));
		Part->SetScalarParameterValue(TEXT("ColumnRuns"), Runs);
		Part->SetScalarParameterValue(TEXT("ColumnJoins"), FMath::Max(Joins, 0.f));
		// (as far as anything reaches that comes out of a column, and from right beside its side on)
		Part->SetVectorParameterValue(TEXT("ColumnOuts"), FLinearColor(1.e5f, FMath::Max(Brighter, 0.f), SomaPillarPartsFrom));
		Part->SetScalarParameterValue(TEXT("ColumnDenser"), FMath::Max(Denser, 0.1f));
		Lent.Add(Part);
		TellsParts(true);
	}
	return Part;
}

UMaterialInstanceDynamic* USomaLiquidPillarComponent::MakeCurrent(UObject* Outer, float Runs, bool bIce)
{
	if (!FApp::CanEverRender())
	{
		return nullptr;
	}
	if (!bTold && IsRegistered())
	{
		Resolves();
	}
	UMaterialInterface* const Base = USomaLiquidMaterials::BaseMaterial(bIce ? ESomaLiquidSurface::CurrentIce : ESomaLiquidSurface::Current);
	UMaterialInstanceDynamic* const Part = Base ? UMaterialInstanceDynamic::Create(Base, Outer ? Outer : this) : nullptr;
	if (Part)
	{
		Dresses(*Part);
		Part->SetScalarParameterValue(TEXT("ColumnRuns"), Runs);
		Lent.Add(Part);
		TellsParts(true);
	}
	return Part;
}

void USomaLiquidPillarComponent::EndsCurrent(UMaterialInstanceDynamic* Ice, float At, float Over)
{
	if (Ice)
	{
		Ice->SetVectorParameterValue(TEXT("CurrentEnds"), FLinearColor(At, FMath::Max(Over, 1.f), 0.f));
	}
}

void USomaLiquidPillarComponent::SetsLights()
{
	AActor* const Has = GetOwner();
	const bool bLit = Has && State->bStarted && Shines > 0.f && IsVisible() && State->Filled > 0.0;
	if (bLit && Lamps.Num() == 0)
	{
		for (int32 n = 0; n < 2; ++n)
		{
			UPointLightComponent* const Lamp = NewObject<UPointLightComponent>(Has);
			Lamp->SetMobility(EComponentMobility::Movable);
			Lamp->SetCastShadows(false);
			// (the whole column is the lamp. Falling off by the square of the way from two points on its axis, its light was white on whatever floated close to one of them, and next to nothing beside it)
			Lamp->SetUseInverseSquaredFalloff(false);
			Lamp->SetLightFalloffExponent(SomaPillarShinesOff);
			Lamp->SetSpecularScale(SomaPillarGlints);
			Lamp->SetUsingAbsoluteScale(true);
			Lamp->SetupAttachment(this);
			Lamp->RegisterComponent();
			Lamps.Add(Lamp);
		}
	}
	for (int32 n = 0; n < Lamps.Num(); ++n)
	{
		if (UPointLightComponent* const Lamp = Lamps[n])
		{
			Lamp->SetVisibility(bLit);
			if (bLit)
			{
				// (as it falls the lamps come down with it, and go out)
				const double Stands = State->bFalls ? FMath::Max(1.0 - State->Spill.Down / FMath::Max(double(Height), 1.0), 0.0) : 1.0;
				Lamp->SetRelativeLocation(FVector(0.0, 0.0, double(Height) * Stands * (n == 0 ? 0.1 : 0.9)));
				Lamp->SetIntensity(Shines * float(State->Filled * Stands));
				Lamp->SetLightColor(FMath::Lerp(ShinesIn, SecondShinesIn, GetSecondLook()));
				Lamp->SetAttenuationRadius(ShinesFar);
				Lamp->SetSoftSourceRadius(SomaPillarLampWide * Radius);
			}
		}
	}
}

void USomaLiquidPillarComponent::SeesWithin(double From)
{
	if (!bSeenFromWithin || From < 0.0 || From > SomaPillarWithinFrom || !IsVisible() || !FApp::CanEverRender())
	{
		if (Within)
		{
			Within->bEnabled = false;
		}
		return;
	}
	if (!Within)
	{
		if (!MineOfWithin)
		{
			UMaterialInterface* const Base = GetOwner() ? USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Within) : nullptr;
			MineOfWithin = Base ? UMaterialInstanceDynamic::Create(Base, this) : nullptr;
		}
		if (!MineOfWithin)
		{
			return;
		}
		Within = NewObject<UPostProcessComponent>(GetOwner());
		Within->bUnbound = true;
		Within->Settings.AddBlendable(MineOfWithin, 1.f);
		Within->SetupAttachment(this);
		Within->RegisterComponent();
	}
	Within->bEnabled = true;
	USomaLiquidMaterials::ApplyLook(MineOfWithin, Told.Look);
	SomaColumnLit(*MineOfWithin, Glow, GlowDeep);
	Dyes(MineOfWithin);
	MineOfWithin->SetScalarParameterValue(TEXT("ColumnRipples"), Ripples * SomaColumnLively(Told.Behaviour));
	MineOfWithin->SetScalarParameterValue(TEXT("ColumnRuns"), Bubbles > 0 ? SomaPillarRuns : 0.f);
	Shapes(MineOfWithin, TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"));
}

// ---- its time

void USomaLiquidPillarComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (DeltaTime <= 0.f)
	{
		return;
	}
	const double Began = FPlatformTime::Seconds();
	// (whoever is told of something at the end may take this away)
	const TSharedPtr<FSomaPillarState> Lasts = State;
	FSomaPillarState& Its = *Lasts;
	LaysOut();
	Resolves();
	// (after a rest its first step is a frame long, and not as long as the rest was)
	const double Dt = FMath::Min(double(DeltaTime), 0.05), Spread = Its.DyedTo;
	Its.Clock += double(DeltaTime);
	Spreads(Dt);
	SetsLights();
	bool bNowFilled = false;
	const bool bFills = Its.Filled != Its.FillsTo;
	if (Its.bFalls)
	{
		bNowFilled = FallsOn(Dt);
	}
	else if (bFills)
	{
		Its.Filled = FMath::FInterpConstantTo(Its.Filled, Its.FillsTo, Dt, Its.FillsBy);
		Its.Sheet.Fills(Its.Filled);
		bNowFilled = Its.Filled == Its.FillsTo;
		if (bNowFilled)
		{
			SetsPull();
		}
	}
	const bool bThere = Its.Filled > 0.0;
	if (bParts && bThere && !Its.bFalls && Its.Clock >= Its.LooksAgain)
	{
		Its.LooksAgain = Its.Clock + SomaPillarLooksIn;
		FSomaColumnBodies::FBoxed Box;
		Box.In = FTransform(FVector(0.0, 0.0, 0.5 * double(Height)));
		Box.Half = FVector(double(Radius + Flares), double(Radius + Flares), 0.5 * double(Height));
		Its.Near.Looks(*this, Own(), MakeArrayView(&Box, 1), SomaPillarFar, Its.Clock);
	}
	bool bNear = false;
	Its.Bodies.Reset();
	Its.Rods.Reset();
	if (!Its.bFalls && (Its.Near.Who.Num() > 0 || Its.bArm || Its.Grips.Num() > 0))
	{
		bNear = Gathers(Dt);
	}

	FVector Eye = FVector::ZeroVector;
	const double From = SeenFrom(&Eye);
	const bool bSeen = bThere && From >= 0.0 && From < double(SwellsFor);
	const bool bActs = bThere && (Its.bFalls || Its.Rods.Num() > 0 || Its.bArm || Its.Grips.Num() > 0 || Its.Crowns.Num() > 0 || !Its.Sheet.IsCalm() || bFills);
	TArray<FSomaColumnTouch, TInlineAllocator<4>> Told2;
	if (bActs || bSeen)
	{
		if (!Its.bFalls)
		{
			Faces(Dt);
		}
		const FTransform In = Own();
		const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Dt / SomaPillarStep - 0.05), 1, Its.Rods.Num() > 0 ? SomaPillarMostSteps : 1);
		const double Each = Dt / double(Steps);
		for (int32 n = 0; n < Steps; ++n)
		{
			const double Ago = Each * double(Steps - 1 - n);
			Its.Shifted = Its.Rods;
			for (FSomaPillarSheet::FRod& Then : Its.Shifted)
			{
				Then.A -= Then.GoesA * Ago;
				Then.B -= Then.GoesB * Ago;
			}
			// (what lies over a body foams as it does: only an arm by itself has a say in that, until it has fallen back)
			Its.Sheet.Froths(Its.Grips.Num() > 0 ? double(FoamsAtBodies) : Its.ArmFoams, double(FoamsAtBodies));
			Its.Sheet.Steps(Each, Its.Shifted, Its.How, [&Its] { return double(Its.Chance.FRand()); });
			if (!Its.bFalls)
			{
				Throws(Each * double(n), Each);
			}
			for (const FSomaPillarSheet::FTouch& Touch : Its.Sheet.GetTouches())
			{
				if (!Its.Bodies.IsValidIndex(Touch.Rod))
				{
					continue;
				}
				const FSomaColumnBodies::FRod& Of = Its.Bodies[Touch.Rod];
				FSomaColumnBodies::FWho& Whose = Its.Near.Who[Of.Whose];
				const bool bNew = Its.Clock - Whose.Touched > double(TouchesAgainIn);
				Whose.Touched = Its.Clock;
				Whose.Since = bNew ? Its.Clock : Whose.Since;
				Whose.Ran = bNew ? FBox(ForceInit) : Whose.Ran;
				const double Fast = Touch.Goes.Size();
				if (Its.bAirRuns && Fast > 160.0 && Touch.Deep < 2.5 * Of.Radius && Its.Chance.FRand() < Each * 14.0)
				{
					// (air that goes in with it)
					Its.Air.Bursts(Touch.At - Touch.Out * Of.Radius, Touch.Goes * 0.35, Of.Radius, FMath::RoundToInt32(FMath::Clamp(Fast / 90.0, 2.0, 7.0)), 0.8 * double(BubbleSize), [&Its] { return double(Its.Chance.FRand()); });
				}
				if (!bNew)
				{
					continue;
				}
				FSomaColumnTouch& Is = Told2.AddDefaulted_GetRef();
				Its.Near.Names(Of, Is);
				Is.At = In.TransformPosition(Touch.At);
				Is.Along = float(Touch.At.Z);
				Is.Going = In.TransformVectorNoScale(Touch.Goes);
			}
		}
	}
	ThrowsCrowns(Dt);
	// (a body that has left the column isn't forgotten as long as water runs down it, wherever it goes)
	bool bRunsOn = false;
	for (FSomaColumnBodies::FWho& Each : Its.Near.Who)
	{
		if (bWashes && Told.Behaviour.bRinses && Each.HasRunning(Its.Clock, RunsOnFor))
		{
			Each.Seen = Its.Clock;
			bRunsOn = true;
		}
	}
	if (bWashes && Told.Behaviour.bRinses && Its.Washes.IsDue(Its.Clock))
	{
		Washes();
	}
	const bool bAir = Bubbles > 0 && bSeen && !Its.bFalls && From < double(BubbleSize) * SomaPillarBubblesFor;
	if (bAir)
	{
		Its.Air.Steps(Dt, MakeArrayView(Its.Rods).Left(Its.Bodies.Num()), Its.AirHow, bBubblesDrive, [&Its](const FVector& P) { return Its.Sheet.OffFrom(P); }, [&Its] { return double(Its.Chance.FRand()); });
		// (not in the first frame after a rest: whatever lay beside them then may have gone, and its side with it)
		if (Its.bAirRuns && Seethes > 0.f && From < double(SeethesFor) && Its.Air.GetGone().Num() > 0)
		{
			Boils();
		}
	}
	Its.bAirRuns = bAir;
	Its.bStale |= bActs || bSeen || !Its.bDrawn || (Surface && Surface->GetVisibleFlag() != (bThere && IsVisible()));
	if (Its.bStale && (From >= 0.0 || Its.bArm || !Its.bDrawn || Its.Clock >= Its.DrawsAgain))
	{
		// (Out of sight only now and then, for it to be known where it is and come into sight there. An arm that reaches out of it may come into the picture at any moment.)
		const double Wide = FMath::Max(double(Radius), 1.0);
		Draws(From < 0.0 || From > SomaPillarCoarseFor * Wide ? 2 : From > SomaPillarFineFor * Wide || (Its.Sheet.IsCalm() && !bActs) ? 1 : 0);
		Its.bStale = false;
		Its.DrawsAgain = Its.Clock + SomaPillarLooksIn;
	}
	if (bAir || !Its.bAirDrawn || (Its.bFalls && Airs && Airs->GetVisibleFlag() && Its.FallsLies >= 0.0))
	{
		DrawsBubbles(From, Eye);
	}
	SeesWithin(bThere && !Its.bFalls ? From : -1.0);
	CostMs = FMath::Lerp(CostMs, float((FPlatformTime::Seconds() - Began) * 1000.0), CostMs > 0.f ? 0.05f : 1.f);
	if (CVarSomaPillarTrace.GetValueOnGameThread() > 0 && FMath::FloorToInt64(Its.Clock) != FMath::FloorToInt64(Its.Clock - double(DeltaTime)))
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("pillar %s of %s: %d by %d points, %d of %d modes, reaches out %.0f cm, %d rods, %d bubbles, %d corners, %s%s, threw %d drops and took %d back, %.2f of it in its second look, %.3f ms, a swirl of %.2f"), *GetName(), *GetNameSafe(GetOwner()), Its.Sheet.GetRound(), Its.Sheet.GetRows(),
			Its.Sheet.GetModes(false), Its.Sheet.GetModes(true), Its.Sheet.GetReach(), Its.Rods.Num(), Its.Air.Get().Num(), Its.Drawn[Its.Shown].Mesh.Corners.Num(), bActs ? TEXT("moves") : bSeen ? TEXT("swells") : TEXT("rests"),
			bNear ? TEXT(", somebody near") : TEXT(""), Its.Threw, Its.Took, GetSecondLook(), CostMs, Its.SwirlBends);
		Its.Threw = Its.Took = 0;
	}
	if (bActs || bSeen || bNear || bRunsOn || Its.bStale || Its.Clock < Its.DropsUntil || Its.DyedTo != Spread)
	{
		SetComponentTickInterval(0.f);
	}
	else if (bThere && (bParts || FApp::CanEverRender()))
	{
		SetComponentTickInterval(float(SomaPillarLooksIn));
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
	if (bNowFilled)
	{
		OnFilled.Broadcast(this);
	}
}
