#include "SomaBlobComponent.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "SomaBlobShape.h"
#include "SomaFluidComponent.h"
#include "SomaFluidPull.h"
#include "SomaFluidState.h"
#include "SomaFluidSurfaceComponent.h"
#include "SomaLiquidAsset.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"

/** It looks about so often (s), and so often where no player is within so far of it (cm). Somebody who is on their way to it counts from as much further off as they go in so long (s), and no more than so far (cm). */
static constexpr double SomaBlobLooks = 0.1, SomaBlobLooksFar = 1.0, SomaBlobFar = 3000.0, SomaBlobAhead = 0.3, SomaBlobMostAhead = 200.0;
/** It lies down once nobody has been near for so long (s) and it has gone no faster than so (cm/s) for so long (s), on what is no steeper than that (the upright part of the way it faces). */
static constexpr double SomaBlobAlone = 1.0, SomaBlobSlow = 1.5, SomaBlobStill = 0.5, SomaBlobLevel = 0.985;

USomaBlobComponent::USomaBlobComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	bWantsOnUpdateTransform = true;
}

USomaBlobComponent* USomaBlobComponent::Put(AActor* Owner, FVector On, const FSomaLiquid& InLiquid, float InLitres)
{
	if (!Owner)
	{
		return nullptr;
	}
	USomaBlobComponent* Made = NewObject<USomaBlobComponent>(Owner);
	Made->Preset = ESomaLiquidPreset::Custom;
	Made->Liquid = InLiquid;
	Made->Litres = InLitres;
	Made->SetUsingAbsoluteLocation(true);
	Made->SetUsingAbsoluteRotation(true);
	Made->SetUsingAbsoluteScale(true);
	Made->SetRelativeLocation(On);
	Made->RegisterComponent();
	return Made;
}

FSomaLiquid USomaBlobComponent::GetLiquid() const
{
	return LiquidAsset ? LiquidAsset->GetLiquid() : Preset == ESomaLiquidPreset::Custom ? Liquid : USomaLiquids::Preset(Preset);
}

FSomaLiquid USomaBlobComponent::InSkin(const FSomaLiquid& Of) const
{
	FSomaLiquid Its = Of;
	FSomaLiquidBehaviour& Does = Its.Behaviour;
	// (Drawn together by its own surface any harder, it throws drops at sixty steps a second: its skin does that, FSomaFluidPull::bToItsMiddle.)
	Does.Coheres = FMath::Min(Does.Coheres, 0.3f);
	Does.Clings = Does.Stays = Does.Slips = Does.Sticks = 0.f;
	Does.Wets = -1.f;
	if (bLookOfItsOwn)
	{
		Its.Look = Look;
		Its.Material = nullptr;
	}
	return Its;
}

USomaFluidComponent* USomaBlobComponent::Into(bool bMake) const
{
	return IsValid(PoursInto) && PoursInto->IsRegistered() ? PoursInto.Get() : USomaFluidComponent::Of(this, bMake);
}

float USomaBlobComponent::GetRadius() const
{
	return FMath::Pow(0.75f * 1000.f * FMath::Clamp(Litres, 0.05f, 4.f) / UE_PI, 1.f / 3.f);
}

FVector USomaBlobComponent::GetMiddle() const
{
	if (Is != EIs::Lies)
	{
		return Is == EIs::Awake ? MiddleIs : BurstAt;
	}
	return GetComponentTransform().TransformPositionNoScale(FVector(0.0, 0.0, Shape.IsValid() ? double(Shape->Lies().Middle) : 0.57 * double(GetRadius())));
}

bool USomaBlobComponent::Says(const FString& Why)
{
	if (WhyNot != Why)
	{
		WhyNot = Why;
		UE_LOG(LogSomaLiquid, Warning, TEXT("%s: %s"), *GetPathName(), *Why);
	}
	return false;
}

