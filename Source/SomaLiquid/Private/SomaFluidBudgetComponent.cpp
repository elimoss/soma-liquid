#include "SomaFluidBudgetComponent.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidPipelines.h"
#include "UObject/UObjectIterator.h"

/** Every liquid of a world: its own, and those that somebody has for itself. */
static void SomaFluidsOf(const UWorld* World, TArray<USomaFluidComponent*>& Out)
{
	for (TObjectIterator<USomaFluidComponent> It; It; ++It)
	{
		if (IsValid(*It) && It->GetWorld() == World && It->IsRegistered())
		{
			Out.Add(*It);
		}
	}
}

USomaFluidBudgetComponent::USomaFluidBudgetComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

USomaFluidBudgetComponent* USomaFluidBudgetComponent::Of(const UObject* WorldContextObject, bool bMake)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		return nullptr;
	}
	for (TObjectIterator<USomaFluidBudgetComponent> It; It; ++It)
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
	USomaFluidBudgetComponent* Made = NewObject<USomaFluidBudgetComponent>(Holds);
	Made->RegisterComponent();
	return Made;
}

void USomaFluidBudgetComponent::OnRegister()
{
	Super::OnRegister();
	SomaLiquidPipelines::Readies(*this);
}

void USomaFluidBudgetComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const double Now = GetWorld()->GetTimeSeconds();
	if (LookedAt < 0.0 || Now < LookedAt || Now - LookedAt >= double(LooksEvery))
	{
		LookedAt = Now;
		Looks();
	}
	static const IConsoleVariable* Trace = IConsoleManager::Get().FindConsoleVariable(TEXT("soma.FluidTrace"));
	if (SaidAt < 0.0 || Now < SaidAt || Now - SaidAt >= 1.0)
	{
		if (Trace && Trace->GetInt() > 0 && SaidLooks > 0)
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluid budget t=%.2f  %d particles in the level (at most %d), %d of them left over and awake (at most %d); %d have begun to dry up; %d looks, %.3f ms each"),
				*GetPathName(), Now, LastInLevel, MostInLevel, LastInSight, MostInSight, HasDried - SaidDried, SaidLooks, SaidMs / double(SaidLooks));
		}
		SaidAt = Now;
		SaidLooks = 0;
		SaidMs = 0.0;
		SaidDried = HasDried;
	}
}

void USomaFluidBudgetComponent::Looks()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidBudget);
	const double From = FPlatformTime::Seconds();
	const UWorld* World = GetWorld();
	Eyes.Reset();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (const APlayerController* Player = It->Get())
		{
			FRotator Looks;
			Player->GetPlayerViewPoint(Eyes.AddDefaulted_GetRef(), Looks);
		}
	}
	TArray<USomaFluidComponent*> Fluids;
	SomaFluidsOf(World, Fluids);
	// What there is, and what of it might go.
	struct FMayGo
	{
		float Little;
		int32 Of;
		int32 Which;
	};
	TArray<TArray<FSomaFluidPatch>> Patches;
	Patches.SetNum(Fluids.Num());
	TArray<FMayGo> MayGo;
	LastInLevel = LastInSight = 0;
	for (int32 f = 0; f < Fluids.Num(); ++f)
	{
		Fluids[f]->GetPatches(Patches[f], PatchSize);
		for (int32 p = 0; p < Patches[f].Num(); ++p)
		{
			const FSomaFluidPatch& Each = Patches[f][p];
			// (what has only just been put back is as a rule at rest again soon: a puddle that somebody walks up to, or a room that comes into view)
			const bool bAway = Each.AwayFor > 0.f, bLeft = Each.Youngest > SparesFor && (bAway || Each.AwakeFor > SparesWoken);
			if (bAway && Each.bInUse)
			{
				// (a stream that waits for somebody to come by: it costs nothing, and is there to stay)
				continue;
			}
			LastInLevel += Each.Num - Each.OnBodies - Each.Stays - Each.Drying;
			LastInSight += !bAway && bLeft ? Each.Loose() : 0;
			if (Each.Loose() > 0 && !Each.bInUse && bLeft)
			{
				if (const float Little = HowLittleMissed(Fluids[f], Each); Little >= 0.f)
				{
					MayGo.Add({ Little, f, p });
				}
			}
		}
	}
	MayGo.Sort([](const FMayGo& One, const FMayGo& Other) { return One.Little > Other.Little; });
	// What has lain for long enough goes in any case, and then as much more as there is too much, what is missed least first.
	// (A tenth more of that than there has to: what lies at rest is worked out again for as long as some of it dries, and is not to be woken for a few drops again and again.)
	int32 OverLevel = MostInLevel > 0 && LastInLevel > MostInLevel ? LastInLevel - MostInLevel + MostInLevel / 10 : 0, OverSight = MostInSight > 0 ? LastInSight - MostInSight : 0;
	struct FGoes
	{
		TArray<FSomaFluidPatch> Old;
		TArray<FSomaFluidPatch> More;
		int32 Most = 0;
	};
	TArray<FGoes> Goes;
	Goes.SetNum(Fluids.Num());
	for (const bool bOld : { true, false })
	{
		for (const FMayGo& Each : MayGo)
		{
			const FSomaFluidPatch& Patch = Patches[Each.Of][Each.Which];
			const bool bAway = Patch.AwayFor > 0.f, bHasLain = DriesAfter > 0.f && Patch.LiesStill > DriesAfter;
			const int32 Loose = Patch.Loose(), Over = FMath::Max(OverLevel, bAway ? 0 : OverSight);
			if (bHasLain != bOld || (!bOld && Over <= 0))
			{
				continue;
			}
			FGoes& Its = Goes[Each.Of];
			(bOld ? Its.Old : Its.More).Add(Patch);
			const int32 Go = bOld ? Loose : FMath::Min(Loose, Over);
			Its.Most += bOld ? 0 : Go;
			OverLevel -= Go;
			OverSight -= bAway ? 0 : Go;
		}
	}
	int32 Dried = 0;
	for (int32 f = 0; f < Fluids.Num(); ++f)
	{
		Dried += Fluids[f]->Dry(Goes[f].Old, DriesOver);
		Dried += Goes[f].Most > 0 ? Fluids[f]->Dry(Goes[f].More, DriesOver, Goes[f].Most) : 0;
	}
	HasDried += Dried;
	++SaidLooks;
	SaidMs += 1000.0 * (FPlatformTime::Seconds() - From);
	// (told last: whoever hears it may do what it likes with the liquid)
	if (OnDries.IsBound())
	{
		for (int32 f = 0; f < Fluids.Num(); ++f)
		{
			for (const TArray<FSomaFluidPatch>* Those : { &Goes[f].Old, &Goes[f].More })
			{
				for (const FSomaFluidPatch& Each : *Those)
				{
					// (take it away too, or this)
					if (IsRegistered() && IsValid(Fluids[f]))
					{
						OnDries.Broadcast(Fluids[f], Each);
					}
				}
			}
		}
	}
}

