#include "SomaLiquidComponent.h"

#include "SomaWetCoat.h"
#include "SomaWetMap.h"
#include "Algo/Count.h"

#include "Async/ParallelFor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "ProceduralMeshComponent.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidAsset.h"
#include "SomaLiquidGuests.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquidOutlineComponent.h"
#include "SomaLiquidPipelines.h"
#include "SomaLiquidWash.h"
#include "SomaLiquids.h"
#include "SomaPlainMeshComponent.h"
#include "SomaPoolIceComponent.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<int32> CVarSomaLiquidTrace(TEXT("soma.LiquidTrace"), 0,
	TEXT("1: each pool of liquid writes once a second what each part of its work took (LogSomaLiquid, 'pool work')."));

USomaLiquidComponent::USomaLiquidComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// (after the bodies' poses for the frame are final: what is under the surface is what is drawn under it)
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

static TWeakObjectPtr<UClass> SomaLiquidMadeOf;

void USomaLiquidComponent::SetClassToMake(TSubclassOf<USomaLiquidComponent> Class)
{
	SomaLiquidMadeOf = Class.Get();
}

TSubclassOf<USomaLiquidComponent> USomaLiquidComponent::ClassToMake()
{
	UClass* Is = SomaLiquidMadeOf.Get();
	return Is && Is->IsChildOf(StaticClass()) ? Is : StaticClass();
}

void USomaLiquidComponent::FindBodies()
{
	Stands.Reset();
	Walkers.Reset();
	const UWorld* World = GetWorld();
	if (!World || !bReady)
	{
		return;
	}
	// (whoever may be in it before this is asked again)
	constexpr double Soon = 200.0;
	const double Deep = 0.5 * (double(Depth) + Falls);
	TArray<FOverlapResult> Hits;
	World->OverlapMultiByObjectType(Hits, Middle - FVector(0.0, 0.0, Deep), FRotationMatrix::MakeFromXZ(AxisX, FVector::UpVector).ToQuat(),
		FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllDynamicObjects), FCollisionShape::MakeBox(FVector(HalfX, HalfY, Deep) + Soon));
	for (const FOverlapResult& Hit : Hits)
	{
		UPrimitiveComponent* Comp = Hit.GetComponent();
		const APawn* Pawn = Comp ? Cast<APawn>(Comp->GetOwner()) : nullptr;
		if (Comp && Comp->GetOwner() != GetOwner() && (Pawn ? Comp == Pawn->GetRootComponent() : Comp->IsSimulatingPhysics()) && !Stands.ContainsByPredicate([Comp](const FStands& Each) { return Each.Is.Get() == Comp; }))
		{
			Stands.Add({ Comp, Pawn != nullptr });
			if (Pawn)
			{
				Walkers.Add(Comp);
			}
		}
	}
}

bool USomaLiquidComponent::LooksAtSurface(double Dt)
{
	AtSurface.Reset();
	const UWorld* World = GetWorld();
	if (!World || bLies)
	{
		return false;
	}
	// (whoever is further off than that isn't in it in the next frame either)
	const double Far = FMath::Max(SomaLiquidGuests::Fastest * Dt, 100.0);
	TArray<FOverlapResult> Hits;
	World->OverlapMultiByObjectType(Hits, Middle, FRotationMatrix::MakeFromXZ(AxisX, FVector::UpVector).ToQuat(), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllDynamicObjects),
		FCollisionShape::MakeBox(FVector(HalfX, HalfY, 0.0) + Far));
	bool bNew = false;
	for (const FOverlapResult& Hit : Hits)
	{
		UPrimitiveComponent* Comp = Hit.GetComponent();
		const APawn* Pawn = Comp ? Cast<APawn>(Comp->GetOwner()) : nullptr;
		if (Comp && Comp->GetOwner() != GetOwner() && (Comp->IsA<USkinnedMeshComponent>() || (Pawn && Comp == Pawn->GetRootComponent()) || Comp->IsSimulatingPhysics()))
		{
			AtSurface.Add(Comp);
			bNew |= !Met.Contains(Comp);
		}
	}
	return bNew;
}

void USomaLiquidComponent::TendBodies(double Dt)
{
	// Whoever stands in it (a pawn, as its capsule has it), and what physics has let fall into it: each covers so much of its surface, as round as it is wide.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const bool bWets = Now - WettedAt > 0.1 || Now < WettedAt;
	// (whoever hears that somebody is wet may have others stand in it, or none, or take it away)
	for (int32 s = 0; s < Stands.Num(); ++s)
	{
		const FStands Each = Stands[s];
		const UPrimitiveComponent* Comp = Each.Is.Get();
		double U = 0.0, V = 0.0;
		if (!Comp || !Locate(Comp->Bounds.Origin, U, V))
		{
			continue;
		}
		const FVector At = Comp->Bounds.Origin, Half = Comp->Bounds.BoxExtent;
		// (what is quick is through all of it between one frame and the next, and was in it on the way: it covers what it went through, for this frame)
		const double Level = Middle.Z + HeightAt(U, V), Low = At.Z - Half.Z, Top = At.Z + Half.Z, Came = Comp->GetComponentVelocity().Z * Dt;
		if (Top < LowestIn() || IsOnIce(U, V, At.Z))
		{
			continue;
		}
		const double Round = 0.5 * (Half.X + Half.Y);
		// Whether the surface goes through it is asked of the surface at rest, as it is of whatever the pool is told of (TendGoes). Asked of the surface as it stands, a thick liquid followed whoever was lifted out of it slowly: drawn up after them it
		// had them in it once more, and was drawn up further as they left that as well.
		const double Rests = Middle.Z + RestsAt(U, V), Lowest = FMath::Min(Low, Low - Came), Highest = FMath::Max(Top, Top - Came);
		if (Lowest <= Rests && Highest > Rests)
		{
			// (An upright capsule has round ends, which the surface cuts ever smaller as they come out: so what is drawn up after it comes up little by little, and not all in one frame.)
			const double Straight = Half.Z - Round, Beyond = FMath::Max3(Lowest + Half.Z - Straight - Rests, Rests - Highest + Half.Z - Straight, 0.0);
			const bool bRoundEnds = Straight > -0.5 && FMath::IsNearlyEqual(Half.X, Half.Y, 0.5) && Comp->GetCollisionShape().IsCapsule();
			Covers(U, V, bRoundEnds ? FMath::Sqrt(FMath::Max(Round * Round - Beyond * Beyond, 0.0)) : Round);
		}
		// (and what of somebody is under it is wet with it: the world's loose liquid shows that, on whatever it lies on)
		if (Each.bPawn && Low <= Level && bWets && Told.bLeavesFilm && Which() != ESomaLiquidPreset::ByThickness)
		{
			WettedAt = Now;
			if (USomaFluidComponent* Fluid = USomaFluidComponent::Of(this, true))
			{
				Fluid->AddLiquidOf(Told);
				FSomaLiquidWash By;
				By.With = Told.Name;
				By.From = FVector(At.X, At.Y, FMath::Min(Level, Top));
				By.To = FVector(At.X, At.Y, FMath::Max(Low, LowestIn()) - 5.0);
				By.Radius = float(1.5 * Round);
				By.Streaks = 0.f;
				USomaLiquids::WashBody(Comp->GetOwner(), By);
				if (!IsRegistered())
				{
					return;
				}
			}
		}
	}
}

void USomaLiquidComponent::Covers(double U, double V, double Round)
{
	const double Finest = FMath::Min(StepX, StepY);
	const double X = (U + HalfX) / StepX, Y = (V + HalfY) / StepY;
	const int32 ReachX = FMath::CeilToInt32(Round / StepX) + 1, ReachY = FMath::CeilToInt32(Round / StepY) + 1;
	for (int32 J = FMath::Max(FMath::FloorToInt32(Y) - ReachY, 0); J <= FMath::Min(FMath::FloorToInt32(Y) + ReachY + 1, NumY - 1); ++J)
	{
		for (int32 I = FMath::Max(FMath::FloorToInt32(X) - ReachX, 0); I <= FMath::Min(FMath::FloorToInt32(X) + ReachX + 1, NumX - 1); ++I)
		{
			const double Far = FMath::Sqrt(FMath::Square((double(I) - X) * StepX) + FMath::Square((double(J) - Y) * StepY));
			const float Covered = float(FMath::Clamp((Round - Far) / Finest + 0.5, 0.0, 1.0));
			float& Stood = In[J * NumX + I];
			// (an arm that lies on the rim is no higher than the liquid in there, but it is not in it)
			Stood = IsPool(J * NumX + I) ? FMath::Max(Stood, Covered) : 0.f;
		}
	}
}

