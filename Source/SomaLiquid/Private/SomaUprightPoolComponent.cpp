#include "SomaUprightPoolComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidAsset.h"
#include "SomaLiquidGuests.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquidOutlineComponent.h"
#include "SomaLiquidPipelines.h"
#include "SomaPlainMeshComponent.h"
#include "SomaSplashComponent.h"
#include "SomaSplashSheet.h"
#include "SomaUprightIce.h"
#include "SomaUprightSheet.h"

namespace
{
	/** So far before its opening and behind it, and past its edge, it looks for somebody (cm); how often (s); and whoever hasn't been seen there for so long is forgotten (s). */
	constexpr double SomaUprightFar = 160.0, SomaUprightBeside = 40.0, SomaUprightLooksIn = 0.25, SomaUprightForgets = 0.8;
	/** Heaving by itself it is drawn anew so often (s): it goes so slowly that no more can be seen. */
	constexpr float SomaUprightHeavesIn = 0.045f;
	/** How far apart the corners of its picture are, to the places of its surface. */
	constexpr double SomaUprightCorners = 1.2;

	/** So much of its own colour its strings show at the least (of 1). */
	constexpr float SomaUprightStringShows = 0.92f;
	/** With so much of it behind its surface (cm) what stands out of it shows as pale as what heaves on a pool. */
	constexpr float SomaUprightFull = 30.f;
	/** Its ice lies so far before its surface (cm), breaks so much wider than whoever goes through it is (cm), and says so often what it does (s). */
	constexpr double SomaUprightIceLies = 0.35, SomaUprightIceBreaks = 5.0, SomaUprightIceSays = 0.2;
	/** Whoever has gone in through a deep one and is taken away behind it moves the liquid for so long still (s), as if they went on: so what they have left closes behind them, and doesn't stop with them. */
	constexpr double SomaUprightGoesOn = 0.4, SomaUprightDeepFrom = 40.0;
	/** Of its own drops only those that get so far out (cm). A drop that falls back into it gives about so wide a place (cells) such a share of its pace, and most of that comes up round it again: a ring. Whatever is so far under is in it, however it goes (cm). */
	constexpr double SomaUprightLeastOut = 4.0, SomaUprightRingWide = 2.2, SomaUprightRing = 0.012, SomaUprightRingRound = 3.0, SomaUprightUnder = 3.0;
	/** What of them has come down beside its opening dries up within about so long (s). */
	constexpr float SomaUprightDries = 1.6f;
	/** And what of them lies on somebody goes no further from it with them than this (of how far out the furthest fly). */
	constexpr double SomaUprightOnThem = 0.35;
	/** Its slow heaving comes to rest within so long as cold comes, and begins again within so long once that has gone (s). */
	constexpr double SomaUprightCalms = 0.4, SomaUprightStirs = 3.0;

	/** A splash is reckoned over a surface that lies level (SomaSplashSheet.h): the pool's own space turned so that out of its opening is up there, and back. */
	FVector SomaUprightLaid(const FVector& Own) { return FVector(Own.Y, Own.Z, Own.X); }
	FVector SomaUprightStood(const FVector& Laid) { return FVector(Laid.Z, Laid.X, Laid.Y); }

	/** The same liquid, as one that leaves nothing on anybody, and drawn in this. */
	FSomaLiquid SomaUprightLeavesNothing(FSomaLiquid Is, UMaterialInterface* DrawnIn)
	{
		Is.Material = DrawnIn;
		Is.bLeavesFilm = false;
		Is.Behaviour.Clings = Is.Behaviour.Drags = Is.Behaviour.Pins = Is.Behaviour.Wets = Is.Behaviour.Stays = 0.f;
		return Is;
	}
}

struct FSomaUprightState
{
	/** Somebody whom it follows: by which shapes, on whose behalf, and where those were a moment ago. */
	struct FWho
	{
		FSomaLiquidGuest Is;
		TWeakObjectPtr<AActor> Who;
		TArray<FVector> WasA, WasB;
		/** How fast they go at first, where that is known, for they stood somewhere else a moment ago (in the world). */
		TOptional<FVector> Goes;
		/** When they were last found near, whether they are told of (and stay until they leave), and on which side of the surface their middle is (1: before it; 0: not known). */
		double Seen = 0.0;
		bool bTold = false;
		int32 Side = 0;
		/** They come out of it from one moment to the next, and it isn't laid over them yet. */
		bool bComesOut = false;
		/** The same shapes as the splash has them (HasDrops), with what it keeps of each from frame to frame. */
		TArray<FSomaSplashes::FRod> Cuts;
		/** How fast each of them went last (cm/s); and, once they are gone, for how long still the liquid goes as if they went on (s; 0: they are there). */
		TArray<FVector> GoesA, GoesB;
		double GoesOn = 0.0;
		/** It climbs along them: so far out by now, how far it is to, and how fast it goes there (cm, cm/s). */
		double Climbs = 0.0, ClimbsTo = 0.0, ClimbGoes = 0.0;
	};

	FSomaUprightSheet Sheet;
	FSomaUprightSheet::FHow How;
	FSomaUprightMesh Mesh, Lines;
	TArray<FWho> Who;
	TArray<FSomaUprightSheet::FRod> Rods, Told;
	FSomaSplashes Splashes;
	/** The rods that it is told of (GoesThrough), as the splash has them. */
	TArray<FSomaSplashes::FRod> ToldCuts;
	FRandomStream Chance = FRandomStream(7717);
	double Clock = 0.0, LooksAgain = 0.0;
	/** The opening as it was laid out: what a change is told by. And how high it goes (cm). */
	FVector4 LaidAs = FVector4(0.0, 0.0, 0.0, 0.0);
	double Top = 0.0;
	ESomaUprightShape LaidShape = ESomaUprightShape::Arched;
	bool bLaid = false, bDrawn = false, bLinesDrawn = false;
	/** Somebody among them comes out of it in this frame (FWho::bComesOut); and somebody has been taken away from it since its own drops were last looked after. */
	bool bDrapes = false;
	bool bTaken = false;
	int32 MadeOf = -1;
	/** What cold has done to it, and what that is drawn with: for each corner of Mesh where the ice is, what it says of itself, and when it set there. */
	FSomaUprightIce Ice;
	TArray<FVector> IceAt;
	TArray<FColor> IceSays;
	TArray<FVector2D> IceFroze;
	bool bIceDrawn = false;
	/** How far its heaving has come to rest under it (1: it lies still), the puffs of wind that are still to come, and when it last said what it does. */
	double Calm = 0.0, Puffs = 0.0, SaidAt = 0.0;
	/** What is told of at the end of this frame: who has gone through, and what its ice has done. */
	struct FPassed
	{
		TWeakObjectPtr<AActor> Who;
		FVector At = FVector::ZeroVector, Going = FVector::ZeroVector;
	};
	struct FIceDid
	{
		ESomaIce What = ESomaIce::Sets;
		FVector At = FVector::ZeroVector;
		float Area = 0.f;
	};
	TArray<FPassed> Passed;
	TArray<FIceDid> IceDid;
};

USomaUprightPoolComponent::USomaUprightPoolComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	State = MakeShared<FSomaUprightState>();
}

void USomaUprightPoolComponent::OnUnregister()
{
	USomaColds::Answers(this, false);
	if (Loose)
	{
		Loose->DestroyComponent();
		Loose = nullptr;
	}
	Super::OnUnregister();
}