float USomaFluidBudgetComponent::HowLittleMissed_Implementation(const USomaFluidComponent* Fluid, const FSomaFluidPatch& Patch) const
{
	double Nearest = Eyes.Num() > 0 ? MAX_dbl : 0.0;
	for (const FVector& Eye : Eyes)
	{
		Nearest = FMath::Min(Nearest, FVector::Dist(Eye, Patch.Middle));
	}
	const bool bFilm = Patch.Thick > 0.f && Fluid && Patch.Thick < 2.f * Fluid->ParticleSize;
	const float Little = (0.01f * float(Nearest) + 0.1f * FMath::Min(Patch.LiesStill, 20.f)) * (bFilm ? 1.5f : 1.f);
	return Patch.bSeen ? Little : 1.e6f + Little;
}

void USomaFluidBudgetComponent::GetCounts(int32& InLevel, int32& InSight, int32& Dried) const
{
	InLevel = LastInLevel;
	InSight = LastInSight;
	Dried = HasDried;
}

int32 USomaFluidBudgetComponent::DryLoose(const UObject* WorldContextObject, float Round)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
	if (!World)
	{
		return 0;
	}
	// Where any of it lies on somebody, in cubes as wide as what stays round that is far: only the cubes about a place have any within reach of it.
	const double Reach = FMath::Max(double(Round), 1.0);
	const auto CubeOf = [Reach](const FVector& At) { return FInt64Vector3(FMath::FloorToInt64(At.X / Reach), FMath::FloorToInt64(At.Y / Reach), FMath::FloorToInt64(At.Z / Reach)); };
	TArray<USomaFluidComponent*> All;
	SomaFluidsOf(World, All);
	TArray<FVector> On;
	for (const USomaFluidComponent* Each : All)
	{
		Each->GetOnBodies(On);
	}
	TMap<FInt64Vector3, TArray<FVector>> InCubes;
	for (const FVector& Each : On)
	{
		InCubes.FindOrAdd(CubeOf(Each)).Add(Each);
	}
	const auto Stays = [&InCubes, &CubeOf, Reach](const FVector& At)
	{
		const FInt64Vector3 In = CubeOf(At);
		for (int32 n = 0; n < 27 && InCubes.Num() > 0; ++n)
		{
			const TArray<FVector>* Its = InCubes.Find(FInt64Vector3(In.X + n % 3 - 1, In.Y + n / 3 % 3 - 1, In.Z + n / 9 - 1));
			if (Its && Its->ContainsByPredicate([&At, Reach](const FVector& Each) { return FVector::DistSquared(At, Each) < Reach * Reach; }))
			{
				return true;
			}
		}
		return false;
	};
	int32 Went = 0;
	for (USomaFluidComponent* Each : All)
	{
		Went += Each->ClearLoose(Stays);
	}
	UE_LOG(LogSomaLiquid, Log, TEXT("%d particles of loose liquid were taken out of %s"), Went, *World->GetName());
	return Went;
}