USomaLiquidComponent* USomaLiquidComponent::Pour(AActor* Owner, FVector InMiddle, float Yaw, FVector2D InHalfSize, float InDepth, UMaterialInterface* InMaterial)
{
	if (!Owner)
	{
		UE_LOG(LogSomaLiquid, Warning, TEXT("Pour: no actor to make a pool on"));
		return nullptr;
	}
	USomaLiquidComponent* Made = NewObject<USomaLiquidComponent>(Owner, ClassToMake());
	Made->HalfSize = InHalfSize;
	Made->Depth = InDepth;
	Made->Material = InMaterial;
	Made->SetUsingAbsoluteLocation(true);
	Made->SetUsingAbsoluteRotation(true);
	Made->SetUsingAbsoluteScale(true);
	Made->SetRelativeLocationAndRotation(InMiddle, FRotator(0.0, double(Yaw), 0.0));
	Made->RegisterComponent();
	return Made;
}

USomaLiquidComponent* USomaLiquidComponent::Spill(AActor* Owner, FVector InMiddle, FRotator Lies, FVector2D InHalfSize, ESomaLiquidPreset Of, float InWanders, int32 Shape, float InThick)
{
	if (!Owner)
	{
		UE_LOG(LogSomaLiquid, Warning, TEXT("Spill: no actor to spill it on"));
		return nullptr;
	}
	const float Deep = FMath::Max(InThick, 1.f);
	USomaLiquidComponent* Made = NewObject<USomaLiquidComponent>(Owner, ClassToMake());
	Made->HalfSize = InHalfSize;
	Made->Depth = Deep;
	Made->Preset = Of;
	Made->bLies = true;
	Made->EdgeWanders = FMath::Max(InWanders, 0.f);
	Made->EdgeShape = Shape;
	// (it bears nobody up and holds nobody back; a foot in it moves it by millimetres, and that is soon over; and nothing of it is carried off but what
	// stays on the skin)
	Made->LiesFlat();
	Made->Stirs = 0.3f;
	Made->WaveSpeed = 60.f;
	Made->Calms = 5.f;
	Made->CellSize = 6.f;
	Made->bLoose = false;
	Made->SetUsingAbsoluteLocation(true);
	Made->SetUsingAbsoluteRotation(true);
	Made->SetUsingAbsoluteScale(true);
	Made->SetRelativeLocationAndRotation(InMiddle + Lies.RotateVector(FVector::UpVector) * double(Deep), Lies);
	Made->RegisterComponent();
	return Made;
}

/** How a pool lies that stands so: its two axes, level whichever way it is tipped; and by how much its surface rises for each cm along them, if it lies as it is turned (bLies). */
static void LevelOf(const FTransform& Is, bool bLies, FVector& OutX, FVector& OutY, double& OutSlopeX, double& OutSlopeY)
{
	FVector Along = Is.GetUnitAxis(EAxis::X);
	Along.Z = 0.0;
	OutX = Along.Normalize() ? Along : FVector::ForwardVector;
	OutY = FVector::CrossProduct(FVector::UpVector, OutX);
	const FVector Up = Is.GetUnitAxis(EAxis::Z);
	const bool bTipped = bLies && Up.Z > 0.2;
	OutSlopeX = bTipped ? -FVector::DotProduct(Up, OutX) / Up.Z : 0.0;
	OutSlopeY = bTipped ? -FVector::DotProduct(Up, OutY) / Up.Z : 0.0;
}

void USomaLiquidComponent::OnRegister()
{
	Super::OnRegister();
	SomaLiquidPipelines::Readies(*this);
	USomaColds::Answers(this);
#if WITH_EDITORONLY_DATA
	// Its surface as it will lie, how deep it is, and, fainter, its floor.
	USomaLiquidOutlineComponent::Shows(*this, Outline, GetLiquid().Look, [Half = HalfSize, Deep = double(Depth), bIsRound = bRound, bTips = bLies](const FTransform& Stands, USomaLiquidOutlineComponent::FLines& Out)
	{
		FVector X, Y;
		double SlopeX = 0.0, SlopeY = 0.0;
		LevelOf(Stands, bTips, X, Y, SlopeX, SlopeY);
		const int32 Num = bIsRound ? 48 : 4;
		TArray<FVector> Rim, Floor;
		for (int32 i = 0; i < Num; ++i)
		{
			const double Turned = UE_DOUBLE_TWO_PI * double(i) / double(Num);
			const FVector2D At = Half * (bIsRound ? FVector2D(FMath::Cos(Turned), FMath::Sin(Turned)) : FVector2D(i % 3 == 0 ? 1.0 : -1.0, i < 2 ? 1.0 : -1.0));
			Rim.Add(Stands.GetLocation() + X * At.X + Y * At.Y + FVector::UpVector * (SlopeX * At.X + SlopeY * At.Y));
			Floor.Add(Rim.Last() - FVector::UpVector * Deep);
			if (i % (Num / 4) == 0)
			{
				Out.Add(Rim.Last(), Floor.Last(), true);
			}
		}
		Out.Around(Rim);
		Out.Around(Floor, true);
	});
#endif
}

void USomaLiquidComponent::OnUnregister()
{
	USomaColds::Answers(this, false);
	Super::OnUnregister();
}

void USomaLiquidComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	DropIce();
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
	SomaWetCoat::ForgetAll(this);
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

bool USomaLiquidComponent::Prepare()
{
	const double Cell = FMath::Clamp(double(CellSize), 1.0, 50.0);
	HalfX = FMath::Max(HalfSize.X, 5.0);
	HalfY = FMath::Max(HalfSize.Y, 5.0);
	NumX = FMath::Clamp(FMath::CeilToInt32(2.0 * HalfX / Cell) + 1, 3, 257);
	NumY = FMath::Clamp(FMath::CeilToInt32(2.0 * HalfY / Cell) + 1, 3, 257);
	StepX = 2.0 * HalfX / double(NumX - 1);
	StepY = 2.0 * HalfY / double(NumY - 1);
	const int32 Num = NumX * NumY;
	High.Init(0.f, Num);
	Rising.Init(0.f, Num);
	In.Init(0.f, Num);
	InBefore.Init(0.f, Num);
	Scratch.Init(0.f, Num);
	Scratch2.Init(0.f, Num);
	LayOut();
	Swell = 0.f;
	DrawEdge();
	DropIce();
	bStill = DrawnHeight <= 0.f;
	bDrawnStill = false;
	bSettled = false;
	if (Surface && bSurfaceMade)
	{
		Surface->ClearAllMeshSections();
	}
	bSurfaceMade = false;
	PreparedHalf = HalfSize;
	PreparedCell = CellSize;
	bPreparedRound = bRound;
	bReady = true;
	const int32 Beside = Algo::CountIf(Within, [](float Far) { return Far <= 0.f; });
	UE_LOG(LogSomaLiquid, Log, TEXT("%s: a pool %.0f by %.0f cm, %.0f cm deep: its surface is %d by %d points, %.1f and %.1f cm apart%s"), *GetPathName(), 2.0 * HalfX, 2.0 * HalfY, Depth, NumX, NumY, StepX, StepY,
		Within.Num() > 0 ? *FString::Printf(TEXT("; it is %s, and %d of them are beside it"), ShapedBy ? TEXT("of a shape of its own") : TEXT("round"), Beside) : TEXT(""));
	return true;
}

void USomaLiquidComponent::DrawEdge()
{
	PreparedEdge = FVector4(double(EdgeWanders), double(EdgeShape), double(Depth), 0.0);
	Edge.Reset();
	if (EdgeWanders <= 0.f)
	{
		return;
	}
	// A rectangle with round corners, or the pool's own shape (bRound, SetShape), its edge drawn in by more here and less there. Over the last bit of the way to its edge it thins out, and goes on down
	// into the floor: so what is seen of it ends where the two meet, with a rounded lip, and not in the steps of its points.
	const bool bShaped = Within.Num() == NumX * NumY;
	const double Round = FMath::Min3(0.5 * HalfX, 0.5 * HalfY, 45.0), Runs = FMath::Max(2.5 * FMath::Max(StepX, StepY), 8.0), Under = double(Depth) + 2.5;
	// (so far from one bay to the next. A small round puddle has them closer together: its whole outline would lie within one of them, and be a plain circle.)
	const double Bays = bShaped ? FMath::Clamp(1.6 * FMath::Min(HalfX, HalfY), 10.0, 85.0) : 85.0;
	Edge.SetNumUninitialized(NumX * NumY);
	for (int32 J = 0; J < NumY; ++J)
	{
		for (int32 I = 0; I < NumX; ++I)
		{
			const double U = -HalfX + double(I) * StepX, V = -HalfY + double(J) * StepY;
			const double Qx = FMath::Abs(U) - HalfX + Round, Qy = FMath::Abs(V) - HalfY + Round;
			const double Inside = bShaped ? double(Within[J * NumX + I]) : Round - FVector2D(FMath::Max(Qx, 0.0), FMath::Max(Qy, 0.0)).Size() - FMath::Min(FMath::Max(Qx, Qy), 0.0);
			const FVector2D At(U / Bays + 19.7 * double(EdgeShape % 997), V / Bays - 7.3 * double(EdgeShape % 997));
			const double Drawn = FMath::Clamp(0.5 + 0.55 * double(FMath::PerlinNoise2D(At)) + 0.2 * double(FMath::PerlinNoise2D(At * 2.7 + FVector2D(5.3, 8.9))), 0.0, 1.0);
			Edge[J * NumX + I] = float(-Under * (1.0 - FMath::SmoothStep(0.0, Runs, Inside - double(EdgeWanders) * Drawn)));
		}
	}
}