void USomaBlobComponent::OnRegister()
{
	Super::OnRegister();
	if (!bHomed)
	{
		Home = GetRelativeTransform();
		bHomed = true;
	}
	bLooked = false;
	const UWorld* World = GetWorld();
	if (!World || IsTemplate())
	{
		return;
	}
	AsksShape();
	if (!World->IsGameWorld())
	{
		// (nothing ticks there: it is to be seen as it is put)
		Shape->IsAtRest(true);
	}
	Draws();
}

void USomaBlobComponent::OnUnregister()
{
	if (Is == EIs::Awake)
	{
		TakesOut();
		Is = EIs::Lies;
	}
	if (Picture)
	{
		Picture->DestroyComponent();
		Picture = nullptr;
	}
	Shown.Reset();
	bDressed = false;
	Super::OnUnregister();
}

void USomaBlobComponent::OnUpdateTransform(EUpdateTransformFlags Flags, ETeleportType Teleport)
{
	Super::OnUpdateTransform(Flags, Teleport);
	if (!bMovesItself && !EnumHasAnyFlags(Flags, EUpdateTransformFlags::PropagateFromParent))
	{
		Home = GetRelativeTransform();
	}
}

void USomaBlobComponent::AsksShape()
{
	// (by how fine the liquid is that it goes into, or would be if there were any yet)
	const USomaFluidComponent* Fluid = Into(false);
	Fluid = Fluid ? Fluid : GetDefault<USomaFluidComponent>(USomaFluidComponent::ClassToMake().Get());
	const float Spacing = FMath::Pow(Fluid->GetParticleVolume(), 1.f / 3.f);
	Shape = FSomaBlobShape::Of(1000.f * FMath::Clamp(Litres, 0.05f, 4.f), FMath::Clamp(Tight, 0.25f, 4.f), Spacing, SomaFluidCellOf(Fluid->SkinCell, Spacing));
}

void USomaBlobComponent::Draws()
{
	if (!bDraws || Is != EIs::Lies || !GetOwner())
	{
		if (Picture)
		{
			Picture->SetVisibility(false);
		}
		return;
	}
	const bool bNew = Shape.IsValid() && Shape != Shown && Shape->IsAtRest();
	if (bNew)
	{
		Shown = Shape;
	}
	if (!Shown.IsValid())
	{
		return;
	}
	const bool bMake = !Picture;
	if (bMake)
	{
		Picture = NewObject<USomaFluidSurfaceComponent>(GetOwner(), NAME_None, RF_Transient);
		Picture->SetupAttachment(this);
		Picture->SetUsingAbsoluteScale(true);
		Picture->SetTranslucentSortPriority(1);
	}
	if (const FSomaLiquid Now = InSkin(GetLiquid()); !bDressed || !USomaLiquids::Same(Now, Drawn))
	{
		Picture->SetMaterial(0, Now.Material ? Now.Material.Get() : USomaLiquidMaterials::MakeMaterial(this, ESomaLiquidSurface::Loose, SomaFluidLookOf(Now)));
		Drawn = Now;
		bDressed = true;
	}
	if (bMake || bNew)
	{
		Picture->SetSurface(Shown->Lies().Skin, Shown->Lies().Box);
	}
	if (bMake)
	{
		Picture->RegisterComponent();
	}
	Picture->SetVisibility(true);
}

/** Whether every player there is looks from a good way off, and is there. (Where there is none, nobody says how far off that is.) */
static bool SomaBlobIsFar(const UWorld& World, const FVector& At)
{
	bool bAny = false;
	for (FConstPlayerControllerIterator It = World.GetPlayerControllerIterator(); It; ++It)
	{
		if (const APlayerController* Player = It->Get())
		{
			FVector From;
			FRotator Way;
			Player->GetPlayerViewPoint(From, Way);
			const APawn* Pawn = Player->GetPawn();
			if (FVector::DistSquared(From, At) < FMath::Square(SomaBlobFar) || (Pawn && FVector::DistSquared(Pawn->GetActorLocation(), At) < FMath::Square(SomaBlobFar)))
			{
				return false;
			}
			bAny = true;
		}
	}
	return bAny;
}

