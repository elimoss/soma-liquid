#include "SomaSplashComponent.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquidGuests.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"
#include "SomaSplashSheet.h"
#include "UObject/UObjectIterator.h"

struct FSomaSplashPool
{
	TWeakObjectPtr<USomaLiquidComponent> Pool;
	FSomaSplashes Splashes;
	/** Those of whoever is near its surface, one guest's after the other's. */
	TArray<FSomaSplashes::FRod> Rods;
	/** What has been thrown and not told yet (OnSplash): when that was told last, how much it is, the middle of it times that, and how fast the fastest struck. */
	double ToldAt = -1.0;
	double Volume = 0.0;
	FVector At = FVector::ZeroVector;
	double Struck = 0.0;
};

struct FSomaSplashState
{
	TArray<FSomaLiquidGuest> Guests;
	TArray<FSomaSplashPool> Pools;
	TArray<FVector> Eyes;
	FRandomStream Chance;
	int32 Numbers = 0;
	/** When it last looked for pools and guests, and when it last saw where they are (s, the world's time). */
	double LookedAt = -1.0;
	double SeenAt = -1.0;
	/** For soma.FluidTrace: when it last said what its work took, over how many frames since then, all together and at the most (ms). */
	double SaidAt = -1.0;
	int32 Frames = 0;
	double AllMs = 0.0;
	double MostMs = 0.0;
};

static bool SomaSplashTraces()
{
	static const IConsoleVariable* Trace = IConsoleManager::Get().FindConsoleVariable(TEXT("soma.FluidTrace"));
	return Trace && Trace->GetInt() > 0;
}

USomaSplashComponent::USomaSplashComponent()
	: State(MakeShared<FSomaSplashState>())
{
	PrimaryComponentTick.bCanEverTick = true;
	// (after everybody's poses are final, as the pools)
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	State->Chance.Initialize(20261225);
}

USomaSplashComponent* USomaSplashComponent::Of(const UObject* WorldContextObject, bool bMake)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		return nullptr;
	}
	for (TObjectIterator<USomaSplashComponent> It; It; ++It)
	{
		if (IsValid(*It) && It->GetWorld() == World && It->IsRegistered())
		{
			return *It;
		}
	}
	if (!bMake)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	AActor* Holds = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!Holds)
	{
		return nullptr;
	}
	USomaSplashComponent* Made = NewObject<USomaSplashComponent>(Holds);
	Made->RegisterComponent();
	return Made;
}

void USomaSplashComponent::OnUnregister()
{
	// (What it has thrown goes with it, if that was in a liquid of its own.)
	if (Own)
	{
		Own->DestroyComponent();
		Own = nullptr;
	}
	State->Guests.RemoveAll([](const FSomaLiquidGuest& Each) { return !Each.bTold; });
	State->Pools.Reset();
	State->LookedAt = State->SeenAt = -1.0;
	Super::OnUnregister();
}

void USomaSplashComponent::AddThing(USceneComponent* Thing, FVector A, FVector B, float Radius)
{
	if (!Thing || Radius <= 0.f)
	{
		return;
	}
	RemoveThing(Thing);
	FSomaLiquidGuest& New = State->Guests.AddDefaulted_GetRef();
	New.Is = Thing;
	New.bTold = true;
	New.Number = ++State->Numbers;
	New.Shapes.Add({ INDEX_NONE, A, B, double(Radius) });
	AddTickPrerequisiteComponent(Thing);
}

void USomaSplashComponent::RemoveThing(USceneComponent* Thing)
{
	State->Guests.RemoveAll([Thing](const FSomaLiquidGuest& Each) { return Each.bTold && Each.Is == Thing; });
}

USomaFluidComponent* USomaSplashComponent::MakeDrops()
{
	if (Kept.Num() == 0)
	{
		// (loading it takes some milliseconds, and those aren't to be the splash's first frame's)
		Kept.Add(USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Loose));
	}
	if (!Into && !Own && GetOwner())
	{
		// (made before anybody falls in: it isn't to cost a frame then)
		Own = NewObject<USomaFluidComponent>(GetOwner(), USomaFluidComponent::ClassToMake(), NAME_None, RF_Transient);
		Own->bByItself = true;
		Own->ParticleSize = DropSize;
		Own->SkinCell = 0.7f;
		Own->MostParticles = FMath::Clamp(3 * MostDrops, 1000, 60000);
		Own->bOldestMakesRoom = true;
		// (A splash is no deeper than a few drops, and most of it flies by itself: that asks for less than a jet that lands or a puddle that levels.)
		Own->MostPressRounds = 15;
		Own->MostSteps = 2;
		Own->RegisterComponent();
	}
	return GetDrops();
}