void USomaLiquidComponent::SetShape(TFunction<double(const FVector& At)> Inside)
{
	ShapedBy = MoveTemp(Inside);
	// (laid out anew at its next tick)
	bReady = false;
}

void USomaLiquidComponent::LayOut()
{
	Within.Reset();
	if (!ShapedBy && !bRound)
	{
		return;
	}
	Place();
	Within.SetNumUninitialized(NumX * NumY);
	for (int32 J = 0; J < NumY; ++J)
	{
		for (int32 I = 0; I < NumX; ++I)
		{
			const double U = -HalfX + double(I) * StepX, V = -HalfY + double(J) * StepY;
			double Far = 0.0;
			if (ShapedBy)
			{
				Far = ShapedBy(Middle + AxisX * U + AxisY * V);
			}
			else
			{
				// (of a circle that is how much less than its radius it is from the middle. Of an ellipse it is right at the edge, and near enough within it.)
				const double Out = FMath::Sqrt(FMath::Square(U / HalfX) + FMath::Square(V / HalfY));
				const double Grows = FMath::Sqrt(FMath::Square(U / (HalfX * HalfX)) + FMath::Square(V / (HalfY * HalfY)));
				Far = Out > 1.e-3 ? (1.0 - Out) * Out / Grows : FMath::Min(HalfX, HalfY);
			}
			Within[J * NumX + I] = float(Far);
		}
	}
}

void USomaLiquidComponent::Place()
{
	Middle = GetComponentLocation();
	LevelOf(GetComponentTransform(), bLies, AxisX, AxisY, SlopeX, SlopeY);
	Falls = FMath::Abs(SlopeX) * HalfX + FMath::Abs(SlopeY) * HalfY;
}

bool USomaLiquidComponent::Locate(const FVector& At, double& OutU, double& OutV) const
{
	const FVector From = At - Middle;
	OutU = FVector::DotProduct(From, AxisX);
	OutV = FVector::DotProduct(From, AxisY);
	return FMath::Abs(OutU) <= HalfX && FMath::Abs(OutV) <= HalfY && (Within.Num() == 0 || Between(Within, OutU, OutV) > 0.0);
}

double USomaLiquidComponent::HeightAt(double U, double V) const
{
	// (a film that is frozen is as good as the floor that it lies on: nothing is in it)
	return bLies && IsSolidAt(U, V) ? SlopeX * U + SlopeY * V - double(Depth) - 2.5 : SurfaceAt(U, V);
}

double USomaLiquidComponent::SurfaceAt(double U, double V) const
{
	const bool bWaves = bReady && NumX > 1 && NumY > 1 && !bStill && High.Num() == NumX * NumY;
	return RestsAt(U, V) + (bWaves ? Between(High, U, V) : 0.0);
}

double USomaLiquidComponent::RestsAt(double U, double V) const
{
	const bool bEdge = bReady && NumX > 1 && NumY > 1 && Edge.Num() == NumX * NumY;
	return SlopeX * U + SlopeY * V + (bEdge ? Between(Edge, U, V) : 0.0);
}

double USomaLiquidComponent::Between(const TArray<float>& Of, double U, double V) const
{
	const double X = FMath::Clamp((U + HalfX) / StepX, 0.0, double(NumX - 1) - 1.e-6), Y = FMath::Clamp((V + HalfY) / StepY, 0.0, double(NumY - 1) - 1.e-6);
	const int32 I = int32(X), J = int32(Y);
	const double Fx = X - double(I), Fy = Y - double(J);
	const float* Row = &Of[J * NumX + I];
	const float* Next = Row + NumX;
	return FMath::Lerp(FMath::Lerp(double(Row[0]), double(Row[1]), Fx), FMath::Lerp(double(Next[0]), double(Next[1]), Fx), Fy);
}

bool USomaLiquidComponent::Chill_Implementation(const FSomaCold& Cold)
{
	if (!bReady || (Cold.Much > 0.f ? Freezes * Behaves().Freezes <= 0.f : !Ice))
	{
		return false;
	}
	if (!Ice)
	{
		// (is any of it near its surface at all: a cold elsewhere in the level is told to every pool there is)
		const FBox Round = Cold.GetBox();
		if (Round.Min.Z > Middle.Z + Falls + double(Swell) || Round.Max.Z < Middle.Z - Falls - double(Swell) || FVector::DistXY(Round.GetCenter(), Middle) > Round.GetExtent().Size2D() + FVector2D(HalfX, HalfY).Size() || !GetOwner())
		{
			return false;
		}
		UClass* Class = IceClass.Get();
		Ice = NewObject<USomaPoolIceComponent>(GetOwner(), Class ? Class : USomaPoolIceComponent::StaticClass(), NAME_None, RF_Transient);
		Ice->SetWorldLocationAndRotation(Middle, FRotator(0.0, AxisX.Rotation().Yaw, 0.0));
		Ice->Begins(*this);
		Ice->RegisterComponent();
		IceLook = -1;
	}
	return Ice->Takes(Cold);
}

void USomaLiquidComponent::DropIce()
{
	if (Ice)
	{
		Ice->DestroyComponent();
		Ice = nullptr;
	}
}

bool USomaLiquidComponent::IsSolidAt(double U, double V) const
{
	return Ice && Ice->IsSolidAt(U, V);
}

float USomaLiquidComponent::FrozenAt(double U, double V) const
{
	return Ice ? Ice->FrozenAt(U, V) : 0.f;
}

FSomaLiquidBehaviour USomaLiquidComponent::Behaves() const
{
	return Which() == ESomaLiquidPreset::ByThickness ? USomaLiquids::BehaviourOfThickness(ThickNow) : bTold ? Told.Behaviour : GetLiquid().Behaviour;
}

float USomaLiquidComponent::ThickAt(double U, double V) const
{
	return Ice ? Ice->ThickAt(Ice->FrozenAt(U, V)) : ThickNow;
}

float USomaLiquidComponent::GetFrozen(FVector At) const
{
	double U = 0.0, V = 0.0;
	return bReady && Locate(At, U, V) ? FrozenAt(U, V) : 0.f;
}

bool USomaLiquidComponent::IsSolid(FVector At) const
{
	double U = 0.0, V = 0.0;
	return bReady && Locate(At, U, V) && IsSolidAt(U, V);
}

bool USomaLiquidComponent::IsOver(FVector At) const
{
	double U = 0.0, V = 0.0;
	return bReady && Locate(At, U, V);
}

float USomaLiquidComponent::GetSurfaceHeight(FVector At) const
{
	if (!bReady)
	{
		// (it makes itself ready in its first frame. Asked before that, as by a level that looks itself over as it is put up, it lies as still as it has been put there.)
		return float(GetComponentLocation().Z);
	}
	double U = 0.0, V = 0.0;
	return float(Middle.Z + (Locate(At, U, V) ? HeightAt(U, V) : 0.0));
}

bool USomaLiquidComponent::IsUnder(FVector At) const
{
	double U = 0.0, V = 0.0;
	// (what is on its ice, or frozen into it, is not in the liquid: soles there stick to nothing, and drops lie on it)
	return bReady && Locate(At, U, V) && At.Z < Middle.Z + HeightAt(U, V) && At.Z > LowestIn() && !IsOnIce(U, V, At.Z);
}

bool USomaLiquidComponent::HasTaken(const FVector& At, double Wide) const
{
	return IsUnder(At) || (bLies && bTakesIn && IsUnder(At - FVector(0.0, 0.0, Wide)));
}