void USomaUprightPoolComponent::OnRegister()
{
	Super::OnRegister();
	SomaLiquidPipelines::Readies(*this);
	USomaColds::Answers(this);
#if WITH_EDITORONLY_DATA
	TArray<FVector> Edge;
	const double Half = 0.5 * double(Wide);
	constexpr int32 Num = 32;
	for (int32 k = 0; k <= Num; ++k)
	{
		const double Y = -Half + 2.0 * Half * double(k) / double(Num);
		Edge.Add(FVector(0.0, Y, UpperAt(Y)));
	}
	for (int32 k = Num; k >= 0; --k)
	{
		const double Y = -Half + 2.0 * Half * double(k) / double(Num);
		Edge.Add(FVector(0.0, Y, LowerAt(Y)));
	}
	USomaLiquidOutlineComponent::Shows(*this, Outline, GetLiquid().Look, [Edge, Up = 0.4 * double(High)](const FTransform& Stands, USomaLiquidOutlineComponent::FLines& Out)
	{
		const FTransform Own(Stands.GetRotation(), Stands.GetLocation());
		TArray<FVector> Around;
		for (const FVector& Each : Edge)
		{
			Around.Add(Own.TransformPosition(Each));
		}
		Out.Around(Around);
		// (which way it faces)
		Out.Add(Own.TransformPosition(FVector(0.0, 0.0, Up)), Own.TransformPosition(FVector(30.0, 0.0, Up)));
	});
#endif
}

void USomaUprightPoolComponent::BeginPlay()
{
	Super::BeginPlay();
	// (before anything breaks out of it: making them isn't to cost a frame then)
	if (bSplashes && !bKeepsDrops)
	{
		FindsSplash();
	}
	// (whoever has told it already is not to be overruled)
	if (!bAsked)
	{
		Fill(bFull, true);
	}
	else if (bWanted && bKeepsDrops)
	{
		MakesLoose();
	}
}

void USomaUprightPoolComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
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

void USomaUprightPoolComponent::OnVisibilityChanged()
{
	Super::OnVisibilityChanged();
	if (Surface)
	{
		Surface->SetVisibility(IsVisible() && State->Sheet.GetFilled() > 0.0);
	}
}

FSomaLiquid USomaUprightPoolComponent::GetLiquid() const
{
	return LiquidAsset ? LiquidAsset->GetLiquid() : Preset == ESomaLiquidPreset::Custom || Preset == ESomaLiquidPreset::ByThickness ? Liquid : USomaLiquids::Preset(Preset);
}

// ---- its opening

void USomaUprightPoolComponent::SetOutline(TFunction<double(double Aside)> UpperEdge, TFunction<double(double Aside)> LowerEdge)
{
	Upper = MoveTemp(UpperEdge);
	Lower = MoveTemp(LowerEdge);
	State->bLaid = false;
	Wakes();
}

double USomaUprightPoolComponent::UpperAt(double Aside) const
{
	if (Upper)
	{
		return Upper(Aside);
	}
	const double Off = FMath::Min(FMath::Abs(Aside) / FMath::Max(0.5 * double(Wide), 1.0), 1.0), Round = FMath::Sqrt(1.0 - Off * Off), Tall = double(High);
	const double Sides = FMath::Clamp(double(Spring), 0.0, Tall);
	return Shape == ESomaUprightShape::Oval ? 0.5 * Tall * (1.0 + Round) : Sides + (Tall - Sides) * Round;
}

double USomaUprightPoolComponent::LowerAt(double Aside) const
{
	if (Upper)
	{
		return Lower ? Lower(Aside) : 0.0;
	}
	const double Off = FMath::Min(FMath::Abs(Aside) / FMath::Max(0.5 * double(Wide), 1.0), 1.0);
	return Shape == ESomaUprightShape::Oval ? 0.5 * double(High) * (1.0 - FMath::Sqrt(1.0 - Off * Off)) : 0.0;
}

void USomaUprightPoolComponent::LaysOut()
{
	const FVector4 As{ double(Wide), double(High), double(Spring), double(CellSize) };
	State->Sheet.Behind = FMath::Max(double(Deep) - 2.0, 1.0);
	State->Sheet.Slides = FMath::Min(double(Slides), State->Sheet.Behind);
	if (State->bLaid && State->LaidAs == As && State->LaidShape == Shape)
	{
		return;
	}
	State->bLaid = true;
	State->LaidAs = As;
	State->LaidShape = Shape;
	// Its outline, a place every two cm: how far within it a place is, is how far off the nearest of those.
	const double Half = 0.5 * double(Wide);
	TArray<FVector2D> Edge;
	double Top = 0.0;
	const auto Follows = [&](TFunctionRef<double(double)> Is)
	{
		FVector2D Last(-Half, Is(-Half));
		Edge.Add(Last);
		const int32 Num = FMath::CeilToInt32(double(Wide) / 2.0);
		for (int32 k = 1; k <= Num; ++k)
		{
			const double Y = -Half + double(Wide) * double(k) / double(Num);
			const FVector2D Next(Y, Is(Y));
			const int32 Between = FMath::CeilToInt32(FVector2D::Distance(Last, Next) / 2.0);
			for (int32 n = 1; n <= Between; ++n)
			{
				Edge.Add(FMath::Lerp(Last, Next, double(n) / double(Between)));
			}
			Last = Next;
			Top = FMath::Max(Top, Next.Y);
		}
	};
	Follows([this](double Y) { return UpperAt(Y); });
	Follows([this](double Y) { return LowerAt(Y); });
	for (const double Side : { -Half, Half })
	{
		const double From = LowerAt(Side), Tall = UpperAt(Side) - From;
		const int32 Num = FMath::CeilToInt32(FMath::Max(Tall, 0.0) / 2.0);
		for (int32 n = 1; n < Num; ++n)
		{
			Edge.Add(FVector2D(Side, From + Tall * double(n) / double(Num)));
		}
	}
	const double Filled = State->Sheet.GetFilled();
	const bool bWas = State->Sheet.IsLaid();
	State->Top = Top;
	SaysOpening(Mine);
	SaysOpening(MineIce);
	State->Sheet.Lays(double(Wide), Top, double(CellSize), [&](double Aside, double Up)
	{
		double Nearest = 1.e12;
		for (const FVector2D& Each : Edge)
		{
			Nearest = FMath::Min(Nearest, FMath::Square(Each.X - Aside) + FMath::Square(Each.Y - Up));
		}
		const bool bIn = FMath::Abs(Aside) < Half && Up > LowerAt(Aside) && Up < UpperAt(Aside);
		return FMath::Sqrt(Nearest) * (bIn ? 1.0 : -1.0);
	});
	State->Sheet.Fills(bWas ? Filled : 0.0);
	State->Sheet.Sets(double(Frozen));
	State->Mesh.Lays(double(Wide), SomaUprightCorners * double(CellSize), [this](double Y) { return UpperAt(Y); }, [this](double Y) { return LowerAt(Y); });
	State->Lines.LaysStrings();
	State->Ice.Forgets(State->Sheet);
	State->bDrawn = State->bLinesDrawn = State->bIceDrawn = false;
	if (Surface)
	{
		Surface->ClearAllMeshSections();
	}
}

void USomaUprightPoolComponent::SaysOpening(UMaterialInstanceDynamic* To) const
{
	if (To)
	{
		// (its mesh says how far it bulges at each corner; and a light that lies deep in it is seen in an opening as large as this)
		To->SetScalarParameterValue(TEXT("Bulges"), 1.f);
		To->SetScalarParameterValue(TEXT("OpensWide"), Wide);
		To->SetScalarParameterValue(TEXT("OpensHigh"), float(State->Top));
	}
}