void USomaSplashComponent::Finds()
{
	const UWorld* World = GetWorld();
	const auto IsOne = [this, World](const USomaLiquidComponent* Pool)
	{
		return IsValid(Pool) && Pool->GetWorld() == World && Pool->IsRegistered() && !Pool->bLies && Pool->bLoose && Pool->Depth >= LeastDepth && (Pools.Num() == 0 || Pools.Contains(Pool));
	};
	State->Pools.RemoveAll([&IsOne](const FSomaSplashPool& Each) { return !IsOne(Each.Pool.Get()); });
	for (TObjectIterator<USomaLiquidComponent> It; It; ++It)
	{
		if (IsOne(*It) && !State->Pools.ContainsByPredicate([&It](const FSomaSplashPool& Each) { return Each.Pool == *It; }))
		{
			State->Pools.AddDefaulted_GetRef().Pool = *It;
			AddTickPrerequisiteComponent(*It);
			// (a metal's is another)
			Kept.AddUnique(USomaLiquidMaterials::MaterialFor(ESomaLiquidSurface::Loose, It->GetLiquid().Look));
		}
	}
	if (State->Pools.Num() == 0)
	{
		State->Guests.RemoveAll([](const FSomaLiquidGuest& Each) { return !Each.bTold || !Each.Is.IsValid(); });
		return;
	}
	if (USomaFluidComponent* To = MakeDrops())
	{
		// (What leaves in this frame is stepped in this frame.)
		To->AddTickPrerequisiteComponent(this);
	}
	FindsGuests();
}

void USomaSplashComponent::FindsGuests()
{
	const UWorld* World = GetWorld();
	for (FSomaLiquidGuest& Each : State->Guests)
	{
		Each.bStays = Each.bTold && Each.Is.IsValid();
	}
	const auto Known = [this](const USceneComponent* Is, const UObject* Asset = nullptr, const UObject* Physics = nullptr)
	{
		FSomaLiquidGuest* Its = State->Guests.FindByPredicate([&](const FSomaLiquidGuest& Each) { return Each.Is == Is && (Each.bTold || (Each.Of[0] == Asset && Each.Of[1] == Physics)); });
		if (Its)
		{
			Its->bStays = true;
		}
		return Its != nullptr;
	};
	const auto New = [this](USceneComponent* Is, TArray<FSomaLiquidGuest::FShape>&& Shapes, const UObject* Asset = nullptr, const UObject* Physics = nullptr)
	{
		FSomaLiquidGuest& Its = State->Guests.AddDefaulted_GetRef();
		Its.Is = Is;
		Its.Of[0] = Asset;
		Its.Of[1] = Physics;
		Its.bStays = true;
		Its.Number = ++State->Numbers;
		Its.Shapes = MoveTemp(Shapes);
		AddTickPrerequisiteComponent(Is);
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s of %s may splash: %d shapes"), *GetPathName(), *Is->GetName(), *GetNameSafe(Is->GetOwner()), Its.Shapes.Num());
	};
	// Characters, also those who aren't drawn now: they may come up out of a pool a moment after they are. Of several meshes on one of them (a head, hair, clothes) the one with the most shapes in physics speaks for
	// all, and one that is drawn before one that isn't.
	TMap<const AActor*, USkeletalMeshComponent*> Walks;
	TSet<const AActor*> Bodied;
	for (TObjectIterator<USkeletalMeshComponent> It; It; ++It)
	{
		USkeletalMeshComponent* Mesh = *It;
		if (!SomaLiquidGuests::MayGoIn(Mesh) || Mesh->GetWorld() != World)
		{
			continue;
		}
		const AActor* Whose = Mesh->GetOwner();
		USkeletalMeshComponent*& Most = Walks.FindOrAdd(Whose);
		Most = !Most || SomaLiquidGuests::Speaks(*Mesh) > SomaLiquidGuests::Speaks(*Most) ? Mesh : Most;
		for (const AActor* Each = Whose; Each; Each = Each->GetAttachParentActor())
		{
			Bodied.Add(Each);
		}
	}
	for (const TPair<const AActor*, USkeletalMeshComponent*>& Each : Walks)
	{
		const UPhysicsAsset* Physics = Each.Value->GetPhysicsAsset();
		const USkeletalMesh* Asset = Each.Value->GetSkeletalMeshAsset();
		if (Known(Each.Value, Asset, Physics))
		{
			continue;
		}
		New(Each.Value, SomaLiquidGuests::ShapesOf(*Each.Value), Asset, Physics);
	}
	// What physics moves near a pool, and a pawn that has no body but its capsule.
	TArray<FOverlapResult> Hits;
	for (const FSomaSplashPool& Each : State->Pools)
	{
		const USomaLiquidComponent* Pool = Each.Pool.Get();
		// (whoever may be in it before this is asked again)
		constexpr double Soon = 300.0;
		World->OverlapMultiByObjectType(Hits, Pool->GetComponentLocation(), FRotator(0.0, Pool->GetComponentRotation().Yaw, 0.0).Quaternion(), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllDynamicObjects),
			FCollisionShape::MakeBox(FVector(Pool->HalfSize.X, Pool->HalfSize.Y, 50.0) + Soon));
		for (const FOverlapResult& Hit : Hits)
		{
			UPrimitiveComponent* Comp = Hit.GetComponent();
			const APawn* Pawn = Comp ? Cast<APawn>(Comp->GetOwner()) : nullptr;
			if (!Comp || Comp->GetOwner() == Pool->GetOwner() || Comp->IsA<USkinnedMeshComponent>() || Comp->ComponentHasTag(USomaFluidComponent::PoursThroughTag)
				|| !(Pawn ? Comp == Pawn->GetRootComponent() && !Bodied.Contains(Pawn) : Comp->IsSimulatingPhysics()) || Known(Comp))
			{
				continue;
			}
			TArray<FSomaLiquidGuest::FShape> Shapes;
			if (const UBodySetup* Setup = Comp->GetBodySetup())
			{
				SomaLiquidGuests::Rods(Setup->AggGeom, Comp->GetComponentScale(), INDEX_NONE, Shapes);
			}
			New(Comp, MoveTemp(Shapes));
		}
	}
	State->Guests.RemoveAll([](const FSomaLiquidGuest& Each) { return !Each.bStays; });
}