bool USomaLiquidComponent::MayHold(const FBox& Box) const
{
	const FVector From = Box.GetCenter() - Middle, Half = Box.GetExtent();
	const auto Reaches = [&From, &Half](const FVector& Axis, double Far)
	{
		return FMath::Abs(FVector::DotProduct(From, Axis)) <= Far + FMath::Abs(Axis.X) * Half.X + FMath::Abs(Axis.Y) * Half.Y + FMath::Abs(Axis.Z) * Half.Z + 0.1;
	};
	return bReady && Box.IsValid && Reaches(AxisX, HalfX) && Reaches(AxisY, HalfY) && Box.Max.Z > LowestIn();
}

// How wide the hills and pits of Disturb are: such a pit ends, and its bank begins, 1.41 times as far from its middle.
static double SomaDentWide(double Radius, double StepX, double StepY)
{
	return FMath::Max3(Radius / UE_DOUBLE_SQRT_2, 1.2 * StepX, 1.2 * StepY);
}

void USomaLiquidComponent::Disturb(FVector At, float Height, float Radius)
{
	double U = 0.0, V = 0.0;
	if (!bReady || Height == 0.f || !Locate(At, U, V))
	{
		return;
	}
	// A hill with a ditch round it (or a pit with a bank round it): as much goes up as down. It is nothing where
	// it is Radius from the middle, the other way beyond that, and gone at about twice as far.
	const double Sigma = SomaDentWide(double(Radius), StepX, StepY);
	const double X = (U + HalfX) / StepX, Y = (V + HalfY) / StepY;
	const int32 ReachX = FMath::CeilToInt32(3.2 * Sigma / StepX), ReachY = FMath::CeilToInt32(3.2 * Sigma / StepY);
	for (int32 J = FMath::Max(int32(Y) - ReachY, 0); J <= FMath::Min(int32(Y) + ReachY + 1, NumY - 1); ++J)
	{
		for (int32 I = FMath::Max(int32(X) - ReachX, 0); I <= FMath::Min(int32(X) + ReachX + 1, NumX - 1); ++I)
		{
			if (Ice && Ice->IsSolidPoint(J * NumX + I))
			{
				continue;
			}
			const double Far = (FMath::Square((double(I) - X) * StepX) + FMath::Square((double(J) - Y) * StepY)) / (Sigma * Sigma);
			High[J * NumX + I] += float(double(Height) * (1.0 - 0.5 * Far) * FMath::Exp(-0.5 * Far));
		}
	}
	bStill = false;
}

void USomaLiquidComponent::FallsIn(FVector At, float Fast)
{
	double U = 0.0, V = 0.0;
	if (!bReady || !Locate(At, U, V))
	{
		return;
	}
	// All that falls into one place digs a pit there that waves carry off, slow ones less of it than quick ones. In water it gets no deeper than a hand is long, and in what hardly flows there is next to none:
	// a drop digs less the deeper the pool has given way already, by the lowest place in reach of its own pit. (By the depth where it falls alone, a cup of water still dug 20 cm deep: each drop deepens the places beside it too.)
	const double Wide = SomaDentWide(3.0, StepX, StepY), X = (U + HalfX) / StepX, Y = (V + HalfY) / StepY;
	const int32 ReachX = FMath::CeilToInt32(UE_DOUBLE_SQRT_2 * Wide / StepX), ReachY = FMath::CeilToInt32(UE_DOUBLE_SQRT_2 * Wide / StepY);
	float Lowest = 0.f;
	for (int32 J = FMath::Max(int32(Y) - ReachY, 0); J <= FMath::Min(int32(Y) + ReachY + 1, NumY - 1); ++J)
	{
		for (int32 I = FMath::Max(int32(X) - ReachX, 0); I <= FMath::Min(int32(X) + ReachX + 1, NumX - 1); ++I)
		{
			if (FMath::Square((double(I) - X) * StepX) + FMath::Square((double(J) - Y) * StepY) < 2.0 * Wide * Wide)
			{
				Lowest = FMath::Min(Lowest, High[J * NumX + I]);
			}
		}
	}
	// (And a film gives way as deep as it lies: then the floor is bare there.)
	const float Deepest = bLies ? FMath::Max(Depth, 0.5f) : 1.f + 14.f * (1.f - FMath::Clamp(ThickAt(U, V), 0.f, 1.f));
	const float Digs = FMath::Clamp(0.04f + 0.0006f * FMath::Abs(Fast), 0.04f, 0.3f) * FMath::Clamp(1.f + Lowest / Deepest, 0.f, 1.f);
	Disturb(At, -Digs, 3.f);
}

void USomaLiquidComponent::GoesThrough(FVector A, FVector B, float Radius, float Rises)
{
	// (it is told of for one frame. A pool that has none, for it doesn't tick, isn't to keep them all.)
	if (Radius > 0.f && Stirs > 0.f && !bLies && Goes.Num() < 256)
	{
		// (and whoever treads on its ice doesn't go through it)
		const double Climbs = B.Z - A.Z;
		const FVector Cut = FMath::Lerp(A, B, FMath::Abs(Climbs) > 1.e-3 ? FMath::Clamp((Middle.Z - A.Z) / Climbs, 0.0, 1.0) : 0.5);
		if (!Ice || !IsSolid(Cut))
		{
			Goes.Add({ A, B, double(Radius), double(Rises) });
		}
	}
}

void USomaLiquidComponent::TendGoes()
{
	// Where each of them is cut by the level: rounds along it, each where a ball of it is cut.
	const double Finest = FMath::Min(StepX, StepY);
	for (const FGoes& Each : Goes)
	{
		const int32 Cuts = FMath::Clamp(FMath::CeilToInt32(FVector::Dist(Each.A, Each.B) / (0.5 * Finest)) + 1, 2, 48);
		for (int32 n = 0; n < Cuts; ++n)
		{
			const FVector At = FMath::Lerp(Each.A, Each.B, double(n) / double(Cuts - 1)), From = At - Middle;
			if (FMath::Abs(From.Z) < Each.Radius)
			{
				Covers(FVector::DotProduct(From, AxisX), FVector::DotProduct(From, AxisY), FMath::Sqrt(FMath::Square(Each.Radius) - From.Z * From.Z));
			}
		}
	}
}

void USomaLiquidComponent::Heave(double Dt)
{
	// What goes through the surface fast takes the liquid beside it along, the other way: that has to make room for what comes in, and fills the place of what goes out. Close by it goes as fast as the thing itself, and
	// slower by the square of how much further off it is, as round any long thing that moves across its length. The surface rises, or sinks, as far as something that fast rises against its own weight, but not
	// further than 8 cm: what is faster than that comes off it as drops (USomaSplashComponent). A thick liquid is heaped higher, and drawn up after what leaves it, as in Stir.
	constexpr double Gravity = 981.0, Furthest = 8.0, Slowest = 25.0;
	const double Heaps = 1.0 + 0.6 * double(ThickNow), Draws = 1.0 - 2.2 * double(ThickNow);
	for (const FGoes& Each : Goes)
	{
		const double Pace = FMath::Abs(Each.Rises), Sinks = Each.Rises > 0.0 ? -Draws : Heaps;
		if (Pace < 2.0 * Slowest)
		{
			continue;
		}
		// (from where to where along it the surface cuts it)
		const FVector A = Each.A - Middle, B = Each.B - Middle;
		const double Climbs = B.Z - A.Z, One = FMath::Abs(Climbs) > 1.e-3 ? (-Each.Radius - A.Z) / Climbs : 0.0, Other = FMath::Abs(Climbs) > 1.e-3 ? (Each.Radius - A.Z) / Climbs : 1.0;
		const double First = FMath::Max(FMath::Min(One, Other), 0.0), Last = FMath::Min(FMath::Max(One, Other), 1.0);
		if (First > Last || FMath::Min(A.Z, B.Z) >= Each.Radius || FMath::Max(A.Z, B.Z) <= -Each.Radius)
		{
			continue;
		}
		const auto On = [this](const FVector& At) { return FVector2D(FVector::DotProduct(At, AxisX), FVector::DotProduct(At, AxisY)); };
		const FVector2D From = On(FMath::Lerp(A, B, First)), Along = On(FMath::Lerp(A, B, Last)) - From;
		const double Long = Along.SizeSquared(), Reach = Each.Radius * FMath::Sqrt(Pace / Slowest);
		const int32 LeastX = FMath::Max(FMath::FloorToInt32((From.X + FMath::Min(Along.X, 0.0) - Reach + HalfX) / StepX), 0), MostX = FMath::Min(FMath::CeilToInt32((From.X + FMath::Max(Along.X, 0.0) + Reach + HalfX) / StepX), NumX - 1);
		const int32 LeastY = FMath::Max(FMath::FloorToInt32((From.Y + FMath::Min(Along.Y, 0.0) - Reach + HalfY) / StepY), 0), MostY = FMath::Min(FMath::CeilToInt32((From.Y + FMath::Max(Along.Y, 0.0) + Reach + HalfY) / StepY), NumY - 1);
		for (int32 J = LeastY; J <= MostY; ++J)
		{
			for (int32 I = LeastX; I <= MostX; ++I)
			{
				const FVector2D At = FVector2D(double(I) * StepX - HalfX, double(J) * StepY - HalfY) - From;
				const double Far = (At - Along * (Long > 1.e-6 ? FMath::Clamp((At | Along) / Long, 0.0, 1.0) : 0.0)).Size();
				const double Flows = Pace * FMath::Square(Each.Radius / FMath::Max(Far, Each.Radius));
				if (Flows < Slowest || !IsPool(J * NumX + I))
				{
					continue;
				}
				float& Here = High[J * NumX + I];
				const double To = Sinks * FMath::Min(0.5 * Flows * Flows / Gravity, Furthest), Lacks = To - double(Here), By = FMath::Abs(Sinks) * Flows * Dt;
				Here += Lacks * To > 0.0 ? float(FMath::Clamp(Lacks, -By, By)) : 0.f;
			}
		}
		bStill = false;
	}
}