void USomaUprightPoolComponent::Resolves()
{
	const FSomaLiquid Now = GetLiquid();
	if (bTold && USomaLiquids::Same(Now, Told))
	{
		return;
	}
	bTold = true;
	Told = Now;
	const bool bShallow = Deep < 20.f;
	const auto Wears = [this](int32 Section, bool bDrawn, TObjectPtr<UMaterialInstanceDynamic>& Slot, const FSomaLiquidLook& Look, bool bThinly)
	{
		if (Slot && Slot->Parent == USomaLiquidMaterials::MaterialFor(ESomaLiquidSurface::Pool, Look))
		{
			USomaLiquidMaterials::ApplyLook(Slot, Look, false, bThinly);
			return;
		}
		Slot = USomaLiquidMaterials::MakeMaterial(this, ESomaLiquidSurface::Pool, Look, false, bThinly);
		if (bDrawn && Surface && Slot && !Material)
		{
			Surface->SetMaterial(Section, Slot);
		}
	};
	if (Mine || !Material)
	{
		Wears(0, State->bDrawn, Mine, Now.Look, bShallow);
	}
	// (nobody sees into a string as into a pool: that takes all that is behind it to be more of the liquid, and a string before a dark room was a dark line)
	if (Mine)
	{
		FSomaLiquidLook Lines = Now.Look;
		Lines.PoolCovers = Lines.PoolCoversShallow = FMath::Max(Now.Look.PoolCovers, SomaUprightStringShows);
		Wears(1, State->bLinesDrawn, MineLines, Lines, false);
	}
	if (Mine)
	{
		// (what stands out of it is no crest that breaks: it is drawn out as a skin, and that is the clearer the less of the liquid there is behind it)
		Mine->SetScalarParameterValue(TEXT("RidesShow"), FMath::Square(FMath::Clamp(Deep / SomaUprightFull, 0.2f, 1.f)));
		SaysOpening(Mine);
	}
	Drops = !HasDrops() ? nullptr : Now.Material ? Now.Material.Get() : bKeepsDrops ? USomaLiquidMaterials::MakeMaterial(this, ESomaLiquidSurface::Loose, Now.Look) : USomaLiquidMaterials::MaterialFor(ESomaLiquidSurface::Loose, Now.Look);
	// (its ice is made of it anew when there is any)
	MineIce = nullptr;
	State->bIceDrawn = false;
}

// ---- what it is told

void USomaUprightPoolComponent::Wakes()
{
	// (at once: with the interval alone it would first wait out the one that it was sleeping by, and what moves it now would show up to a third of a second later)
	if (GetComponentTickInterval() > 0.f)
	{
		SetComponentTickIntervalAndCooldown(0.f);
	}
	SetComponentTickEnabled(true);
}

void USomaUprightPoolComponent::Fill(bool bIn, bool bAtOnce)
{
	bAsked = true;
	bWanted = bIn;
	if (bIn && bKeepsDrops && HasBegunPlay())
	{
		MakesLoose();
	}
	if (bAtOnce)
	{
		LaysOut();
		State->Sheet.Fills(bIn ? 1.0 : 0.0);
		State->bDrawn = false;
	}
	Wakes();
}

void USomaUprightPoolComponent::Comes(AActor* Who, FVector Going)
{
	if (!Who)
	{
		return;
	}
	// (of several meshes on them, or on whatever hangs on them, the one that speaks for them; or the capsule that they walk with, or all of a thing)
	USkeletalMeshComponent* Mesh = SomaLiquidGuests::Of(*Who);
	TArray<AActor*> Hang;
	Who->GetAttachedActors(Hang, true, true);
	for (const AActor* Each : Hang)
	{
		USkeletalMeshComponent* const Other = Each ? SomaLiquidGuests::Of(*Each) : nullptr;
		Mesh = Other && (!Mesh || SomaLiquidGuests::Speaks(*Other) > SomaLiquidGuests::Speaks(*Mesh)) ? Other : Mesh;
	}
	USceneComponent* const Is = Mesh ? static_cast<USceneComponent*>(Mesh) : Who->GetRootComponent();
	if (Is)
	{
		Knows(*Is, Who, Going.IsNearlyZero() ? nullptr : &Going);
		State->Who.FindByPredicate([Is](const FSomaUprightState::FWho& Each) { return Each.Is.Is == Is && Each.GoesOn <= 0.0; })->bTold = true;
		Wakes();
	}
}

void USomaUprightPoolComponent::Leaves(AActor* Who)
{
	const auto IsGone = [Who](const FSomaUprightState::FWho& Each) { return Each.GoesOn <= 0.0 && (!Each.Is.Is.IsValid() || !Each.Who.IsValid() || Each.Who == Who); };
	bool bAny = false;
	for (FSomaUprightState::FWho& Each : State->Who)
	{
		// (whoever was on their way in: the liquid that went along with them, and what followed them, doesn't stop because they are elsewhere now)
		const bool bIn = IsGone(Each) && double(Deep) > SomaUprightDeepFrom && Each.GoesA.Num() > 0 && Each.GoesA.Num() == Each.WasA.Num() && Each.GoesA[0].X < 0.0;
		bAny |= IsGone(Each);
		Each.GoesOn = bIn ? SomaUprightGoesOn : Each.GoesOn;
	}
	if (bAny)
	{
		State->bTaken = true;
		State->Who.RemoveAll(IsGone);
		if (State->Who.Num() == 0)
		{
			State->Sheet.LetsGo();
		}
		Wakes();
	}
}

void USomaUprightPoolComponent::Climb(AActor* Who, float Out, float Pace)
{
	const auto Is = [Who](const FSomaUprightState::FWho& Each) { return Each.Who == Who && Each.GoesOn <= 0.0; };
	if (Who && Out > 0.f && !State->Who.ContainsByPredicate(Is))
	{
		Comes(Who);
	}
	for (FSomaUprightState::FWho& Each : State->Who)
	{
		if (Is(Each))
		{
			Each.ClimbsTo = double(FMath::Max(Out, 0.f));
			Each.ClimbGoes = double(FMath::Max(Pace, 0.f));
		}
	}
	Wakes();
}

void USomaUprightPoolComponent::GoesThrough(FVector A, FVector B, float Radius, FVector Going)
{
	const FTransform In = Own();
	FSomaUprightSheet::FRod& Rod = State->Told.AddDefaulted_GetRef();
	Rod.A = In.InverseTransformPosition(A);
	Rod.B = In.InverseTransformPosition(B);
	Rod.GoesA = Rod.GoesB = In.InverseTransformVector(Going);
	Rod.Radius = double(Radius);
	Wakes();
}

void USomaUprightPoolComponent::Disturb(FVector At, float Height, float Radius)
{
	const FVector In = Own().InverseTransformPosition(At);
	LaysOut();
	State->Sheet.Heaps(In.Y, In.Z, double(Height), double(Radius));
	Wakes();
}

void USomaUprightPoolComponent::Push(FVector At, float Pace, float Radius)
{
	const FVector In = Own().InverseTransformPosition(At);
	LaysOut();
	State->Sheet.Pushes(In.Y, In.Z, double(Pace), double(Radius));
	Wakes();
}

void USomaUprightPoolComponent::SetFrozen(float Share)
{
	Frozen = FMath::Clamp(Share, 0.f, 1.f);
	State->Sheet.Sets(double(Frozen));
	Wakes();
}

// ---- what it says

float USomaUprightPoolComponent::GetFrozen(FVector At) const
{
	const FVector In = Own().InverseTransformPosition(At);
	return FMath::Max(Frozen, float(State->Ice.At(In.Y, In.Z, State->Sheet)));
}

