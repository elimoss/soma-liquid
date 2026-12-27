#include "SomaLiquidHall.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "RenderUtils.h"
#include "SceneView.h"
#include "SceneViewExtension.h"

static TAutoConsoleVariable<int32> CVarSomaLiquidHall(
	TEXT("soma.LiquidHall"), -1,
	TEXT("The dark hall that metals mirror where the engine has no mirrors (USomaLiquidHall): -1 goes by the level and by the engine; 0 never; 1 always, also beside the engine's own mirrors, to look at it."));

/** Tells it when a picture is about to be drawn. */
class FSomaLiquidHallView final : public FWorldSceneViewExtension
{
public:
	FSomaLiquidHallView(const FAutoRegister& AutoReg, UWorld* InWorld, USomaLiquidHall* InOwner)
		: FWorldSceneViewExtension(AutoReg, InWorld)
		, Owner(InOwner)
	{
	}

	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override {}
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override {}
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override
	{
		if (USomaLiquidHall* Hall = Owner.Get())
		{
			Hall->BeforeDrawing(InViewFamily);
		}
	}

private:
	TWeakObjectPtr<USomaLiquidHall> Owner;
};

UMaterialParameterCollection* USomaLiquidHall::Collection()
{
	static const TCHAR* const Path = TEXT("/SomaLiquid/Liquid/MPC_SomaLiquidHall.MPC_SomaLiquidHall");
	static TWeakObjectPtr<UMaterialParameterCollection> Loaded;
	static bool bNone = false;
	if (!Loaded.IsValid() && !bNone)
	{
		bNone = !FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(FString(Path)));
		Loaded = bNone ? nullptr : LoadObject<UMaterialParameterCollection>(nullptr, Path, nullptr, LOAD_NoWarn);
	}
	return Loaded.Get();
}

bool USomaLiquidHall::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && FApp::CanEverRender();
}

void USomaLiquidHall::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	View = FSceneViewExtensions::NewExtension<FSomaLiquidHallView>(&InWorld, this);
}

void USomaLiquidHall::Deinitialize()
{
	View.Reset();
	Super::Deinitialize();
}

USomaLiquidHall* USomaLiquidHall::Of(const UObject* In)
{
	const UWorld* World = In ? In->GetWorld() : nullptr;
	return World ? World->GetSubsystem<USomaLiquidHall>() : nullptr;
}

FString USomaLiquidHall::GetWhyNot(const UObject* In)
{
	const USomaLiquidHall* Hall = Of(In);
	const int32 Asked = CVarSomaLiquidHall.GetValueOnGameThread();
	return !Hall ? TEXT("this run draws nothing, or the world is none of a game")
		: !Collection() ? TEXT("the plugin's collection for it is not there (Plugins/SomaLiquid/Content/Liquid/MPC_SomaLiquidHall; made by -run=SomaLiquidLooks)")
		: Asked == 0 ? TEXT("soma.LiquidHall is 0")
		: Asked < 0 && !Hall->bShows ? TEXT("its bShows is off: nobody has said that this level is a dark hall")
		: Asked < 0 && Hall->bMirrors ? TEXT("the engine has mirrors here (Lumen's reflections), and the metals show those")
		: !Hall->bSeen ? TEXT("no picture has been drawn since") : FString();
}

void USomaLiquidHall::BeforeDrawing(const FSceneViewFamily& Views)
{
	const FSceneView* First = Views.Views.Num() > 0 ? Views.Views[0] : nullptr;
	// (what is photographed for the game's own use, a map or a portrait, says nothing about the picture that somebody looks at)
	if (!First || First->bIsSceneCapture || First->bIsReflectionCapture)
	{
		return;
	}
	static IConsoleVariable* const Allowed = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.Reflections.Allow"));
	bMirrors = First->FinalPostProcessSettings.ReflectionMethod == EReflectionMethod::Lumen && Views.EngineShowFlags.LumenReflections && (!Allowed || Allowed->GetInt() != 0)
		&& DoesPlatformSupportLumenGI(First->GetShaderPlatform());
	const int32 Asked = CVarSomaLiquidHall.GetValueOnGameThread();
	const bool bWanted = Asked > 0 || (Asked < 0 && bShows && !bMirrors);
	const FLinearColor Now[2] = { FLinearColor(bWanted ? 1.f : 0.f, FMath::Max(Bright, 0.f), FMath::Max(Far, 100.f), FMath::Max(Slab, 10.f)), FLinearColor(FMath::Clamp(Stone, 0.f, 1.f), FMath::Clamp(Haze, 0.f, 1.f), 0.f, 0.f) };
	if (Now[0] == Told[0] && Now[1] == Told[1])
	{
		return;
	}
	// (as long as nobody has asked for it, nothing of the plugin's content is loaded for it)
	UMaterialParameterCollection* const Of = bWanted || bSeen ? Collection() : nullptr;
	UMaterialParameterCollectionInstance* const In = Of && GetWorld() ? GetWorld()->GetParameterCollectionInstance(Of) : nullptr;
	Told[0] = Now[0];
	Told[1] = Now[1];
	bSeen = bWanted && In;
	if (In)
	{
		In->SetVectorParameterValue(TEXT("HallIs"), Now[0]);
		In->SetVectorParameterValue(TEXT("HallOf"), Now[1]);
	}
}