void USomaLiquidComponent::Stir()
{
	if (Stirs <= 0.f)
	{
		return;
	}
	const int32 Num = NumX * NumY;
	bool bAny = false;
	for (int32 i = 0; i < Num; ++i)
	{
		Scratch[i] = In[i] - InBefore[i];
		bAny |= Scratch[i] != 0.f;
	}
	if (!bAny)
	{
		return;
	}
	// What has come into the surface has pushed liquid out to all sides of it, and what has left it has drawn
	// liquid in: the change is spread a little way round (a quarter, a half, a quarter, three times each way), and
	// the surface that is not stood in goes up or down by it.
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		for (int32 J = 0; J < NumY; ++J)
		{
			const float* Row = &Scratch[J * NumX];
			float* Out = &Scratch2[J * NumX];
			for (int32 I = 0; I < NumX; ++I)
			{
				Out[I] = 0.25f * Row[FMath::Max(I - 1, 0)] + 0.5f * Row[I] + 0.25f * Row[FMath::Min(I + 1, NumX - 1)];
			}
		}
		for (int32 J = 0; J < NumY; ++J)
		{
			const float* Before = &Scratch2[FMath::Max(J - 1, 0) * NumX];
			const float* Row = &Scratch2[J * NumX];
			const float* After = &Scratch2[FMath::Min(J + 1, NumY - 1) * NumX];
			float* Out = &Scratch[J * NumX];
			for (int32 I = 0; I < NumX; ++I)
			{
				Out[I] = 0.25f * Before[I] + 0.5f * Row[I] + 0.25f * After[I];
			}
		}
	}
	// (A thick liquid is heaped higher by what comes into it, for it gets out of the way slowly; and it is drawn
	// up after what leaves it, where a thin one is drawn down.)
	for (int32 i = 0; i < Num; ++i)
	{
		const float Thickness = Ice ? Ice->ThickAt(Ice->Cold[i]) : ThickNow;
		High[i] += Stirs * (Scratch[i] < 0.f ? 1.f - 2.2f * Thickness : 1.f + 0.6f * Thickness) * Scratch[i] * (1.f - In[i]);
	}
	// (what that comes to beside a pool that is not square is thrown away again by Wave)
	bStill = false;
}

void USomaLiquidComponent::DrawTo(FVector Toward, float Height, float Across)
{
	DrawnToward = Toward;
	DrawnHeight = FMath::Clamp(Height, 0.f, 30.f);
	DrawnAcross = FMath::Max(Across, 10.f);
	bStill &= DrawnHeight <= 0.f && Leans.Num() == 0;
}

bool USomaLiquidComponent::LeansNow(double Dt)
{
	if (DrawnHeight <= 0.f || Ice)
	{
		Leans.Reset();
		DrawnAt.Reset();
		return false;
	}
	constexpr double RisesWithin = 26.0, ComesOver = 0.5;
	const int32 Num = NumX * NumY;
	const bool bShaped = Within.Num() == Num;
	const auto Inside = [&](int32 I, int32 J)
	{
		return bShaped ? double(Within[J * NumX + I]) : FMath::Min(HalfX - FMath::Abs(double(I) * StepX - HalfX), HalfY - FMath::Abs(double(J) * StepY - HalfY));
	};
	// The top of the dome: the place nearest to what draws it that is far enough within the edge for the dome to end there, or, in a narrow pool, as far as it gets.
	const FVector Off = DrawnToward - Middle;
	const FVector2D To(FVector::DotProduct(Off, AxisX), FVector::DotProduct(Off, AxisY));
	const double Inset = FMath::Min(0.5 * double(DrawnAcross), 0.45 * FMath::Min(HalfX, HalfY));
	FVector2D Top = FVector2D::ZeroVector;
	double Least = MAX_dbl;
	for (int32 J = 0; J < NumY; ++J)
	{
		for (int32 I = 0; I < NumX; ++I)
		{
			const double Far = Inside(I, J);
			if (Far <= 0.0)
			{
				continue;
			}
			const FVector2D At(double(I) * StepX - HalfX, double(J) * StepY - HalfY);
			const double Is = FVector2D::Distance(At, To) + 4.0 * FMath::Max(Inset - Far, 0.0);
			if (Is < Least)
			{
				Least = Is;
				Top = At;
			}
		}
	}
	// (it goes there over a moment: from one point to the next, or from one arm of a bent pool to the other, it doesn't jump)
	DrawnAt = DrawnAt.IsSet() ? *DrawnAt + (Top - *DrawnAt) * (1.0 - FMath::Exp(-Dt / ComesOver)) : Top;
	Leans.SetNumUninitialized(Num);
	const double Over = 1.0 / (2.0 * FMath::Square(0.4 * double(DrawnAcross)));
	double Sum = 0.0;
	int32 Pools = 0;
	for (int32 J = 0; J < NumY; ++J)
	{
		for (int32 I = 0; I < NumX; ++I)
		{
			const double Far = Inside(I, J), Off2 = FVector2D::DistSquared(FVector2D(double(I) * StepX - HalfX, double(J) * StepY - HalfY), *DrawnAt);
			const double Is = double(DrawnHeight) * FMath::Exp(-Off2 * Over) * FMath::SmoothStep(0.0, FMath::Min(RisesWithin, Inset), Far);
			Leans[J * NumX + I] = float(Is);
			Sum += Far > 0.0 || !bShaped ? Is : 0.0;
			Pools += Far > 0.0 || !bShaped ? 1 : 0;
		}
	}
	const float Mean = float(Sum / double(FMath::Max(Pools, 1)));
	for (float& Each : Leans)
	{
		Each -= Mean;
	}
	return true;
}

float USomaLiquidComponent::GetWaveSpeed(float Deep, float Long)
{
	const double Is = UE_DOUBLE_TWO_PI / FMath::Max(double(Long), 1.0);
	return float(FMath::Sqrt(981.0 / Is * FMath::Tanh(Is * FMath::Max(double(Deep), 0.1))));
}

/** How fast a wave dies in a liquid so thick (per second), beside what the pool itself takes off it. */
static double SomaPoolDies(double Calms, double Thickness)
{
	return Calms + 400.0 * Thickness * Thickness;
}

float USomaLiquidComponent::GetWaveSpeedNow() const
{
	if (WaveSpeed > 0.f)
	{
		return FMath::Clamp(WaveSpeed, 10.f, 600.f);
	}
	// (No wave runs in a thick liquid: what is out of level creeps back, by the square of this speed over how fast its waves die. By the speed of real ripples half of a dent 40 cm wide would still be there after two seconds in honey, and one 60 cm
	// wide in a tub after six. By 150 it is gone after 0.8 s, and after 0.3 in oil. A liquid that is less than 23 cm deep has less, for a thin layer levels more slowly, down to the 60 of a film on a floor: Spill. And none has so much that ripples
	// 60 cm long come of it: for that a wave has to die twice as fast as it swings.)
	const double Ripples = double(GetWaveSpeed(Depth)), Creeps = FMath::Clamp(FMath::Sqrt(981.0 * FMath::Max(double(Depth), 0.0)), 60.0, 150.0);
	const double NoRipple = SomaPoolDies(Calms, ThickNow) * 60.0 / (2.0 * UE_DOUBLE_TWO_PI);
	return float(FMath::Max(FMath::Clamp(NoRipple, Ripples, FMath::Max(Creeps, Ripples)), 10.0));
}