bool USomaBlobComponent::IsAnyNear()
{
	const UWorld* World = GetWorld();
	const FVector Middle = GetMiddle();
	const double Within = double(FMath::Max(GetRadius(), Is == EIs::Lies && Shape.IsValid() ? Shape->Lies().Wide : 0.f)) + double(FMath::Max(WakesWithin, 10.f));
	TArray<FOverlapResult> Found;
	World->OverlapMultiByObjectType(Found, Middle, FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), FCollisionShape::MakeSphere(float(Within + SomaBlobMostAhead)),
		FCollisionQueryParams(SCENE_QUERY_STAT(SomaBlobNear), false));
	bool bAny = false;
	TMap<TWeakObjectPtr<const UPrimitiveComponent>, FTransform> Now;
	for (const FOverlapResult& Each : Found)
	{
		const UPrimitiveComponent* Its = Each.GetComponent();
		if (!Its || Its->Mobility != EComponentMobility::Movable || Now.Contains(Its))
		{
			continue;
		}
		const FTransform Where = Its->GetComponentTransform();
		Now.Add(Its, Where);
		const double Off = FMath::Sqrt(Its->Bounds.GetBox().ComputeSquaredDistanceToPoint(Middle));
		if (Off > Within + FMath::Min(Its->GetComponentVelocity().Size() * SomaBlobAhead, SomaBlobMostAhead))
		{
			continue;
		}
		// Somebody, whether they move or not; or a thing that is not where it was. (What was there when it looked about for the first time has always been there.)
		const FTransform* Was = Things.Find(Its);
		bAny |= Cast<APawn>(Its->GetOwner()) != nullptr || (bLooked && (!Was || !Was->Equals(Where, 0.05)));
	}
	Things = MoveTemp(Now);
	bLooked = true;
	return bAny;
}

void USomaBlobComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (bTells)
	{
		// (whoever hears it may do anything, and take this out of the world too)
		bTells = false;
		OnBurst.Broadcast(this, BurstBy.Get(), BurstAt);
		return;
	}
	const UWorld* World = GetWorld();
	if (DeltaTime <= 0.f || !World || !IsWhole())
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	const bool bLooks = Now >= LooksAt || LooksAt - Now > 2.0;
	if (bLooks)
	{
		LooksAt = Now + (SomaBlobIsFar(*World, GetMiddle()) ? SomaBlobLooksFar : SomaBlobLooks);
		Loose = Into(false);
	}
	const USomaFluidComponent* Fluid = Is == EIs::Awake ? In.Get() : Loose.Get();
	if (Is == EIs::Awake && (!Fluid || !Fluid->IsRegistered() || (Fluid->GetPulled(Pull) <= 0.f && (bHeld || Now - WokeAt > 0.5 || Now < WokeAt))))
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("%s: what was in it has been taken out of the world"), *GetPathName());
		BurstAt = MiddleIs;
		if (USomaFluidComponent* Its = In.Get())
		{
			LetsGo(*Its);
		}
		Is = EIs::Gone;
		return;
	}
	// Liquid that comes flying or running is looked for in each frame (it is there in one or two), somebody and something ten times a second.
	const bool bStirs = Fluid && Fluid->Stirs(FBox::BuildAABB(GetMiddle(), FVector(double(GetRadius()) + 10.0)), 10.f, 0.05f, Is == EIs::Awake ? Number : int32(INDEX_NONE));
	if (bLooks && Is == EIs::Lies)
	{
		AsksShape();
		Draws();
	}
	if (bStirs || (bLooks && IsAnyNear()))
	{
		NearAt = Now;
		if (Is == EIs::Lies && Now >= TriesAt && !WakesAsItLies())
		{
			TriesAt = Now + 0.5;
		}
	}
	TriesAt = FMath::Min(TriesAt, Now + 0.5);
}

bool USomaBlobComponent::WakesAsItLies()
{
	AsksShape();
	const FSomaBlobShape::FLies& Lies = Shape->Lies();
	const FTransform Place = GetComponentTransform();
	TArray<FVector> At;
	At.Reserve(Lies.At.Num());
	for (const FVector3f& Its : Lies.At)
	{
		At.Add(Place.TransformPositionNoScale(FVector(Its)));
	}
	return Wakes(At, {}, Place.TransformPositionNoScale(FVector(0.0, 0.0, double(Lies.Middle))), FVector::ZeroVector);
}