bool USomaUprightPoolComponent::IsSolid(FVector At) const
{
	const FVector In = Own().InverseTransformPosition(At);
	return Frozen >= 1.f || State->Ice.IsSolidAt(In.Y, In.Z, State->Sheet);
}

float USomaUprightPoolComponent::GetSolid() const
{
	return Frozen >= 1.f ? 1.f : float(State->Ice.GetSolid());
}

float USomaUprightPoolComponent::GetFilled() const
{
	return State->Sheet.IsLaid() ? float(State->Sheet.GetFilled()) : 0.f;
}

bool USomaUprightPoolComponent::IsShut() const
{
	return State->Sheet.IsLaid() && State->Sheet.GetFilled() >= 1.0 && (State->bDrawn || !FApp::CanEverRender());
}

float USomaUprightPoolComponent::GetSwell() const
{
	return float(State->Sheet.GetSwell());
}

float USomaUprightPoolComponent::GetStandsOut(FVector At) const
{
	const FVector In = Own().InverseTransformPosition(At);
	return float(State->Sheet.HighAt(In.Y, In.Z));
}

bool USomaUprightPoolComponent::IsBefore(FVector At, float& OutFar) const
{
	const FVector In = Own().InverseTransformPosition(At);
	OutFar = float(In.X);
	return FMath::Abs(In.Y) < 0.5 * double(Wide) && In.Z > LowerAt(In.Y) && In.Z < UpperAt(In.Y);
}

// ---- who is there

void USomaUprightPoolComponent::Knows(USceneComponent& Is, AActor* Who, const FVector* Going)
{
	const USkeletalMeshComponent* const Mesh = Cast<USkeletalMeshComponent>(&Is);
	const UObject* const Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UObject* const Physics = Mesh ? Mesh->GetPhysicsAsset() : nullptr;
	FSomaUprightState::FWho* Its = State->Who.FindByPredicate([&Is](const FSomaUprightState::FWho& Each) { return Each.Is.Is == &Is && Each.GoesOn <= 0.0; });
	if (!Its || Its->Is.Of[0] != Asset || Its->Is.Of[1] != Physics)
	{
		if (!Its)
		{
			Its = &State->Who.AddDefaulted_GetRef();
			AddTickPrerequisiteComponent(&Is);
		}
		Its->Is.Takes(Is);
		Its->WasA.Reset();
		Its->WasB.Reset();
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s of %s may go through: %d shapes"), *GetPathName(), *Is.GetName(), *GetNameSafe(Is.GetOwner()), Its->Is.Shapes.Num());
	}
	Its->Who = Who;
	Its->Seen = State->Clock;
	if (Going)
	{
		Its->Goes = *Going;
		Its->WasA.Reset();
		Its->WasB.Reset();
		Its->Side = 0;
		Its->bComesOut = Own().InverseTransformVector(*Going).X > 0.0;
	}
}

void USomaUprightPoolComponent::Looks(bool bAtAll)
{
	const UWorld* const World = GetWorld();
	const FTransform In = Own();
	const double Tall = FMath::Max(State->Sheet.GetHigh(), 20.0);
	TArray<FOverlapResult> Hits;
	World->OverlapMultiByObjectType(Hits, In.TransformPosition(FVector(0.0, 0.0, 0.5 * Tall)), In.GetRotation(), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllDynamicObjects),
		FCollisionShape::MakeBox(FVector(SomaUprightFar, 0.5 * double(Wide) + SomaUprightBeside, 0.5 * Tall + SomaUprightBeside)));
	TArray<const AActor*, TInlineAllocator<8>> Asked;
	for (const FOverlapResult& Hit : Hits)
	{
		UPrimitiveComponent* const Comp = Hit.GetComponent();
		AActor* const Whose = Comp ? Comp->GetOwner() : nullptr;
		if (!Whose || Whose == GetOwner() || Comp->ComponentHasTag(USomaFluidComponent::PoursThroughTag))
		{
			continue;
		}
		if (Whose->IsA<APawn>() || Comp->IsA<USkinnedMeshComponent>())
		{
			// (whatever hangs on a character is some of them: whoever they hang on in the end)
			AActor* Most = Whose;
			while (AActor* const Above = Most->GetAttachParentActor())
			{
				Most = Above;
			}
			if (!Asked.Contains(Most))
			{
				Asked.Add(Most);
				const FSomaUprightState::FWho* const Known = State->Who.FindByPredicate([Most](const FSomaUprightState::FWho& Each) { return Each.Who == Most; });
				if (Known && !bAtAll)
				{
					continue;
				}
				const bool bWasTold = Known && Known->bTold;
				Comes(Most);
				if (FSomaUprightState::FWho* const Now = bWasTold ? nullptr : State->Who.FindByPredicate([Most](const FSomaUprightState::FWho& Each) { return Each.Who == Most; }))
				{
					Now->bTold = false;
				}
			}
		}
		else if (Comp->IsSimulatingPhysics())
		{
			Knows(*Comp, Whose, nullptr);
		}
	}
}