void USomaLiquidComponent::Wave(double Dt)
{
	if (bStill)
	{
		return;
	}
	const int32 Num = NumX * NumY;
	// (Drawn somewhere, it rests higher there and lower elsewhere, and its waves are what it is off that: so all of what follows goes by High less Leans, and gets it back at the end.)
	const bool bLeans = LeansNow(Dt);
	for (int32 i = 0; bLeans && i < Num; ++i)
	{
		High[i] -= Leans[i];
	}
	const double Speed = double(GetWaveSpeedNow());
	// (in steps short enough for waves of that speed on points this far apart)
	const double Tight = Speed * FMath::Sqrt(1.0 / (StepX * StepX) + 1.0 / (StepY * StepY));
	const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Dt * Tight / 0.8), 1, 10);
	const double Step = FMath::Min(Dt / double(Steps), 0.8 / Tight);
	const float Cx = float(Speed * Speed * Step / (StepX * StepX)), Cy = float(Speed * Speed * Step / (StepY * StepY));
	// (A thick liquid's waves die so fast that none run: what is left of a wave's rise after a step is worked out
	// so that it comes out right however much is taken off it in one step, and the surface then creeps level, a
	// wide hollow slower than a narrow one.)
	const double Thickness = double(ThickNow);
	const float Keeps = float(Thickness > 0.0 ? 1.0 / (1.0 + SomaPoolDies(Calms, Thickness) * Step) : FMath::Exp(-double(Calms) * Step));
	const float Smooths = float(FMath::Min(2.5 * Step, 0.2)), By = float(Step);
	const bool bShaped = Within.Num() > 0;
	// (the point beside another, that way: itself, where there is no pool beside it. So its edge throws waves back wherever that is.)
	const auto Beside = [this](int32 Point, int32 By1, bool bThere) { return bThere && Within[Point + By1] > 0.f ? Point + By1 : Point; };
	for (int32 n = 0; bShaped && n < Steps; ++n)
	{
		// (as below, with only what is pool: see there)
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			for (int32 J = 0; J < NumY; ++J)
			{
				for (int32 I = 0; I < NumX; ++I)
				{
					const int32 i = J * NumX + I;
					if (Within[i] <= 0.f)
					{
						Rising[i] = Scratch[i] = 0.f;
						continue;
					}
					const int32 l = Beside(i, -1, I > 0), r = Beside(i, 1, I + 1 < NumX), b = Beside(i, -NumX, J > 0), a = Beside(i, NumX, J + 1 < NumY);
					if (Pass == 0)
					{
						Rising[i] = (Rising[i] + Cx * (High[l] + High[r] - 2.f * High[i]) + Cy * (High[b] + High[a] - 2.f * High[i])) * Keeps;
					}
					else
					{
						Scratch[i] = Rising[i] + Smooths * (0.25f * (Rising[l] + Rising[r] + Rising[b] + Rising[a]) - Rising[i]);
					}
				}
			}
		}
		Swap(Rising, Scratch);
		for (int32 i = 0; i < Num; ++i)
		{
			High[i] += Rising[i] * By;
		}
	}
	for (int32 n = 0; !bShaped && n < Steps; ++n)
	{
		// (its edges throw waves back: beyond an edge it is as high as at the edge)
		for (int32 J = 0; J < NumY; ++J)
		{
			const float* Before = &High[FMath::Max(J - 1, 0) * NumX];
			const float* Row = &High[J * NumX];
			const float* After = &High[FMath::Min(J + 1, NumY - 1) * NumX];
			float* Rises = &Rising[J * NumX];
			for (int32 I = 0; I < NumX; ++I)
			{
				const float Here = Row[I];
				Rises[I] = (Rises[I] + Cx * (Row[FMath::Max(I - 1, 0)] + Row[FMath::Min(I + 1, NumX - 1)] - 2.f * Here) + Cy * (Before[I] + After[I] - 2.f * Here)) * Keeps;
			}
		}
		// (the shortest ripples, which points this far apart cannot carry truly, are smoothed away)
		for (int32 J = 0; J < NumY; ++J)
		{
			const float* Before = &Rising[FMath::Max(J - 1, 0) * NumX];
			const float* Row = &Rising[J * NumX];
			const float* After = &Rising[FMath::Min(J + 1, NumY - 1) * NumX];
			float* Out = &Scratch[J * NumX];
			for (int32 I = 0; I < NumX; ++I)
			{
				Out[I] = Row[I] + Smooths * (0.25f * (Row[FMath::Max(I - 1, 0)] + Row[FMath::Min(I + 1, NumX - 1)] + Before[I] + After[I]) - Row[I]);
			}
		}
		Swap(Rising, Scratch);
		for (int32 i = 0; i < Num; ++i)
		{
			High[i] += Rising[i] * By;
		}
	}
	// Its level is kept: what has been stirred into it or out of it is let out again. And how far from its level
	// it stands; once that is next to nothing it is at rest, and is left so until it is stirred again.
	double Sum = 0.0;
	int32 Pools = bShaped ? 0 : Num;
	for (int32 i = 0; i < Num; ++i)
	{
		if (bShaped)
		{
			High[i] = Within[i] > 0.f ? High[i] : 0.f;
			Pools += Within[i] > 0.f ? 1 : 0;
		}
		Sum += double(High[i]);
	}
	const float Mean = float(Sum / double(FMath::Max(Pools, 1)) * FMath::Min(3.0 * Dt, 1.0));
	float Most = 0.f, Fastest = 0.f;
	for (int32 i = 0; i < Num; ++i)
	{
		float& Here = High[i];
		Here = FMath::Clamp(Here - Mean, -40.f, 40.f);
		Most = FMath::Max(Most, FMath::Abs(Here));
		Fastest = FMath::Max(Fastest, FMath::Abs(Rising[i]));
	}
	Swell = Most;
	if (Most < 0.004f && Fastest < 0.03f && !bLeans)
	{
		FMemory::Memzero(High.GetData(), Num * sizeof(float));
		FMemory::Memzero(Rising.GetData(), Num * sizeof(float));
		Swell = 0.f;
		bStill = true;
	}
	else if (bShaped)
	{
		// (what is just beside its edge is as high as the pool there: so what is drawn, and what is worked out between two points, meets the edge level)
		for (int32 J = 0; J < NumY; ++J)
		{
			for (int32 I = 0; I < NumX; ++I)
			{
				float& Here = High[J * NumX + I];
				if (Within[J * NumX + I] > 0.f)
				{
					continue;
				}
				float Near = 0.f;
				int32 Count = 0;
				for (int32 Jn = FMath::Max(J - 1, 0); Jn <= FMath::Min(J + 1, NumY - 1); ++Jn)
				{
					for (int32 In1 = FMath::Max(I - 1, 0); In1 <= FMath::Min(I + 1, NumX - 1); ++In1)
					{
						if (Within[Jn * NumX + In1] > 0.f)
						{
							Near += High[Jn * NumX + In1];
							++Count;
						}
					}
				}
				Here = Count > 0 ? Near / float(Count) : 0.f;
			}
		}
	}
	for (int32 i = 0; bLeans && i < Num; ++i)
	{
		High[i] += Leans[i];
		Swell = FMath::Max(Swell, FMath::Abs(High[i]));
	}
}

void USomaLiquidComponent::BringsUp(float& Owes, float Area, const FVector& Where, const FVector& Faces, const FVector& Going, const USkinnedMeshComponent* On, int32 Vertex)
{
	// The coat is as thick as a plate drawn up out of a liquid brings (the root of how hard the liquid is to shear
	// times how fast it comes, over gravity), and no thicker than CoatsAtMost. Water brings a few hundredths of a cm,
	// honey all it may.
	const double Pace = Going.Size();
	if (Pace >= 1500.0 || CoatsAtMost <= 0.f || Area <= 0.f)
	{
		return;
	}
	const double Shears = 0.01 * FMath::Pow(5000.0, double(ThickNow));
	Owes += Area * float(FMath::Min(FMath::Sqrt(Shears * FMath::Max(Pace, 5.0) / 980.0), double(CoatsAtMost)));
	USomaFluidComponent* Fluid = LooseTo.IsValid() ? LooseTo.Get() : USomaFluidComponent::Of(this, true);
	const int32 Kind = LooseKindIn(Fluid);
	const float Each = Fluid ? Fluid->GetParticleVolume() : 0.f;
	if (Each <= 0.f || Owes < Each)
	{
		return;
	}
	// As many particles as make it up, laid evenly over the skin the place stands for. (They lie on it, as far off it
	// as a particle's middle is from what it lies on. One for each place, whatever is owed, made the coat the thinner
	// the finer the particles were: at 4 mm, half of it.)
	const FVector Up = Faces.GetSafeNormal(1.e-6, FVector::UpVector);
	FVector SideA, SideB;
	Up.FindBestAxisVectors(SideA, SideB);
	const double Grain = FMath::Pow(double(Each), 1.0 / 3.0), Reach = FMath::Sqrt(double(Area) / UE_DOUBLE_PI), Deep = double(Owes) / double(Area);
	const int32 Owed = FMath::FloorToInt32(Owes / Each);
	for (int32 k = 0; k < Owed; ++k)
	{
		// (evenly over a disc: each a golden section of the way round further than the one before; and evenly over how
		// deep the coat is, where that is more than one of them)
		const double Aside = Owed > 1 ? Reach * FMath::Sqrt((k + 0.5) / Owed) : 0.0, Round = 2.399963 * k;
		const double Lifted = 0.5 * Grain + FMath::Frac(0.618034 * k) * FMath::Max(Deep - Grain, 0.0);
		// (It lies on the skin from the first. Only put beside it, with its velocity, the coat of legs that were torn loose out of glue at 6 to 15 m/s flew on without them, thousands of drops at once.)
		const FVector Off = Up * Lifted + SideA * (Aside * FMath::Cos(Round)) + SideB * (Aside * FMath::Sin(Round));
		if (!Fluid->AddLying(Kind, Where + Off, Going, -Off, On, Vertex))
		{
			// (no room for more: what is owed is not brought)
			Owes = 0.f;
			return;
		}
		Owes -= Each;
		Loosed += Each;
	}
}

