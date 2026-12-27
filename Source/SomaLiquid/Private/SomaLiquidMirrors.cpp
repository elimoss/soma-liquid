#include "SomaLiquidMirrors.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "RenderUtils.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "SomaFluidGpu.h"
#include "SomaFluidSurfaceComponent.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquidTwinComponent.h"
#include "SomaPoolTwinComponent.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<int32> CVarSomaLiquidMirrors(
	TEXT("soma.LiquidMirrors"), 1,
	TEXT("Where light is by rays (Lumen with hardware ray tracing): 1 has liquids and pools in mirrors too. 0 leaves them as the engine has them."));

/** Lumen's own switch: whether it traces against the triangles, which a liquid has, or against the simpler copies it keeps of the level, which a liquid has none of. */
static bool SomaLiquidMirrorsByRays()
{
	static IConsoleVariable* ByRays = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing"));
	return ByRays && ByRays->GetInt() != 0 && IsRayTracingEnabled();
}

/** Tells it when a picture is about to be drawn. */
class FSomaLiquidMirrorsView final : public FWorldSceneViewExtension
{
public:
	FSomaLiquidMirrorsView(const FAutoRegister& AutoReg, UWorld* InWorld, USomaLiquidMirrors* InOwner)
		: FWorldSceneViewExtension(AutoReg, InWorld)
		, Owner(InOwner)
	{
	}

	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override {}
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override {}
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override
	{
		if (USomaLiquidMirrors* Mirrors = Owner.Get())
		{
			Mirrors->BeforeDrawing(InViewFamily);
		}
	}

private:
	TWeakObjectPtr<USomaLiquidMirrors> Owner;
};

bool USomaLiquidMirrors::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && FApp::CanEverRender() && GRHISupportsRayTracing && IsRayTracingAllowed();
}

void USomaLiquidMirrors::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	View = FSceneViewExtensions::NewExtension<FSomaLiquidMirrorsView>(&InWorld, this);
	Sending = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddUObject(this, &USomaLiquidMirrors::BeforeSending);
}

void USomaLiquidMirrors::Deinitialize()
{
	FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(Sending);
	View.Reset();
	Clear();
	Super::Deinitialize();
}

USomaLiquidMirrors* USomaLiquidMirrors::Of(const UObject* In)
{
	const UWorld* World = In ? In->GetWorld() : nullptr;
	return World ? World->GetSubsystem<USomaLiquidMirrors>() : nullptr;
}

FString USomaLiquidMirrors::GetWhyNot(const UObject* In)
{
	const USomaLiquidMirrors* Mirrors = Of(In);
	return !Mirrors ? TEXT("this run cannot trace rays: r.RayTracing is off in the project, or the machine or the world is none for it")
		: !Mirrors->bShows ? TEXT("its bShows is off")
		: CVarSomaLiquidMirrors.GetValueOnGameThread() == 0 ? TEXT("soma.LiquidMirrors is 0")
		: !IsRayTracingEnabled() ? TEXT("r.RayTracing.Enable is 0")
		: !SomaLiquidMirrorsByRays() ? TEXT("r.Lumen.HardwareRayTracing is 0, so mirrors show what they show without rays")
		: Mirrors->HowMany() == 0 ? TEXT("there is no pool near a camera, and no loose liquid whose skin the graphics chip makes") : FString();
}

bool USomaLiquidMirrors::Works() const
{
	return bShows && CVarSomaLiquidMirrors.GetValueOnGameThread() != 0 && SomaLiquidMirrorsByRays();
}

void USomaLiquidMirrors::Clear()
{
	const auto Go = [](auto& All)
	{
		for (UActorComponent* Each : All)
		{
			if (IsValid(Each))
			{
				Each->DestroyComponent();
			}
		}
		All.Reset();
	};
	Go(Twins);
	Go(Pools);
}