bool USomaUprightPoolComponent::Gathers(double Dt)
{
	FSomaUprightState& Its = *State;
	Its.Rods = MoveTemp(Its.Told);
	Its.Told.Reset();
	Its.ToldCuts.SetNum(HasDrops() ? Its.Rods.Num() : 0);
	for (int32 k = 0; k < Its.ToldCuts.Num(); ++k)
	{
		const FSomaUprightSheet::FRod& Rod = Its.Rods[k];
		FSomaSplashes::FRod& Cut = Its.ToldCuts[k];
		Cut.bKnown = true;
		Cut.Of = 1;
		Cut.Radius = Rod.Radius;
		Cut.A = SomaUprightLaid(Rod.A);
		Cut.B = SomaUprightLaid(Rod.B);
		Cut.WasA = SomaUprightLaid(Rod.A - Rod.GoesA * Dt);
		Cut.WasB = SomaUprightLaid(Rod.B - Rod.GoesB * Dt);
	}
	const FTransform In = Own();
	const double Near = SomaUprightFar + Its.Sheet.GetSwell();
	for (int32 n = Its.Who.Num() - 1; n >= 0; --n)
	{
		FSomaUprightState::FWho& Each = Its.Who[n];
		if (Each.GoesOn > 0.0)
		{
			// (they are gone: what is still about of them goes on as it went)
			Each.GoesOn -= Dt;
			if (Each.GoesOn <= 0.0)
			{
				Its.Who.RemoveAt(n);
				continue;
			}
			for (int32 k = 0; k < Each.WasA.Num(); ++k)
			{
				const double Radius = Each.Is.Shapes.IsValidIndex(k) ? Each.Is.Shapes[k].Radius : 0.0;
				if (Each.Cuts.IsValidIndex(k) && Each.Cuts[k].bKnown)
				{
					FSomaSplashes::FRod& Cut = Each.Cuts[k];
					Cut.WasA = Cut.A;
					Cut.WasB = Cut.B;
					Cut.A += SomaUprightLaid(Each.GoesA[k] * Dt);
					Cut.B += SomaUprightLaid(Each.GoesB[k] * Dt);
				}
				Each.WasA[k] += Each.GoesA[k] * Dt;
				Each.WasB[k] += Each.GoesB[k] * Dt;
				Its.Rods.Add({ Each.WasA[k], Each.WasB[k], Each.GoesA[k], Each.GoesB[k], Radius });
			}
			continue;
		}
		const FSphere Round = Each.Is.Round();
		const FVector Middle = In.InverseTransformPosition(Round.Center);
		// (how far off its opening they are at the least)
		const double Off = FVector(FMath::Abs(Middle.X), FMath::Max(FMath::Abs(Middle.Y) - 0.5 * double(Wide), 0.0), FMath::Max(FMath::Abs(Middle.Z - 0.5 * Its.Sheet.GetHigh()) - 0.5 * Its.Sheet.GetHigh(), 0.0)).Size() - Round.W;
		if (Each.Is.Is.IsValid() && Each.Is.IsThere() && Off < Near)
		{
			Each.Seen = Its.Clock;
		}
		else if (!Each.Is.Is.IsValid() || !Each.Who.IsValid() || (Its.Clock - Each.Seen > SomaUprightForgets && (!Each.bTold || Off > 3.0 * Near)))
		{
			Its.Who.RemoveAt(n);
			continue;
		}
		else
		{
			// (not there now, or too far off to be of any matter)
			Each.WasA.Reset();
			Each.WasB.Reset();
			Each.Cuts.Reset();
			continue;
		}
		Its.bDrapes |= Each.bComesOut;
		Each.bComesOut = false;
		const int32 Num = Each.Is.Shapes.Num();
		const bool bKnown = Each.WasA.Num() == Num;
		if (!bKnown)
		{
			Each.WasA.SetNumZeroed(Num);
			Each.WasB.SetNumZeroed(Num);
		}
		Each.GoesA.SetNumZeroed(Num);
		Each.GoesB.SetNumZeroed(Num);
		const FVector Goes = In.InverseTransformVector(Each.Goes.Get(FVector::ZeroVector));
		bool bByPace = false;
		// (it lets go at once, and falls back as anything does that stands out of it)
		Each.Climbs = Each.ClimbsTo <= 0.0 ? 0.0 : FMath::FInterpConstantTo(Each.Climbs, Each.ClimbsTo, Dt, Each.ClimbGoes);
		Each.Cuts.SetNum(HasDrops() ? Num : 0);
		for (int32 k = 0; k < Num; ++k)
		{
			FVector A, B;
			const FSomaLiquidGuest::FShape& One = Each.Is.Shapes[k];
			FSomaSplashes::FRod* const Cut = HasDrops() ? &Each.Cuts[k] : nullptr;
			if (!Each.Is.Places(One, A, B))
			{
				if (Cut)
				{
					// (one that isn't there now is as far away as can be, and nothing is known of it when it comes back)
					Cut->bKnown = false;
					Cut->Of = 0;
					Cut->Radius = 0.0;
					Cut->A = Cut->B = FVector(0.0, 0.0, 1.e6);
				}
				continue;
			}
			FSomaUprightSheet::FRod Rod;
			Rod.A = In.InverseTransformPosition(A);
			Rod.B = In.InverseTransformPosition(B);
			Rod.Radius = One.Radius;
			Rod.Climbs = Each.Climbs;
			Rod.GoesA = bKnown ? (Rod.A - Each.WasA[k]) / Dt : Goes;
			Rod.GoesB = bKnown ? (Rod.B - Each.WasB[k]) / Dt : Goes;
			bool bCame = bKnown && (!Cut || Cut->Of == 1);
			if (!bKnown || FMath::Max(Rod.GoesA.SizeSquared(), Rod.GoesB.SizeSquared()) > FMath::Square(SomaLiquidGuests::Fastest))
			{
				// (It is seen for the first time, or nobody goes that fast and it was put there. What physics moves says by itself how it goes.)
				FVector GoesA = FVector::ZeroVector, GoesB = FVector::ZeroVector;
				bCame = !Each.Goes.IsSet() && Each.Is.Moves(One, A, B, GoesA, GoesB);
				Rod.GoesA = bCame ? In.InverseTransformVector(GoesA) : Goes;
				Rod.GoesB = bCame ? In.InverseTransformVector(GoesB) : Goes;
				bByPace |= bCame && !bKnown;
			}
			if (Cut)
			{
				Cut->bKnown = bCame;
				Cut->Of = 1;
				Cut->Radius = Rod.Radius;
				Cut->A = SomaUprightLaid(Rod.A);
				Cut->B = SomaUprightLaid(Rod.B);
				Cut->WasA = SomaUprightLaid(Rod.A - Rod.GoesA * Dt);
				Cut->WasB = SomaUprightLaid(Rod.B - Rod.GoesB * Dt);
			}
			Each.WasA[k] = Rod.A;
			Each.WasB[k] = Rod.B;
			Each.GoesA[k] = Rod.GoesA;
			Each.GoesB[k] = Rod.GoesB;
			const double Is = Rod.A.X + Rod.B.X, Was = Is - (Rod.GoesA.X + Rod.GoesB.X) * Dt;
			if (bCame && Is * Was < 0.0 && (FMath::Min(Rod.A.X, Rod.B.X) >= Rod.Radius || FMath::Max(Rod.A.X, Rod.B.X) <= -Rod.Radius))
			{
				// (What has gone all through the opening since the last tick was in it on the way. The surface has it as it was when its middle came through.)
				const double Ago = Dt * Is / (Is - Was);
				Rod.A -= Rod.GoesA * Ago;
				Rod.B -= Rod.GoesB * Ago;
			}
			Its.Rods.Add(Rod);
		}
		Each.Goes.Reset();
		// (their middle has gone through: past the plane by a hand, so that whoever stands in it isn't told of again and again)
		const auto SideOf = [](double X, int32 Else) { return X > 8.0 ? 1 : X < -8.0 ? -1 : Else; };
		const int32 Side = SideOf(Middle.X, Each.Side);
		if (bByPace)
		{
			// (seen for the first time: it was on the side that it comes from)
			Each.Side = SideOf(Middle.X - Its.Rods.Last().GoesA.X * Dt, 0);
		}
		if (Each.Side != 0 && Side != Each.Side && Its.Sheet.GetFilled() > 0.5 && FMath::Abs(Middle.Y) < 0.5 * double(Wide))
		{
			Its.Passed.Add({ Each.Who, Round.Center, Its.Rods.Num() > 0 ? In.TransformVector(Its.Rods.Last().GoesA) : FVector::ZeroVector });
		}
		Each.Side = Side;
	}
	return Its.Rods.Num() > 0;
}

// ---- what they strike out of it

USomaSplashComponent* USomaUprightPoolComponent::FindsSplash()
{
	if (!Splash.IsValid())
	{
		Splash = USomaSplashComponent::Of(this, true);
		if (USomaFluidComponent* const To = Splash.IsValid() ? Splash->MakeDrops() : nullptr)
		{
			// (what leaves in this frame is stepped in this frame)
			To->AddTickPrerequisiteComponent(this);
		}
	}
	return Splash.Get();
}