bool USomaLiquidComponent::ShowsByMap(const UMaterialInterface* Own) const
{
	return !Own && bTold && Told.bLeavesFilm && Which() != ESomaLiquidPreset::ByThickness && FSomaWetMap::CanBe();
}

void USomaLiquidComponent::Draw()
{
	if (!bDraws)
	{
		if (Surface && bSurfaceMade)
		{
			Surface->ClearAllMeshSections();
			bSurfaceMade = false;
		}
		return;
	}
	AActor* Has = GetOwner();
	if (!Surface)
	{
		if (!Has)
		{
			return;
		}
		Surface = NewObject<USomaPlainMeshComponent>(Has);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCastShadow(false);
		Surface->SetUsingAbsoluteLocation(true);
		Surface->SetUsingAbsoluteRotation(true);
		Surface->SetUsingAbsoluteScale(true);
		Surface->RegisterComponent();
	}
	// (its points are given in the pool's own level axes, from its middle)
	const FRotator Turned(0.0, AxisX.Rotation().Yaw, 0.0);
	if (!Surface->GetComponentLocation().Equals(Middle, 0.01) || !Surface->GetComponentRotation().Equals(Turned, 0.01))
	{
		Surface->SetWorldLocationAndRotation(Middle, Turned);
	}
	const FVector2D Slope(SlopeX, SlopeY);
	if (bSurfaceMade && bStill && bDrawnStill && Slope.Equals(DrawnSlope, 1.e-5))
	{
		return;
	}
	// (One that is in nobody's picture keeps the shape that it was last drawn in: its waves are seen by nobody. Come into the picture, it is drawn as it lies from the next frame on.
	// Where nothing is ever drawn it is worked out all the same, for whoever reads it. And so is one that a mirror may show while it is out of sight itself: rays see its twin
	// then (USomaLiquidMirrors), which goes by it.)
	if (bSurfaceMade && FApp::CanEverRender() && Surface->bVisibleInRayTracing && !Surface->WasRecentlyRendered(0.25f))
	{
		return;
	}
	DrawnSlope = Slope;
	const bool bEdge = Edge.Num() == NumX * NumY;
	const auto HighAt = [this, bEdge](int32 i) { return double(High[i]) + (bEdge ? double(Edge[i]) : 0.0); };
	const int32 Num = NumX * NumY;
	Corners.SetNumUninitialized(Num);
	Normals.SetNumUninitialized(Num);
	Colours.SetNumUninitialized(Num);
	for (int32 J = 0; J < NumY; ++J)
	{
		const int32 Jb = FMath::Max(J - 1, 0), Ja = FMath::Min(J + 1, NumY - 1);
		for (int32 I = 0; I < NumX; ++I)
		{
			const int32 Ib = FMath::Max(I - 1, 0), Ia = FMath::Min(I + 1, NumX - 1), i = J * NumX + I;
			const float Here = High[i];
			const double U = -HalfX + double(I) * StepX, V = -HalfY + double(J) * StepY;
			Corners[i] = FVector(U, V, HighAt(i) + SlopeX * U + SlopeY * V);
			const double Dx = (HighAt(J * NumX + Ia) - HighAt(J * NumX + Ib)) / (StepX * double(Ia - Ib)) + SlopeX;
			const double Dy = (HighAt(Ja * NumX + I) - HighAt(Jb * NumX + I)) / (StepY * double(Ja - Jb)) + SlopeY;
			Normals[i] = FVector(-Dx, -Dy, 1.0).GetSafeNormal();
			Colours[i] = FColor(uint8(FMath::Clamp(FMath::Abs(Rising[i]) * (255.f / 60.f), 0.f, 255.f)), uint8(FMath::Clamp(127.5f + Here * (127.5f / 10.f), 0.f, 255.f)),
				uint8(FMath::Clamp(In[i] * 255.f, 0.f, 255.f)), 255);
		}
	}
	if (!bSurfaceMade)
	{
		TArray<int32> Triangles;
		TArray<FVector2D> Texture;
		Triangles.Reserve((NumX - 1) * (NumY - 1) * 6);
		Texture.SetNumUninitialized(Num);
		for (int32 J = 0; J < NumY; ++J)
		{
			for (int32 I = 0; I < NumX; ++I)
			{
				Texture[J * NumX + I] = PatternAt(I, J);
				if (I + 1 < NumX && J + 1 < NumY)
				{
					// (each face seen from above)
					const int32 a = J * NumX + I, b = a + NumX, c = a + 1, e = b + 1;
					if (IsPool(a) || IsPool(b) || IsPool(c))
					{
						Triangles.Append({ a, b, c });
					}
					if (IsPool(c) || IsPool(b) || IsPool(e))
					{
						Triangles.Append({ c, b, e });
					}
				}
			}
		}
		Surface->CreateMeshSection(0, Corners, Triangles, Normals, Texture, Colours, TArray<FProcMeshTangent>(), false);
		if (UsedSurface)
		{
			Surface->SetMaterial(0, UsedSurface);
		}
		bSurfaceMade = true;
	}
	else
	{
		Surface->UpdateMeshSection(0, Corners, Normals, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>());
	}
	bDrawnStill = bStill;
	++SurfaceStamp;
}

ESomaLiquidPreset USomaLiquidComponent::Which() const
{
	return LiquidAsset || (Preset == ESomaLiquidPreset::ByThickness && !Material) ? ESomaLiquidPreset::Custom : Preset;
}

FSomaLiquid USomaLiquidComponent::GetLiquid() const
{
	if (LiquidAsset)
	{
		return LiquidAsset->GetLiquid();
	}
	if (Preset == ESomaLiquidPreset::ByThickness)
	{
		// (with no material to draw it in, water to look at: the look that a look comes with)
		FSomaLiquid Is;
		Is.Behaviour = USomaLiquids::BehaviourOfThickness(Thick);
		return Is;
	}
	return Preset == ESomaLiquidPreset::Custom ? Liquid : USomaLiquids::Preset(Preset);
}