int32 USomaBlobComponent::Tells(USomaFluidComponent& Fluid)
{
	// (when it first goes there, and when its description here has changed: a number of that liquid that is changed from elsewhere stays changed)
	if (const FSomaLiquid Now = GetLiquid(); ToldTo.Get() != &Fluid || Plain == INDEX_NONE || !USomaLiquids::Same(Now, Told))
	{
		Plain = Fluid.AddLiquidOf(Now);
		Told = Now;
		ToldTo = &Fluid;
	}
	return Plain;
}

bool USomaBlobComponent::Wakes(TConstArrayView<FVector> At, TConstArrayView<FVector> Goes, const FVector& Middle, const FVector& Going)
{
	USomaFluidComponent* Fluid = Into(true);
	if (!Fluid)
	{
		return Says(TEXT("there can be no loose liquid here (USomaFluidComponent), and so it is no liquid either"));
	}
	const int32 Of = Tells(*Fluid);
	FSomaLiquid Now;
	const int32 Apart = Fluid->GetLiquid(Of, Now) ? Fluid->AddApart(Of, InSkin(Now)) : INDEX_NONE;
	if (Apart == INDEX_NONE)
	{
		return Says(TEXT("as many liquids are told apart there already as can be, so it stays a picture of itself"));
	}
	if (Fluid->PourAt(Apart, At, Goes, true) < At.Num())
	{
		Fluid->RemoveApart(Apart);
		return Says(FString::Printf(TEXT("there is no room for its %d particles (USomaFluidComponent::MostParticles), so it stays a picture of itself"), At.Num()));
	}
	FSomaFluidPull Holds = FSomaBlobShape::PullOf(GetRadius(), FMath::Clamp(Tight, 0.25f, 4.f), float(FMath::Max(FMath::Abs(double(GetWorld()->GetGravityZ())), 100.0)), Apart);
	Holds.Rods[0].A = Holds.Rods[0].B = FVector3f(Middle);
	Holds.Rods[0].GoesA = Holds.Rods[0].GoesB = FVector3f(Going);
	Number = Apart;
	Pull = Fluid->AddPull(Holds);
	In = Fluid;
	Hears = Fluid->OnBeforeSteps.AddUObject(this, &USomaBlobComponent::Follows);
	MiddleIs = Middle;
	GoingIs = Going;
	bHeld = false;
	StillFor = 0.f;
	NearAt = WokeAt = GetWorld()->GetTimeSeconds();
	Is = EIs::Awake;
	WhyNot.Empty();
	Draws();
	return true;
}

void USomaBlobComponent::Follows(float Dt)
{
	USomaFluidComponent* Fluid = In.Get();
	FVector Middle, Going;
	if (Is != EIs::Awake || !Fluid || Fluid->GetPulled(Pull, &Middle, &Going) <= 0.f)
	{
		// (it came in since the last steps, and is looked at after these)
		return;
	}
	bHeld = true;
	MiddleIs = Middle;
	GoingIs = Going;
	// Nothing solid comes nearer to its middle than what it gives lets it: then it has burst, and these steps are already those of the liquid that was in it.
	FSomaLiquidTouch Touch;
	if (Gives < 1.f && Fluid->FindTouch(Number, Middle, (1.f - FMath::Max(Gives, 0.f)) * GetRadius(), Touch))
	{
		Bursts(Touch.Body.Get(), Touch.At);
		return;
	}
	Settles(*Fluid, Dt);
}