USomaFluidComponent* USomaUprightPoolComponent::MakesLoose()
{
	if (!Loose && GetOwner() && GetWorld() && GetWorld()->IsGameWorld())
	{
		Loose = NewObject<USomaFluidComponent>(GetOwner(), USomaFluidComponent::ClassToMake(), NAME_None, RF_Transient);
		Loose->bByItself = true;
		Loose->ParticleSize = DropSize;
		Loose->SkinCell = 0.7f;
		Loose->MostParticles = FMath::Clamp(3 * MostDrops, 1000, 60000);
		Loose->bOldestMakesRoom = true;
		// (as a splash: no deeper than a few drops, and most of it flies by itself)
		Loose->MostPressRounds = 15;
		Loose->MostSteps = 2;
		// (it lies nowhere, knocks nobody about, and the level's gravity is not its own)
		Loose->bRestsSeen = Loose->bRestsUnseen = false;
		Loose->bPushes = false;
		Loose->DriesIn = SomaUprightDries;
		Loose->RegisterComponent();
		// (what leaves in this frame is stepped in this frame)
		Loose->AddTickPrerequisiteComponent(this);
		Loose->OnBeforeSteps.AddWeakLambda(this, [this](float) { TakesBack(); });
	}
	if (Loose)
	{
		const FTransform In = Own();
		Loose->Gravity = In.TransformVector(FVector(-double(DropsFall), 0.0, 0.0));
		// (and before a pool that is lit from within each of its drops shows that light, as a lens does)
		UMaterialInstanceDynamic* Each = Told.Material ? nullptr : Cast<UMaterialInstanceDynamic>(Drops);
		if (!Each && bTold && !Told.Material)
		{
			// (it was told only now to keep them)
			Drops = Each = USomaLiquidMaterials::MakeMaterial(this, ESomaLiquidSurface::Loose, Told.Look);
		}
		if (Each)
		{
			SaysOpening(Each);
			Each->SetVectorParameterValue(TEXT("LitAt"), In.GetLocation());
			Each->SetVectorParameterValue(TEXT("LitOut"), In.GetUnitAxis(EAxis::X));
			Each->SetVectorParameterValue(TEXT("LitUp"), In.GetUnitAxis(EAxis::Z));
		}
	}
	return Loose;
}

void USomaUprightPoolComponent::TakesBack()
{
	FSomaUprightState& Its = *State;
	const FTransform In = Own();
	const double Half = 0.5 * double(Wide), Near = 0.5 * double(DropSize), Radius = SomaUprightRingWide * FMath::Max(Its.Sheet.GetStepY(), Its.Sheet.GetStepZ()), Furthest = Its.Sheet.GetSwell() + double(DropSize);
	// It leaves nothing on anybody. What lies on whoever has been put somewhere else doesn't go there with them, and what whoever comes out of it has before them, where its gravity presses it on them, they lose on their first step.
	const double OnThem = Its.bTaken ? -UE_DOUBLE_BIG_NUMBER : SomaUprightOnThem * double(DropsReach);
	Its.bTaken = false;
	int32 OffThem = 0;
	const int32 Went = Loose->TakeWhere([&](int32, const FVector& At, const FVector& Going, bool bOnBody)
	{
		const FVector Is = In.InverseTransformPosition(At);
		if (bOnBody && Is.X > OnThem)
		{
			++OffThem;
			return true;
		}
		if (Is.X > Furthest)
		{
			return false;
		}
		if (FMath::Abs(Is.Y) >= Half || Is.Z <= LowerAt(Is.Y) || Is.Z >= UpperAt(Is.Y))
		{
			// (in the stone beside its opening, or behind that)
			return Is.X < -SomaUprightUnder;
		}
		const double Under = Its.Sheet.HighAt(Is.Y, Is.Z) - Is.X, Pace = In.InverseTransformVectorNoScale(Going).X - Its.Sheet.PaceAt(Is.Y, Is.Z);
		if (Under < -Near || (Pace >= 0.0 && Under < SomaUprightUnder))
		{
			return false;
		}
		if (Pace < 0.0)
		{
			Its.Sheet.Rings(Is.Y, Is.Z, SomaUprightRing * Pace, Radius, SomaUprightRingRound);
		}
		return true;
	});
	NumBack += Went - OffThem;
}

void USomaUprightPoolComponent::Throws(double Dt)
{
	FSomaUprightState& Its = *State;
	// (the splash wants all of them in one row)
	TArray<FSomaSplashes::FRod> All;
	for (FSomaSplashes::FRod& Cut : Its.ToldCuts)
	{
		All.Add(MoveTemp(Cut));
	}
	for (FSomaUprightState::FWho& Each : Its.Who)
	{
		for (FSomaSplashes::FRod& Cut : Each.Cuts)
		{
			All.Add(MoveTemp(Cut));
		}
	}
	const bool bAny = All.Num() > 0 || Its.Splashes.IsBusy();
	const USomaSplashComponent* const By = bAny && !bKeepsDrops ? FindsSplash() : nullptr;
	USomaFluidComponent* const To = !bAny ? nullptr : bKeepsDrops ? MakesLoose() : By ? Splash->MakeDrops() : nullptr;
	if (To)
	{
		FSomaSplashes::FHow How;
		How.Strikes = double(By ? By->Strikes : Strikes);
		How.MostDrops = double(By ? By->MostDrops : MostDrops);
		How.Least = By ? double(By->LeastHeight) : SomaUprightLeastOut;
		How.Falls = By ? How.Falls : double(DropsFall);
		How.Reaches = By ? 0.0 : double(DropsReach);
		How.Jets = By ? How.Jets : double(FMath::Max(Jets, 1.f));
		How.Size = FMath::Pow(double(To->GetParticleVolume()), 1.0 / 3.0);
		How.Viscosity = double(Told.Behaviour.Viscosity);
		const FTransform In = Own();
		int32 Kind = INDEX_NONE;
		NumThrown += Its.Splashes.Step(MakeArrayView(All), Dt, How,
			[this](const FVector& At) { return FMath::Abs(At.X) < 0.5 * double(Wide) && At.Y > LowerAt(At.X) && At.Y < UpperAt(At.X); },
			[&Its]() { return double(Its.Chance.FRand()); },
			[&](const FVector& At, const FVector& Goes, double When)
			{
				Kind = Kind == INDEX_NONE ? To->AddLiquidOf(By ? Told : SomaUprightLeavesNothing(Told, Drops)) : Kind;
				// (out of the surface as that stands there, however far it has been drawn out)
				const FVector Leaves = In.TransformPosition(SomaUprightStood(FVector(At.X, At.Y, FMath::Max(Its.Sheet.HighAt(At.X, At.Y), 0.0) + At.Z))), Way = In.TransformVector(SomaUprightStood(Goes));
				return To->AddParticle(Kind, Leaves - Way * When, Way, float(When));
			}).Drops;
	}
	int32 Next = 0;
	for (FSomaSplashes::FRod& Cut : Its.ToldCuts)
	{
		Cut = MoveTemp(All[Next++]);
	}
	for (FSomaUprightState::FWho& Each : Its.Who)
	{
		for (FSomaSplashes::FRod& Cut : Each.Cuts)
		{
			Cut = MoveTemp(All[Next++]);
		}
	}
}

// ---- its ice

bool USomaUprightPoolComponent::Chill_Implementation(const FSomaCold& Cold)
{
	FSomaUprightState& Its = *State;
	const UWorld* const World = GetWorld();
	if (Freezes <= 0.f || !World || !World->IsGameWorld() || !(bWanted || Its.Sheet.GetFilled() > 0.0) || (Cold.Much < 0.f && !Its.Ice.IsAny()))
	{
		return false;
	}
	// (is it near it at all: a cold elsewhere in the level is told to every pool there is)
	const FTransform In = Own();
	if (!Cold.GetBox().Intersect(FBox(FVector(-20.0, -0.5 * double(Wide), 0.0), FVector(40.0, 0.5 * double(Wide), double(High))).TransformBy(In)))
	{
		return false;
	}
	LaysOut();
	Resolves();
	const double Readily = double(Freezes) * double(FMath::Max(Told.Behaviour.Freezes, 0.f));
	if (Its.Sheet.GetFilled() < 1.0 || (Cold.Much > 0.f && Readily <= 0.0) || !Its.Ice.Takes(Cold, In, Its.Sheet, Readily, Told.Behaviour.Hardens >= 1.f, World->GetTimeSeconds()))
	{
		return false;
	}
	if (Cold.Ruffles > 0.f)
	{
		// The wind that comes with it, as over a pool in a floor (USomaPoolIceComponent): puffs here and there under it, some three dozen a second to a square metre. What is hard already doesn't mind them (the sheet knows).
		const FSomaColdReach Reach(Cold);
		Its.Puffs = FMath::Min(Its.Puffs + 36.0 * 1.e-4 * double(Wide) * double(High) * double(World->GetDeltaSeconds()), 60.0);
		for (; Its.Puffs >= 1.0; Its.Puffs -= 1.0)
		{
			const double Y = (double(Its.Chance.FRand()) - 0.5) * double(Wide), Z = double(Its.Chance.FRand()) * double(High);
			const double Share = double(Reach.At(In.TransformPosition(FVector(Its.Sheet.HighAt(Y, Z), Y, Z))));
			if (Share > 0.02)
			{
				Its.Sheet.Heaps(Y, Z, -double(Cold.Ruffles) * FMath::Min(2.0 * Share, 1.0), double(Its.Chance.FRandRange(8.f, 18.f)));
			}
		}
	}
	Wakes();
	return true;
}