/** One twin for each thing that is wanted, dressed as that is now: one whose thing is wanted no more goes, and a thing without any gets one, on what is drawn of it. */
template <typename TOf, typename TTwin, typename TWanted, typename TDrawn>
static void SomaLiquidMirrorsKeep(const UWorld* World, TArray<TObjectPtr<TTwin>>& Twins, const TWanted& Wanted, const TDrawn& Drawn)
{
	TSet<const TOf*> Has;
	for (int32 t = Twins.Num() - 1; t >= 0; --t)
	{
		TTwin* Twin = Twins[t];
		if (IsValid(Twin) && Wanted(Twin->Of.Get()))
		{
			Has.Add(Twin->Of.Get());
			Twin->Dress();
			continue;
		}
		if (IsValid(Twin))
		{
			Twin->DestroyComponent();
		}
		Twins.RemoveAtSwap(t, EAllowShrinking::No);
	}
	for (TObjectIterator<TOf> Each; Each; ++Each)
	{
		TOf* Of = *Each;
		if (Of->GetWorld() != World || Has.Contains(Of) || !Of->GetOwner() || !Wanted(Of))
		{
			continue;
		}
		TTwin* Twin = NewObject<TTwin>(Of->GetOwner(), NAME_None, RF_Transient);
		Twin->Of = Of;
		Twin->SetupAttachment(Drawn(Of));
		Twin->Dress();
		Twin->RegisterComponent();
		Twins.Add(Twin);
	}
}

void USomaLiquidMirrors::LookAnew()
{
	const double Near = FMath::Square(FMath::Max(double(Within), 0.0));
	const auto IsNear = [this, Near](const UPrimitiveComponent& Drawn)
	{
		return Drawn.IsRegistered() && Drawn.IsVisible()
			&& Eyes.ContainsByPredicate([&Drawn, Near](const FVector& Eye) { return Drawn.Bounds.GetBox().ComputeSquaredDistanceToPoint(Eye) < Near; });
	};
	SomaLiquidMirrorsKeep<USomaFluidSurfaceComponent>(GetWorld(), Twins,
		[&IsNear](const USomaFluidSurfaceComponent* Liquid) { return Liquid && Liquid->GetChipSkin().IsValid() && IsNear(*Liquid); },
		[](USomaFluidSurfaceComponent* Liquid) { return Liquid; });
	SomaLiquidMirrorsKeep<USomaLiquidComponent>(GetWorld(), Pools,
		[&IsNear](const USomaLiquidComponent* Pool) { return Pool && Pool->GetDrawnSurface() && Pool->GetDrawnSurface()->GetNumSections() > 0 && IsNear(*Pool->GetDrawnSurface()); },
		[](USomaLiquidComponent* Pool) { return Pool->GetDrawnSurface(); });
}

void USomaLiquidMirrors::BeforeSending(UWorld* In)
{
	if (In != GetWorld() || SentIn == GFrameCounter)
	{
		return;
	}
	SentIn = GFrameCounter;
	if (!Works())
	{
		if (HowMany() > 0)
		{
			Clear();
		}
		NextLook = 0.0;
		return;
	}
	if (const double Now = In->GetRealTimeSeconds(); Now >= NextLook)
	{
		NextLook = Now + 0.1;
		LookAnew();
	}
	for (USomaLiquidTwinComponent* Each : Twins)
	{
		if (IsValid(Each))
		{
			Each->Take();
		}
	}
	for (USomaPoolTwinComponent* Each : Pools)
	{
		if (IsValid(Each))
		{
			Each->Take();
		}
	}
}

void USomaLiquidMirrors::BeforeDrawing(const FSceneViewFamily& Views)
{
	if (DrawnIn == GFrameCounter || !Works())
	{
		return;
	}
	DrawnIn = GFrameCounter;
	Eyes.Reset();
	for (const FSceneView* Each : Views.Views)
	{
		if (Each)
		{
			Eyes.Add(Each->ViewLocation);
		}
	}
	for (USomaLiquidTwinComponent* Each : Twins)
	{
		if (IsValid(Each))
		{
			Each->Build(SeenThrough);
		}
	}
}