void USomaBlobComponent::Settles(USomaFluidComponent& Fluid, float Dt)
{
	if (GetWorld()->GetTimeSeconds() - NearAt < SomaBlobAlone || GoingIs.Size() > SomaBlobSlow)
	{
		StillFor = 0.f;
		return;
	}
	StillFor += Dt;
	if (StillFor < SomaBlobStill)
	{
		return;
	}
	// (looked at again in a while, if it is not to be now)
	StillFor *= 0.5f;
	FSomaLiquidTouch Floor;
	if (!Shape.IsValid() || !Shape->IsAtRest() || !Fluid.FindTouch(Number, MiddleIs, 1.2f * GetRadius(), Floor) || Floor.Body.IsValid() || Floor.Faces.Z < SomaBlobLevel || Floor.Going.Size() > SomaBlobSlow
		|| FMath::Abs(Floor.Off - Shape->Lies().Middle) > 0.15f * GetRadius())
	{
		return;
	}
	// It lies there by itself: what is in it goes out of the world, and its picture is there in the same frame.
	TakesOut();
	Is = EIs::Lies;
	bMovesItself = true;
	SetWorldLocationAndRotation(FVector(MiddleIs.X, MiddleIs.Y, Floor.At.Z), FRotator(0.0, GetComponentRotation().Yaw, 0.0));
	bMovesItself = false;
	Draws();
}

void USomaBlobComponent::LetsGo(USomaFluidComponent& Fluid)
{
	Fluid.OnBeforeSteps.Remove(Hears);
	Fluid.RemovePull(Pull);
	Fluid.RemoveApart(Number);
	Hears.Reset();
	Pull = Number = INDEX_NONE;
	In.Reset();
}

void USomaBlobComponent::TakesOut()
{
	if (USomaFluidComponent* Fluid = In.Get())
	{
		Fluid->ClearLiquid(Number);
		LetsGo(*Fluid);
	}
}

void USomaBlobComponent::Bursts(AActor* By, const FVector& At)
{
	if (USomaFluidComponent* Fluid = In.Get())
	{
		LetsGo(*Fluid);
	}
	Is = EIs::Burst;
	BurstBy = By;
	BurstAt = At;
	bTells = true;
}

void USomaBlobComponent::Burst(AActor* By)
{
	if (!IsWhole() || !IsRegistered())
	{
		return;
	}
	const FVector At = GetMiddle();
	USomaFluidComponent* Fluid = Is == EIs::Lies ? Into(true) : nullptr;
	if (Fluid)
	{
		AsksShape();
		TArray<FVector> Places;
		for (const FVector3f& Its : Shape->Lies().At)
		{
			Places.Add(GetComponentTransform().TransformPositionNoScale(FVector(Its)));
		}
		Fluid->PourAt(Tells(*Fluid), Places);
	}
	Bursts(By, At);
	Draws();
	bTells = false;
	OnBurst.Broadcast(this, By, At);
}

bool USomaBlobComponent::Throw(FVector From, FVector Velocity, FVector Spin)
{
	const UWorld* World = GetWorld();
	if (!IsRegistered() || !World || !World->IsGameWorld())
	{
		return Says(TEXT("it is in no game that is being played, and can't be thrown"));
	}
	if (Is == EIs::Awake)
	{
		TakesOut();
	}
	Is = EIs::Lies;
	AsksShape();
	const USomaFluidComponent* Fluid = Into(true);
	TArray<FVector3f> Ball;
	if (Fluid)
	{
		const float Spacing = FMath::Pow(Fluid->GetParticleVolume(), 1.f / 3.f);
		FSomaBlobShape::Ball(FSomaBlobShape::DropsIn(1000.f * FMath::Clamp(Litres, 0.05f, 4.f), Spacing), Spacing, Ball);
	}
	TArray<FVector> At, Goes;
	for (const FVector3f& Its : Ball)
	{
		At.Add(From + FVector(Its));
		Goes.Add(Velocity + FVector::CrossProduct(Spin, FVector(Its)));
	}
	const bool bThrown = Wakes(At, Goes, From, Velocity);
	Draws();
	return bThrown;
}

void USomaBlobComponent::PutBack()
{
	if (Is == EIs::Awake)
	{
		TakesOut();
	}
	Is = EIs::Lies;
	WhyNot.Empty();
	// (whatever stands beside it then has always stood there)
	bLooked = false;
	bMovesItself = true;
	SetRelativeTransform(Home);
	bMovesItself = false;
	if (IsRegistered())
	{
		AsksShape();
		Draws();
	}
}