void USomaUprightPoolComponent::Thaws(double Dt)
{
	FSomaUprightState& Its = *State;
	Its.Calm = FMath::Clamp(Its.Calm + Dt * (Its.Ice.IsAny() ? 1.0 / SomaUprightCalms : -1.0 / SomaUprightStirs), 0.0, 1.0);
	if (!Its.Ice.IsAny())
	{
		return;
	}
	if (Its.Sheet.GetFilled() < 1.0)
	{
		// (its liquid runs out from under it)
		Its.Ice.Forgets(Its.Sheet);
		return;
	}
	// Whoever is in its surface has broken through it there: as wide as they are where they go through, and a little more.
	for (const FSomaUprightSheet::FRod& Rod : Its.Rods)
	{
		const int32 Num = FMath::Clamp(FMath::CeilToInt32(FVector::Dist(Rod.A, Rod.B) / (0.5 * Rod.Radius + 2.0)), 1, 24);
		for (int32 k = 0; k <= Num; ++k)
		{
			const FVector Is = FMath::Lerp(Rod.A, Rod.B, double(k) / double(Num));
			const double Off = Is.X - Its.Sheet.HighAt(Is.Y, Is.Z);
			if (FMath::Abs(Off) < Rod.Radius)
			{
				Its.Ice.Breaks(Is.Y, Is.Z, FMath::Sqrt(FMath::Square(Rod.Radius) - Off * Off) + SomaUprightIceBreaks, Its.Sheet);
			}
		}
	}
	Its.Ice.Goes(Dt, Its.Sheet);
	if (Its.Ice.IsAny() && Its.Clock - Its.SaidAt < SomaUprightIceSays)
	{
		return;
	}
	Its.SaidAt = Its.Clock;
	static const IConsoleVariable* const Trace = IConsoleManager::Get().FindConsoleVariable(TEXT("soma.IceTrace"));
	const bool bTraces = Trace && Trace->GetInt() > 0;
	const double Now = GetWorld()->GetTimeSeconds();
	for (const ESomaIce Each : { ESomaIce::Sets, ESomaIce::Cracks, ESomaIce::Gives })
	{
		int32 Places = 0;
		FVector At;
		if (!Its.Ice.TakesNews(Each, Places, At))
		{
			continue;
		}
		const FVector There = Own().TransformPosition(At);
		const float Area = float(double(Places) * Its.Sheet.GetStepY() * Its.Sheet.GetStepZ());
		if (bTraces)
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: ice t=%.2f  %.0f cm2 of it %s at %s"), *GetPathName(), Now, Area,
				Each == ESomaIce::Sets ? TEXT("sets") : Each == ESomaIce::Cracks ? TEXT("cracks") : TEXT("gives way"), *There.ToCompactString());
		}
		Its.IceDid.Add({ Each, There, Area });
	}
	if (bTraces)
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("%s: ice t=%.2f  %.0f %% of it solid, its waves up to %.1f cm"), *GetPathName(), Now, 100.0 * Its.Ice.GetSolid(), Its.Sheet.GetSwell());
	}
}

void USomaUprightPoolComponent::DrawsIce()
{
	FSomaUprightState& Its = *State;
	const bool bIce = Its.Ice.IsAny();
	if (!bIce)
	{
		// (what is there of it is asked, and not bIceDrawn: its liquid may have changed as the last of its ice went)
		if (Surface->IsMeshSectionVisible(2))
		{
			Surface->SetMeshSectionVisible(2, false);
		}
		return;
	}
	if (!IceMaterial && !MineIce)
	{
		// (the plugin's isn't there: a sheet in the pool's own is seen to lie on it, at least)
		MineIce = USomaLiquidMaterials::MakeMaterial(this, ESomaLiquidSurface::Ice, Told.Look, false, Deep < 20.f);
		if (MineIce)
		{
			MineIce->SetScalarParameterValue(TEXT("IceSets"), Told.Behaviour.Hardens >= 1.f ? 1.f : 0.f);
			MineIce->SetScalarParameterValue(TEXT("RidesShow"), FMath::Square(FMath::Clamp(Deep / SomaUprightFull, 0.2f, 1.f)));
			SaysOpening(MineIce);
		}
		else
		{
			MineIce = Mine;
		}
	}
	Its.Ice.Paints(Its.Mesh, Its.Sheet, Its.IceSays, Its.IceFroze);
	const int32 Num = Its.Mesh.Corners.Num();
	Its.IceAt.SetNumUninitialized(Num);
	for (int32 k = 0; k < Num; ++k)
	{
		Its.IceAt[k] = Its.Mesh.Corners[k] + Its.Mesh.Normals[k] * SomaUprightIceLies;
	}
	const TArray<FVector2D> None;
	if (!Its.bIceDrawn)
	{
		// (its feathers and its floes stand out along its own two sides, aside and up)
		TArray<FProcMeshTangent> Along;
		Along.Init(FProcMeshTangent(FVector(0.0, 1.0, 0.0), false), Num);
		Surface->CreateMeshSection(2, Its.IceAt, Its.Mesh.Triangles, Its.Mesh.Normals, Its.Mesh.Places, Its.IceFroze, None, None, Its.IceSays, Along, false);
		if (UMaterialInterface* const In = IceMaterial ? IceMaterial.Get() : static_cast<UMaterialInterface*>(MineIce.Get()))
		{
			Surface->SetMaterial(2, In);
		}
		Its.bIceDrawn = true;
	}
	else
	{
		Surface->UpdateMeshSection(2, Its.IceAt, Its.Mesh.Normals, None, Its.IceFroze, None, None, Its.IceSays, TArray<FProcMeshTangent>());
	}
	if (!Surface->IsMeshSectionVisible(2))
	{
		Surface->SetMeshSectionVisible(2, true);
	}
}

// ---- its picture

bool USomaUprightPoolComponent::IsSeenNear() const
{
	const UWorld* const World = GetWorld();
	if (!Surface || !World || !FApp::CanEverRender() || !Surface->WasRecentlyRendered(0.4f))
	{
		return false;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* const Player = It->Get();
		if (Player && Player->PlayerCameraManager && FVector::DistSquared(Player->PlayerCameraManager->GetCameraLocation(), GetComponentLocation() + GetUpVector() * (0.5 * double(High))) < FMath::Square(double(HeavesFor)))
		{
			return true;
		}
	}
	return false;
}