void USomaSplashComponent::Follows(FSomaSplashPool& Each, bool bAnew)
{
	const USomaLiquidComponent* Pool = Each.Pool.Get();
	const double Level = Pool->GetComponentLocation().Z;
	// (so near that they can't be in it before the next frame)
	constexpr double Near = 100.0;
	const FTransform Lies(FRotator(0.0, Pool->GetComponentRotation().Yaw, 0.0), Pool->GetComponentLocation());
	int32 First = 0;
	for (const FSomaLiquidGuest& Guest : State->Guests)
	{
		const FSphere Round = Guest.Round();
		const FVector From = Lies.InverseTransformPositionNoScale(Round.Center);
		const double Reach = Round.W + Near;
		if (!Guest.IsThere() || FMath::Abs(From.X) > Pool->HalfSize.X + Reach || FMath::Abs(From.Y) > Pool->HalfSize.Y + Reach || FMath::Abs(From.Z) > Reach)
		{
			continue;
		}
		// (kept one guest's after the other's, in the order of the guests, and whoever isn't near any more behind them all)
		const int32 Num = Guest.Shapes.Num(), Had = Each.Rods.IndexOfByPredicate([&Guest](const FSomaSplashes::FRod& Rod) { return Rod.Of == Guest.Number; });
		if (Had == INDEX_NONE)
		{
			Each.Rods.InsertDefaulted(First, Num);
		}
		else if (Had != First)
		{
			TArray<FSomaSplashes::FRod> Moves;
			for (int32 s = 0; s < Num; ++s)
			{
				Moves.Add(MoveTemp(Each.Rods[Had + s]));
			}
			Each.Rods.RemoveAt(Had, Num);
			Each.Rods.Insert(MoveTemp(Moves), First);
		}
		for (int32 s = 0; s < Num; ++s)
		{
			const FSomaLiquidGuest::FShape& Shape = Guest.Shapes[s];
			FSomaSplashes::FRod& Rod = Each.Rods[First + s];
			FVector A, B;
			// (one that isn't there now is as far away as can be, and nothing is known of it when it comes back)
			const bool bThere = Guest.Places(Shape, A, B);
			Rod.bKnown = bThere && Rod.Of == Guest.Number && Rod.Radius > 0.0 && !bAnew;
			Rod.Of = Guest.Number;
			Rod.Radius = bThere ? Shape.Radius : 0.0;
			Rod.WasA = Rod.A;
			Rod.WasB = Rod.B;
			if (bThere)
			{
				Rod.A = A - FVector(0.0, 0.0, Level);
				Rod.B = B - FVector(0.0, 0.0, Level);
			}
			else
			{
				Rod.A = Rod.B = FVector(0.0, 0.0, 1.e6);
			}
		}
		First += Num;
	}
	Each.Rods.SetNum(First);
}