void USomaLiquidComponent::Resolve()
{
	// Which liquid it is this frame, how thick that is to the pool, and what the pool is drawn in: the materials
	// set on it; or, for a preset or a description, the plugin's with the liquid's look wherever none is set. The
	// look is set on them again when it changes.
	const bool bDescribed = Which() != ESomaLiquidPreset::ByThickness;
	if (!bDescribed)
	{
		ThickNow = FMath::Clamp(Thick, 0.f, 1.f);
		UsedSurface = Material;
		UsedDrop = DropMaterial;
		UsedWet = WetMaterial;
		UsedWetOver = WetOverMaterial;
		return;
	}
	const FSomaLiquid Now = GetLiquid();
	const bool bShallow = Depth < 20.f;
	const float Thin = bLies && LooksThick > 0.f ? FMath::Clamp(LooksThick / FMath::Max(Depth, 0.1f), 0.02f, 1.f) : 1.f;
	const bool bChanged = !bTold || bToldShallow != bShallow || ToldThin != Thin || !USomaLiquids::Same(Now, Told);
	if (bChanged)
	{
		Told = Now;
		bTold = true;
		bToldShallow = bShallow;
		ToldThin = Thin;
		++LookStamp;
		ThickNow = USomaLiquids::ThicknessOf(Now.Behaviour);
	}
	// (the sheen lies on its surface alone: what it leaves on skin, and what drips from there, has the liquid's own look)
	const bool bSheenNew = !(ToldSheen == Sheen);
	if (bSheenNew && Surface && bSurfaceMade && Sheen.Fineness() != ToldSheen.Fineness())
	{
		// (how long its patches are is in its texture coordinates, which are written only as it is made)
		Surface->ClearAllMeshSections();
		bSurfaceMade = false;
	}
	ToldSheen = Sheen;
	const auto Dressed = [this, bShallow](TObjectPtr<UMaterialInterface>& Slot, UMaterialInterface* Own, ESomaLiquidSurface Kind, const FSomaLiquidLook& Shown, bool bNew)
	{
		if (Own)
		{
			Slot = Own;
			return;
		}
		UMaterialInstanceDynamic* Mine = Cast<UMaterialInstanceDynamic>(Slot.Get());
		if (Mine && Mine->Parent == USomaLiquidMaterials::MaterialFor(Kind, Shown))
		{
			if (bNew)
			{
				USomaLiquidMaterials::ApplyLook(Mine, Shown, false, bShallow);
			}
		}
		else
		{
			Slot = USomaLiquidMaterials::MakeMaterial(this, Kind, Shown, false, bShallow);
		}
	};
	const UMaterialInterface* SurfaceWas = UsedSurface;
	Dressed(UsedSurface, Material, ESomaLiquidSurface::Pool, ShownLook(), bChanged || bSheenNew);
	if (Surface && bSurfaceMade && UsedSurface && UsedSurface != SurfaceWas)
	{
		Surface->SetMaterial(0, UsedSurface);
	}
	Dressed(UsedDrop, DropMaterial, ESomaLiquidSurface::Bead, Told.Look, bChanged);
	if (Told.bLeavesFilm)
	{
		Dressed(UsedWet, WetMaterial, ESomaLiquidSurface::Film, Told.Look, bChanged);
		UsedWetOver = WetOverMaterial ? WetOverMaterial.Get() : USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::FilmOver);
	}
	else
	{
		UsedWet = WetMaterial;
		UsedWetOver = WetOverMaterial;
	}
}

FSomaLiquidLook USomaLiquidComponent::ShownLook() const
{
	const FSomaLiquidLook Look = bTold ? Told.Look : GetLiquid().Look;
	return bLies ? USomaLiquids::LookOfFilm(Look, Depth, LooksThick, Sheen) : Look;
}

FVector2D USomaLiquidComponent::PatternAt(int32 I, int32 J) const
{
	const FVector2D At(double(I) * StepX / 100.0, double(J) * StepY / 100.0);
	if (!bLies)
	{
		return At;
	}
	// (films that lie side by side, as on the stairs of a flight, begin at different places of the pattern, no further than some metres from 0: a mesh has its texture coordinates in half precision)
	const int32 Which = FMath::Abs(EdgeShape % 35);
	return FVector2D(1.13 * double(Which % 7), 1.61 * double(Which % 5)) + At * Sheen.Fineness();
}

int32 USomaLiquidComponent::LooseKindIn(USomaFluidComponent* Fluid)
{
	if (!Fluid)
	{
		return INDEX_NONE;
	}
	if (Which() == ESomaLiquidPreset::ByThickness)
	{
		return Fluid->AddLiquid(Thick, LooseMaterial ? LooseMaterial.Get() : DropMaterial.Get());
	}
	if (LooseTo.Get() != Fluid || LooseNumber == INDEX_NONE || LooseStamp != LookStamp)
	{
		// (The pool shows what it leaves on skin itself, so its loose liquid leaves no film of its own: which makes
		// it a liquid of its own to the world's loose liquid, under the liquid's name with _Pool after it.)
		FSomaLiquid Is = Told;
		Is.Material = LooseMaterial;
		Is.WetMaterial = nullptr;
		Is.WetOverMaterial = nullptr;
		Is.bLeavesFilm = false;
		// (and thins out to the film the pool shows there: thinned out to nothing, every drop left on oiled skin had a rim
		// through which the bare skin was seen, since the film under a liquid's skin is not drawn)
		Is.bOnFilm = Told.bLeavesFilm && !WetMaterial && !WetOverMaterial;
		Is.Name = FSomaLiquidWash::InPool(Is.Name);
		LooseNumber = Fluid->AddLiquidOf(Is);
		LooseTo = Fluid;
		LooseStamp = LookStamp;
	}
	return LooseNumber;
}

void USomaLiquidComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UWorld* World = GetWorld();
	if (!World || DeltaTime <= 0.f)
	{
		return;
	}
	const double Began = FPlatformTime::Seconds();
	Resolve();
	if (!bReady || PreparedHalf != HalfSize || PreparedCell != CellSize || bPreparedRound != bRound)
	{
		Prepare();
	}
	else if (PreparedEdge != FVector4(double(EdgeWanders), double(EdgeShape), double(Depth), 0.0))
	{
		DrawEdge();
		bDrawnStill = false;
	}
	if (CoatLook != LookStamp)
	{
		// (A coat with a thickness is laid out over a mesh in a second or two, on threads beside the game. So the world's loose liquid hears of one that leaves such a coat now, and not only when somebody is in it.)
		CoatLook = LookStamp;
		if (bTold && Told.bLeavesFilm && Told.Look.CoatThick > 0.f)
		{
			LooseKindIn(USomaFluidComponent::Of(this, true));
		}
	}
	Place();
	const double Dt = FMath::Min(double(DeltaTime), 0.1), Now = World->GetTimeSeconds();
	if (LooksAtSurface(Dt) || Now - FoundAt > 0.5 || Now < FoundAt)
	{
		FoundAt = Now;
		Met = AtSurface;
		FindBodies();
	}
	// (what each part of the work took, for soma.LiquidTrace: bodies and their bearing, the surface, wet skin and
	// its film, the drops, and the drawing of surface and drops)
	double Mark = FPlatformTime::Seconds();
	const auto Took = [this, &Mark](int32 Part)
	{
		const double At = FPlatformTime::Seconds();
		PartMs[Part] += 1000.0 * (At - Mark);
		Mark = At;
	};
	SkinMs = 0.0;
	Swap(In, InBefore);
	FMemory::Memzero(In.GetData(), In.Num() * sizeof(float));
	TendBodies(Dt);
	if (!IsRegistered())
	{
		// (whoever heard that somebody is wet has taken it away)
		return;
	}
	TendGoes();
	if (Ice)
	{
		Ice->Goes(Dt);
		Ice->Holds();
	}
	Took(0);
	// (what stands in it in its first frame has not come into it: nothing is stirred by that)
	if (bSettled)
	{
		Stir();
		Heave(Dt);
	}
	bSettled = true;
	Goes.Reset();
	Wave(Dt);
	if (Ice)
	{
		Ice->Keeps(Dt);
	}
	Took(1);
	SoakBodies(Dt);
	Took(2);
	PartMs[2] -= SkinMs;
	PartSkinMs += SkinMs;
	DripBodies(Dt);
	Took(3);
	Draw();
	if (Ice)
	{
		Ice->Draws(IceLook != LookStamp);
		IceLook = LookStamp;
		if (Ice->IsOver())
		{
			DropIce();
		}
	}
	DrawBodies();
	Took(4);
	CostMs = FMath::Max(1000.0 * (FPlatformTime::Seconds() - Began) - SkinMs, 0.0);
	++PartFrames;
	PartMost = FMath::Max(PartMost, CostMs);
	if (Now - PartSaidAt >= 1.0 || Now < PartSaidAt)
	{
		if (CVarSomaLiquidTrace.GetValueOnGameThread() > 0 && PartFrames > 0)
		{
			const double Each = 1.0 / double(PartFrames);
			const FIntPoint Has = HowMany();
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: pool work t=%.2f  %.2f ms a frame (%.2f at the most): bodies %.2f, surface %.2f, wet skin %.2f, drops %.2f, drawing %.2f; %d bodies, %d drops (and %.2f ms a frame in which the bodies worked out their skin, as they do each frame, asked for here)"),
				*GetPathName(), Now, (PartMs[0] + PartMs[1] + PartMs[2] + PartMs[3] + PartMs[4]) * Each, PartMost, PartMs[0] * Each, PartMs[1] * Each, PartMs[2] * Each, PartMs[3] * Each, PartMs[4] * Each,
				Has.X, Has.Y, PartSkinMs * Each);
		}
		PartSaidAt = Now;
		PartFrames = 0;
		PartMost = 0.0;
		PartSkinMs = 0.0;
		for (double& Ms : PartMs)
		{
			Ms = 0.0;
		}
	}
	if (Ice)
	{
		// (Last of all: whoever hears of it may take the pool out of the world.)
		Ice->Says(Now);
	}
}