void USomaUprightPoolComponent::Draws()
{
	AActor* const Has = GetOwner();
	if (!Has || !FApp::CanEverRender())
	{
		return;
	}
	FSomaUprightState& Its = *State;
	const bool bThere = Its.Sheet.GetFilled() > 0.0;
	if (!Surface && bThere)
	{
		Surface = NewObject<USomaPlainMeshComponent>(Has);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCastShadow(false);
		Surface->SetUsingAbsoluteScale(true);
		Surface->SetupAttachment(this);
		Surface->RegisterComponent();
	}
	if (!Surface)
	{
		return;
	}
	if (Surface->GetVisibleFlag() != (bThere && IsVisible()))
	{
		Surface->SetVisibility(bThere && IsVisible());
	}
	if (!bThere)
	{
		return;
	}
	const TArray<FVector2D> None;
	const auto Puts = [this, &None](int32 Section, const FSomaUprightMesh& Mesh, bool& bDrawn)
	{
		if (!bDrawn)
		{
			// (the small ripples of its picture stand out along the surface's own two sides, aside and up. A string's go along it, which is the way out of the opening, as Unreal has it where nothing is said)
			TArray<FProcMeshTangent> Along;
			Along.Init(FProcMeshTangent(FVector(0.0, 1.0, 0.0), false), Section > 0 ? 0 : Mesh.Corners.Num());
			Surface->CreateMeshSection(Section, Mesh.Corners, Mesh.Triangles, Mesh.Normals, Mesh.Places, Mesh.Bulges, None, None, Mesh.Says, Along, false);
			UMaterialInterface* const In = Material ? Material.Get() : static_cast<UMaterialInterface*>(Section > 0 ? MineLines.Get() : Mine.Get());
			if (In)
			{
				Surface->SetMaterial(Section, In);
			}
			bDrawn = true;
		}
		else
		{
			Surface->UpdateMeshSection(Section, Mesh.Corners, Mesh.Normals, None, Mesh.Bulges, None, None, Mesh.Says, TArray<FProcMeshTangent>());
		}
	};
	Its.Mesh.Takes(Its.Sheet, double(Heaves) * (1.0 - double(Frozen)) * (1.0 - Its.Calm), Its.Clock);
	Puts(0, Its.Mesh, Its.bDrawn);
	DrawsIce();
	const bool bStrings = Its.Sheet.GetStrings().Num() > 0;
	if (bStrings)
	{
		Its.Lines.TakesStrings(Its.Sheet);
		Puts(1, Its.Lines, Its.bLinesDrawn);
	}
	if (Its.bLinesDrawn && Surface->IsMeshSectionVisible(1) != bStrings)
	{
		Surface->SetMeshSectionVisible(1, bStrings);
	}
}

// ---- its time

void USomaUprightPoolComponent::Paces(bool bBusy)
{
	if (bBusy)
	{
		SetComponentTickInterval(0.f);
		return;
	}
	const bool bFilled = State->Sheet.GetFilled() > 0.0, bHeaves = bFilled && Heaves > 0.f && Frozen < 1.f;
	// (somebody whom it has been told of may still come up to it)
	if (!bHeaves && !(bFilled && (bLooks || State->Who.Num() > 0)))
	{
		SetComponentTickEnabled(false);
		return;
	}
	SetComponentTickInterval((bHeaves || bLooks) && IsSeenNear() ? SomaUprightHeavesIn : float(SomaUprightLooksIn));
}

void USomaUprightPoolComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (DeltaTime <= 0.f)
	{
		return;
	}
	const double Began = FPlatformTime::Seconds();
	FSomaUprightState& Its = *State;
	LaysOut();
	Resolves();
	Its.How = FSomaUprightSheet::FHow::Of(Told.Behaviour, double(Pulls), double(Deep));
	Its.Clock += double(DeltaTime);
	// (after a rest its first step is a frame long, and not as long as the rest was)
	const double Dt = FMath::Min(double(DeltaTime), 0.05);
	bool bBusy = false;
	const double Wants = bWanted ? 1.0 : 0.0, Is = Its.Sheet.GetFilled();
	if (Wants != Is)
	{
		const double By = Dt / FMath::Max(double(FillsIn), 0.05);
		Its.Sheet.Fills(Wants > Is ? FMath::Min(Is + By, 1.0) : FMath::Max(Is - By, 0.0));
		bBusy = true;
	}
	if (bLooks && Its.Sheet.GetFilled() > 0.0)
	{
		// (at each of its ticks for whoever has only just come, for what is quick is through it before long)
		const bool bAtAll = Its.Clock >= Its.LooksAgain;
		Its.LooksAgain = bAtAll ? Its.Clock + SomaUprightLooksIn : Its.LooksAgain;
		Looks(bAtAll);
	}
	const bool bNear = Gathers(double(DeltaTime));
	Thaws(double(DeltaTime));
	if (HasDrops() && Its.Sheet.GetFilled() > 0.5 && Frozen < 1.f)
	{
		Throws(double(DeltaTime));
	}
	const bool bWasStill = Its.Sheet.IsStill() && Its.Sheet.GetStrings().Num() == 0;
	if ((bNear || !bWasStill) && Its.Sheet.GetFilled() > 0.0)
	{
		const FVector Falls = Own().InverseTransformVector(FVector(0.0, 0.0, double(GetWorld()->GetGravityZ())));
		if (Its.bDrapes)
		{
			Its.bDrapes = false;
			Its.Sheet.Drapes(Its.Rods, Its.How);
		}
		Its.Sheet.Steps(Dt, Its.Rods, Its.How, Falls, [&Its]() { return double(Its.Chance.FRand()); });
	}
	const bool bMoves = !(Its.Sheet.IsStill() && Its.Sheet.GetStrings().Num() == 0);
	// (somebody near it who hasn't come to it yet: it looks at every one of their steps, but is drawn only as it heaves)
	const bool bIce = Its.Ice.TakesChange();
	const bool bDrops = Loose && Loose->GetNumParticles() > 0;
	bBusy |= bNear || bMoves || bDrops || Its.Splashes.IsBusy() || Its.Ice.IsAny();
	if (Loose && Loose->IsComponentTickEnabled() != (bBusy || Its.Who.Num() > 0))
	{
		// (with nobody near and nothing in the air it has nothing to look after)
		Loose->SetComponentTickEnabled(!Loose->IsComponentTickEnabled());
	}
	const bool bHeaves = Heaves > 0.f && Frozen < 1.f && IsSeenNear();
	if (Wants != Is || bMoves || !bWasStill || bHeaves || bIce || !Its.bDrawn)
	{
		Draws();
	}
	Paces(bBusy);
	CostMs = FMath::Lerp(CostMs, float((FPlatformTime::Seconds() - Began) * 1000.0), CostMs > 0.f ? 0.05f : 1.f);
	Tells();
}

void USomaUprightPoolComponent::Tells()
{
	if (State->Passed.Num() == 0 && State->IceDid.Num() == 0)
	{
		return;
	}
	const TArray<FSomaUprightState::FPassed> Passed = MoveTemp(State->Passed);
	const TArray<FSomaUprightState::FIceDid> IceDid = MoveTemp(State->IceDid);
	State->Passed.Reset();
	State->IceDid.Reset();
	USomaColds* const Colds = IceDid.Num() > 0 ? USomaColds::Of(this) : nullptr;
	// (whoever hears of one may take this away: then there is nothing more to tell)
	for (const FSomaUprightState::FPassed& Each : Passed)
	{
		if (IsRegistered())
		{
			OnPassed.Broadcast(this, Each.Who.Get(), Each.At, Each.Going);
		}
	}
	for (const FSomaUprightState::FIceDid& Each : IceDid)
	{
		if (Colds && IsRegistered())
		{
			Colds->OnIce.Broadcast(this, Each.What, Each.At, Each.Area);
		}
	}
}