void USomaSplashComponent::Tells(const FSomaSplashPool& Each, float DeltaTime) const
{
	// The pool is told of whoever goes through its surface, for it finds only some of them by itself: where they are, and how fast they go where it cuts them.
	USomaLiquidComponent* Pool = Each.Pool.Get();
	const FVector Level(0.0, 0.0, Pool->GetComponentLocation().Z);
	for (const FSomaSplashes::FRod& Rod : Each.Rods)
	{
		if (Rod.Radius > 0.0 && FMath::Min(Rod.A.Z, Rod.B.Z) < Rod.Radius && FMath::Max(Rod.A.Z, Rod.B.Z) > -Rod.Radius)
		{
			const double Climbs = Rod.B.Z - Rod.A.Z, On = FMath::Abs(Climbs) > 1.e-3 ? FMath::Clamp(-Rod.A.Z / Climbs, 0.0, 1.0) : 0.5;
			const double Rises = Rod.bKnown && DeltaTime > 0.f ? FMath::Lerp(Rod.A.Z - Rod.WasA.Z, Rod.B.Z - Rod.WasB.Z, On) / double(DeltaTime) : 0.0;
			// (faster than that nobody goes: it was put there)
			Pool->GoesThrough(Rod.A + Level, Rod.B + Level, float(Rod.Radius), FMath::Abs(Rises) < 2000.0 ? float(Rises) : 0.f);
		}
	}
}

void USomaSplashComponent::Strike(FSomaSplashPool& Each, float DeltaTime)
{
	USomaLiquidComponent* Pool = Each.Pool.Get();
	USomaFluidComponent* To = GetDrops();
	if (!To || (Each.Rods.Num() == 0 && !Each.Splashes.IsBusy() && Each.Volume <= 0.0))
	{
		return;
	}
	const FVector Middle = Pool->GetComponentLocation();
	bool bSeen = SeenFrom <= 0.f || State->Eyes.Num() == 0;
	for (const FVector& Eye : State->Eyes)
	{
		bSeen |= FVector::Dist2D(Eye, Middle) - Pool->HalfSize.Size() < double(SeenFrom);
	}
	if (bSeen)
	{
		Tells(Each, DeltaTime);
	}
	const FSomaLiquid Liquid = Pool->GetLiquid();
	FSomaSplashes::FHow How;
	How.Strikes = bSeen ? double(Strikes) : 0.0;
	How.MostDrops = double(MostDrops);
	How.Least = double(LeastHeight);
	How.Size = FMath::Pow(double(To->GetParticleVolume()), 1.0 / 3.0);
	How.Viscosity = double(Liquid.Behaviour.Viscosity);
	int32 Kind = INDEX_NONE;
	const FSomaSplashes::FTold Told = Each.Splashes.Step(MakeArrayView(Each.Rods), double(DeltaTime), How,
		[Pool, &Middle](const FVector& At) { return Pool->IsOver(FVector(At.X, At.Y, Middle.Z)) && !Pool->IsSolid(FVector(At.X, At.Y, Middle.Z)); },
		[this]() { return double(State->Chance.FRand()); },
		[&](const FVector& At, const FVector& Threw, double When)
		{
			// Where the surface stands heaped up beside what goes in, the same push has lifted it there, and what leaves it has that much less to climb. So it goes no higher than it would from the surface at rest, and what
			// wouldn't get over the heap is in it.
			const double Heaped = FMath::Max(double(Pool->GetSurfaceHeight(FVector(At.X, At.Y, Middle.Z))) - Middle.Z, 0.0), Left = Threw.Z * FMath::Abs(Threw.Z) - 2.0 * How.Falls * Heaped;
			if (Left <= 0.0)
			{
				return false;
			}
			if (Kind == INDEX_NONE)
			{
				// (its own kind, as somebody pours or throws it: it leaves its film on skin by itself)
				FSomaLiquid Its = Liquid;
				Its.Material = Pool->LooseMaterial ? Pool->LooseMaterial : Its.Material;
				Kind = Pool->Preset == ESomaLiquidPreset::ByThickness && !Pool->LiquidAsset ? To->AddLiquid(Pool->Thick, Pool->LooseMaterial ? Pool->LooseMaterial.Get() : Pool->DropMaterial.Get()) : To->AddLiquidOf(Its);
			}
			// It comes out of the surface as that stands there, waves and all: from under it, as out of a pipe, for a pool takes in whatever is under its surface.
			const FVector Goes(Threw.X, Threw.Y, FMath::Sqrt(Left));
			return To->AddParticle(Kind, FVector(At.X, At.Y, Middle.Z + Heaped + At.Z) - Goes * When, Goes, float(When));
		});
	if (Told.Drops > 0)
	{
		const double Volume = double(Told.Drops) * FMath::Cube(How.Size);
		NumThrown += Told.Drops;
		Thrown += Volume;
		Each.Volume += Volume;
		Each.At += (Told.At + FVector(0.0, 0.0, Middle.Z)) * Volume;
		Each.Struck = FMath::Max(Each.Struck, Told.Pace);
		// (what is seen through them is mostly the pool that they come out of)
		To->SetSeenBefore(Middle, FVector2D(Pool->HalfSize.X, Pool->HalfSize.Y), float(Pool->GetComponentRotation().Yaw));
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Each.Volume > 0.0 && (Now - Each.ToldAt > 0.1 || Now < Each.ToldAt))
	{
		const FVector At = Each.At / Each.Volume;
		const float Struck = float(Each.Struck), Volume = float(Each.Volume);
		Each.ToldAt = Now;
		Each.Volume = Each.Struck = 0.0;
		Each.At = FVector::ZeroVector;
		if (SomaSplashTraces())
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: splash t=%.2f  %s at %.0f %.0f %.0f: %.0f cm3 thrown, struck at %.0f cm/s; %d drops in all, %d columns to come; it took %.2f ms"),
				*GetPathName(), Now, *Pool->GetName(), At.X, At.Y, At.Z, Volume, Struck, NumThrown, Each.Splashes.NumColumns(), CostMs);
		}
		OnSplash.Broadcast(Pool, At, Struck, Volume);
	}
}

void USomaSplashComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UWorld* World = GetWorld();
	if (!World || DeltaTime <= 0.f)
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaSplash);
	const double From = FPlatformTime::Seconds(), Now = World->GetTimeSeconds();
	if (State->LookedAt < 0.0 || Now < State->LookedAt || Now - State->LookedAt > 0.5)
	{
		State->LookedAt = Now;
		Finds();
	}
	// (Where somebody was a moment ago is known, and not where they were before a while in which it didn't look.)
	const double Since = Now - State->SeenAt;
	const bool bAnew = State->SeenAt < 0.0 || Since <= 0.0 || Since > 0.25;
	State->SeenAt = Now;
	State->Eyes.Reset();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (const APlayerController* Player = It->Get())
		{
			FRotator Looks;
			Player->GetPlayerViewPoint(State->Eyes.AddDefaulted_GetRef(), Looks);
		}
	}
	// (Whoever hears of a splash may take a pool away.)
	const TSharedPtr<FSomaSplashState> Holds = State;
	for (int32 p = 0; p < State->Pools.Num(); ++p)
	{
		if (State->Pools[p].Pool.IsValid())
		{
			Follows(State->Pools[p], bAnew);
			Strike(State->Pools[p], bAnew ? DeltaTime : float(Since));
		}
	}
	CostMs = 1000.0 * (FPlatformTime::Seconds() - From);
	++State->Frames;
	State->AllMs += CostMs;
	State->MostMs = FMath::Max(State->MostMs, CostMs);
	if (Now - State->SaidAt >= 1.0 || Now < State->SaidAt)
	{
		if (SomaSplashTraces())
		{
			int32 Near = 0;
			for (const FSomaSplashPool& Each : State->Pools)
			{
				Near += Each.Rods.Num();
			}
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: splash work t=%.2f  %.3f ms a frame (%.3f at the most) in %d frames: %d pools, %d who may go in, %d of their shapes near a surface"),
				*GetPathName(), Now, State->AllMs / double(State->Frames), State->MostMs, State->Frames, State->Pools.Num(), State->Guests.Num(), Near);
		}
		State->SaidAt = Now;
		State->Frames = 0;
		State->AllMs = State->MostMs = 0.0;
	}
}
