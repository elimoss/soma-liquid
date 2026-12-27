#include "SomaLiquidLab.h"

#include "AssetCompilingManager.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "SomaCold.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquids.h"
#include "SomaMeltComponent.h"
#include "SomaSplashComponent.h"
#include "SomaSpoutComponent.h"
#include "SomaUprightPoolComponent.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogSomaLiquidLab, Log, All);

namespace SomaLiquidLab
{
	constexpr double Rate = 60.0;

	const TCHAR* const Ball = TEXT("/Engine/BasicShapes/Sphere.Sphere");
	const TCHAR* const Block = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* const Pipe = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");

	const FLinearColor Plaster(0.52f, 0.51f, 0.49f);
	const FLinearColor Clay(0.30f, 0.29f, 0.28f);
	const FLinearColor Slate(0.16f, 0.18f, 0.21f);
	const FLinearColor Dusk(0.13f, 0.18f, 0.23f);
	const FLinearColor Tile(0.30f, 0.58f, 0.60f);
	const FLinearColor Coral(0.85f, 0.16f, 0.06f);
	const FLinearColor Sand(0.80f, 0.62f, 0.34f);
}

ASomaLiquidLab::ASomaLiquidLab()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	DefaultPawnClass = nullptr;
	HUDClass = nullptr;
}

// ---- The scenes

void ASomaLiquidLab::Honey()
{
	// Honey that is poured on a slab: the strand folds up where it comes down, and the heap sinks into itself and spreads. Nothing but its own weight, thickness and surface does that.
	Fine(0.15f, 60000);
	Put(SomaLiquidLab::Block, FVector(48.0, 0.0, 60.0), FVector(4.0, 300.0, 240.0), SomaLiquidLab::Dusk);
	Put(SomaLiquidLab::Pipe, FVector(0.0, 0.0, 39.4), FVector(11.0, 11.0, 1.2), SomaLiquidLab::Clay);
	Pours(ESomaLiquidPreset::Honey, FVector(0.0, 0.0, 49.5), 8.f, 20.f);
	GoneUnder(24.0);
	Seen(FVector(-150.0, -20.0, 64.0), FVector(0.0, 0.0, 42.5), 22.0);
	Before = 0.2;
	Lasts = 12.0;
}

void ASomaLiquidLab::Kinds()
{
	// As much of each of five liquids, on five balls, from thin to thick. What sets them apart is their numbers, and all of them are in one simulation.
	Fine(0.15f, 60000);
	Put(SomaLiquidLab::Block, FVector(48.0, 0.0, 60.0), FVector(4.0, 300.0, 240.0), SomaLiquidLab::Dusk);
	const ESomaLiquidPreset Each[] = { ESomaLiquidPreset::Water, ESomaLiquidPreset::Quicksilver, ESomaLiquidPreset::Oil, ESomaLiquidPreset::Honey, ESomaLiquidPreset::Cheese };
	for (int32 n = 0; n < UE_ARRAY_COUNT(Each); ++n)
	{
		const double Aside = 8.5 * double(n - 2);
		Put(SomaLiquidLab::Ball, FVector(0.0, Aside, 40.0), FVector(5.0), SomaLiquidLab::Clay)->SetCastShadow(false);
		USomaSpoutComponent::StandOf(Holds, FVector(0.0, Aside, 46.0), FVector(0.0, Aside, 0.0), 5.f, 20.f, USomaLiquids::Preset(Each[n]));
	}
	GoneUnder(20.0);
	Seen(FVector(-220.0, 0.0, 36.5), FVector(0.0, 0.0, 36.5), 43.0);
	Before = 4.0;
	Lasts = 8.0;
}

void ASomaLiquidLab::Splash()
{
	// Two balls that fall into a pool of white water: what they strike out of it is real drops, and falls back in.
	Basin(ESomaLiquidPreset::Pearl, FVector2D(65.0, 90.0), 60.0, 54.0);
	Put(SomaLiquidLab::Block, FVector(94.0, 0.0, 200.0), FVector(4.0, 1200.0, 400.0), SomaLiquidLab::Dusk);
	if (USomaSplashComponent* Struck = USomaSplashComponent::Of(this))
	{
		// (as many drops as there may be: what falls in fast is in within a few frames)
		Struck->MostDrops = 20000;
	}
	At(-0.35, [this] { Throws(FVector(0.0, 25.0, 330.0), FVector::ZeroVector, 32.0, SomaLiquidLab::Coral); });
	At(2.6, [this] { Throws(FVector(-10.0, -230.0, 150.0), FVector(10.0, 330.0, 120.0), 26.0, SomaLiquidLab::Sand); });
	Seen(FVector(-330.0, -150.0, 180.0), FVector(0.0, 0.0, 92.0), 245.0);
	Lasts = 6.0;
}

void ASomaLiquidLab::Ice()
{
	// Cold goes across a pool while its waves run, and over the mouth of a pipe that pours into it: they set as they stand, and thaw.
	Basin(ESomaLiquidPreset::Water, FVector2D(75.0, 110.0), 46.0, 30.0);
	Put(SomaLiquidLab::Block, FVector(96.0, 45.0, 62.0), FVector(20.0, 40.0, 124.0), SomaLiquidLab::Slate);
	Put(SomaLiquidLab::Pipe, FVector(82.0, 45.0, 104.0), FVector(8.0, 8.0, 14.0), SomaLiquidLab::Clay)->SetWorldRotation(FRotator(90.0, 180.0, 0.0));
	USomaSpoutComponent::StandOf(Holds, FVector(74.0, 45.0, 104.0), FVector(0.0, 45.0, 100.0), 1500.f, 120.f, Of(ESomaLiquidPreset::Water));
	At(-0.6, [this] { Throws(FVector(-20.0, -30.0, 260.0), FVector(0.0, 0.0, -300.0), 24.0, SomaLiquidLab::Coral); });
	At(0.6, [this] { Throws(FVector(-10.0, 40.0, 240.0), FVector(0.0, 0.0, -300.0), 18.0, SomaLiquidLab::Sand); });
	Always = [this](double Dt)
	{
		const double Part = (Now - 0.6) / 2.2;
		if (Part < 0.0 || Part > 1.0)
		{
			return;
		}
		FSomaCold Cold;
		const double Aside = FMath::Lerp(-125.0, 125.0, Part);
		Cold.From = FVector(0.0, Aside - 20.0, 190.0);
		Cold.To = FVector(0.0, Aside, 30.0);
		Cold.Wide = 80.f;
		Cold.WideAtEnd = 120.f;
		Cold.Much = float(Dt / 0.35);
		Cold.StaysFor = 1.6f;
		Cold.ThawsIn = 1.6f;
		USomaColds::Chill(this, Cold);
	};
	Seen(FVector(-330.0, -160.0, 235.0), FVector(0.0, 0.0, 64.0), 295.0);
	Before = 1.5;
	Lasts = 8.0;
}

void ASomaLiquidLab::Melt()
{
	// A mesh that turns to liquid, from the top on, and looks as it did: here the ball that Unreal shows its materials on.
	Put(SomaLiquidLab::Block, FVector(0.0, 0.0, 17.0), FVector(44.0, 44.0, 34.0), SomaLiquidLab::Slate);
	USomaMeltComponent* Its = USomaMeltComponent::PutOn(Put(TEXT("/Engine/EditorMeshes/EditorShaderBall.EditorShaderBall"), FVector(0.0, 0.0, 52.0), FVector(36.0), SomaLiquidLab::Coral));
	if (!Its)
	{
		return;
	}
	Its->Preset = ESomaLiquidPreset::Custom;
	Its->Liquid = Of(ESomaLiquidPreset::Cheese);
	Its->Liquid.Behaviour.Viscosity *= 3.f;
	Its->Grain = 0.9f;
	Its->MostParticles = 40000;
	Its->Spreads = 14.f;
	// (once more, now that it is to be so fine)
	Its->Prepare();
	At(0.4, [Its] { Its->MeltFrom(FVector(0.0, 0.0, 70.0)); });
	Seen(FVector(-300.0, -90.0, 115.0), FVector(0.0, 0.0, 36.0), 150.0);
	Before = 3.0;
	Lasts = 7.0;
}

void ASomaLiquidLab::Upright()
{
	// A pool that stands on its side in a frame, with a gravity of its own into its plane: one ball goes in, one comes out.
	const double Wide = 150.0, High = 130.0, Sill = 16.0, Post = 12.0;
	for (const double Side : { -1.0, 1.0 })
	{
		Put(SomaLiquidLab::Block, FVector(0.0, Side * 0.5 * (Wide + Post), Sill + 0.5 * High), FVector(24.0, Post, High), SomaLiquidLab::Clay);
	}
	Put(SomaLiquidLab::Block, FVector(0.0, 0.0, 0.5 * Sill), FVector(24.0, Wide + 2.0 * Post, Sill), SomaLiquidLab::Clay);
	Put(SomaLiquidLab::Block, FVector(0.0, 0.0, Sill + High + 0.5 * Post), FVector(24.0, Wide + 2.0 * Post, Post), SomaLiquidLab::Clay);
	USomaUprightPoolComponent* Pool = NewObject<USomaUprightPoolComponent>(Holds);
	Pool->Preset = ESomaLiquidPreset::Custom;
	Pool->Liquid = Of(ESomaLiquidPreset::Quicksilver);
	Pool->Wide = float(Wide);
	Pool->High = Pool->Spring = float(High);
	Pool->bKeepsDrops = true;
	Pool->CellSize = 1.5f;
	Pool->SetWorldLocationAndRotation(FVector(0.0, 0.0, Sill), FRotator(0.0, 180.0, 0.0));
	Pool->RegisterComponent();
	At(0.3, [this] { Throws(FVector(-230.0, -60.0, 90.0), FVector(620.0, 70.0, 150.0), 24.0, SomaLiquidLab::Coral); });
	At(2.8, [this] { Throws(FVector(220.0, 40.0, 100.0), FVector(-420.0, -70.0, 220.0), 22.0, SomaLiquidLab::Sand); });
	Seen(FVector(-400.0, -240.0, 135.0), FVector(0.0, 0.0, 82.0), 335.0);
	// (it mirrors the place all round and not what the picture has of the ball, which would be a smear)
	CastChecked<ACameraActor>(Camera)->GetCameraComponent()->PostProcessSettings.ReflectionMethod = EReflectionMethod::None;
	Lasts = 6.0;
}

// ---- What they are put together with

void ASomaLiquidLab::Fine(float Size, int32 Most)
{
	if (USomaFluidComponent* Loose = USomaFluidComponent::Of(this))
	{
		Loose->ParticleSize = Size;
		Loose->MostParticles = Most;
		// (finer liquid takes more steps for the same time, and it is looked at closely here)
		Loose->MostSteps = 8;
	}
}

UStaticMeshComponent* ASomaLiquidLab::Put(const TCHAR* Mesh, const FVector& Middle, const FVector& Size, const FLinearColor& Colour)
{
	FActorSpawnParameters How;
	How.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AStaticMeshActor* Is = GetWorld()->SpawnActor<AStaticMeshActor>(Middle, FRotator::ZeroRotator, How);
	UStaticMeshComponent* Its = Is->GetStaticMeshComponent();
	Its->SetMobility(EComponentMobility::Movable);
	if (UStaticMesh* Shape = LoadObject<UStaticMesh>(nullptr, Mesh))
	{
		// (whatever size it comes in, and wherever in it its origin is)
		const FBox Box = Shape->GetBoundingBox();
		const FVector Scale = Size / Box.GetSize();
		Its->SetStaticMesh(Shape);
		Its->SetWorldScale3D(Scale);
		Is->SetActorLocation(Middle - Box.GetCenter() * Scale);
	}
	Its->SetCollisionProfileName(TEXT("BlockAll"));
	if (UMaterialInterface* Plain = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
	{
		UMaterialInstanceDynamic* Look = UMaterialInstanceDynamic::Create(Plain, Is);
		Look->SetVectorParameterValue(TEXT("Color"), Colour);
		for (int32 n = 0; n < Its->GetNumMaterials(); ++n)
		{
			Its->SetMaterial(n, Look);
		}
	}
	return Its;
}

FSomaLiquid ASomaLiquidLab::Of(ESomaLiquidPreset Preset) const
{
	FSomaLiquid Is = USomaLiquids::Preset(Preset);
	if (!Instead.IsEmpty() && !USomaLiquids::PresetByName(Instead, Is))
	{
		UE_LOG(LogSomaLiquidLab, Error, TEXT("there is no liquid '%s'"), *Instead);
	}
	return Is;
}

USomaSpoutComponent* ASomaLiquidLab::Pours(ESomaLiquidPreset Preset, const FVector& From, float Flow, float Speed)
{
	return USomaSpoutComponent::StandOf(Holds, From, From - FVector(0.0, 0.0, 100.0), Flow, Speed, Of(Preset));
}

void ASomaLiquidLab::GoneUnder(double Height)
{
	if (USomaFluidComponent* Loose = USomaFluidComponent::Of(this))
	{
		Loose->AddDrain(FVector(0.0, 0.0, 0.5 * Height), FVector(200.0, 200.0, 0.5 * Height));
	}
}

USomaLiquidComponent* ASomaLiquidLab::Basin(ESomaLiquidPreset Preset, const FVector2D& Half, double Level, double Deep)
{
	const double Thick = 10.0, High = Level + 7.0;
	for (const double Side : { -1.0, 1.0 })
	{
		Put(SomaLiquidLab::Block, FVector(Side * (Half.X + 0.5 * Thick), 0.0, 0.5 * High), FVector(Thick, 2.0 * (Half.Y + Thick), High), SomaLiquidLab::Plaster);
		Put(SomaLiquidLab::Block, FVector(0.0, Side * (Half.Y + 0.5 * Thick), 0.5 * High), FVector(2.0 * Half.X, Thick, High), SomaLiquidLab::Plaster);
	}
	Put(SomaLiquidLab::Block, FVector(0.0, 0.0, 0.5 * (Level - Deep)), FVector(2.0 * Half.X, 2.0 * Half.Y, Level - Deep), SomaLiquidLab::Tile);
	USomaLiquidComponent* Pool = USomaLiquidComponent::Pour(Holds, FVector(0.0, 0.0, Level), 0.f, Half, float(Deep));
	Pool->Preset = Instead.IsEmpty() ? Preset : ESomaLiquidPreset::Custom;
	Pool->Liquid = Of(Preset);
	return Pool;
}

void ASomaLiquidLab::Throws(const FVector& From, const FVector& Going, double Size, const FLinearColor& Colour)
{
	UStaticMeshComponent* Its = Put(SomaLiquidLab::Ball, From, FVector(Size), Colour);
	Its->SetCollisionProfileName(TEXT("PhysicsActor"));
	Its->SetSimulatePhysics(true);
	Its->SetPhysicsLinearVelocity(Going);
}

void ASomaLiquidLab::Seen(const FVector& From, const FVector& Middle, double Wide)
{
	const double Off = FVector::Dist(From, Middle);
	ACameraActor* Eye = GetWorld()->SpawnActor<ACameraActor>(From, (Middle - From).Rotation());
	UCameraComponent* Its = Eye->GetCameraComponent();
	Its->SetConstraintAspectRatio(false);
	Its->SetFieldOfView(float(FMath::RadiansToDegrees(2.0 * FMath::Atan(0.5 * Wide / Off))));
	// (the same light on every picture, however bright what is in it is)
	Its->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Its->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Its->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Its->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
	Its->PostProcessSettings.bOverride_AutoExposureBias = true;
	Its->PostProcessSettings.AutoExposureBias = -0.2f;
	// (and the same kind of light whatever the project has, one that a picture finds at once)
	Its->PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
	Its->PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
	Its->PostProcessSettings.bOverride_ReflectionMethod = true;
	Its->PostProcessSettings.ReflectionMethod = EReflectionMethod::ScreenSpace;
	Its->PostProcessSettings.bOverride_MotionBlurAmount = true;
	Its->PostProcessSettings.MotionBlurAmount = 0.f;
	Its->PostProcessSettings.bOverride_VignetteIntensity = true;
	Its->PostProcessSettings.VignetteIntensity = 0.f;
	Camera = Eye;
	// (shadows as fine as what is looked at is small)
	UDirectionalLightComponent* Light = CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());
	Light->SetDynamicShadowDistanceMovableLight(float(3.0 * Off));
	Light->SetCascadeDistributionExponent(1.5f);
}

void ASomaLiquidLab::Room()
{
	UWorld* World = GetWorld();
	Holds = World->SpawnActor<AActor>();
	Put(SomaLiquidLab::Block, FVector(0.0, 0.0, -10.0), FVector(1600.0, 2400.0, 20.0), SomaLiquidLab::Plaster);
	Put(SomaLiquidLab::Block, FVector(330.0, 0.0, 300.0), FVector(20.0, 2400.0, 640.0), SomaLiquidLab::Dusk);
	// The sun comes from behind the camera's left shoulder.
	const FRotator Shines(-46.0, 38.0, 0.0);
	Sun = World->SpawnActor<ADirectionalLight>(FVector(0.0, 0.0, 600.0), Shines);
	Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	Sun->GetLightComponent()->SetIntensity(5.f);
	Sun->SetActorRotation(Shines);
	if (ASkyLight* Sky = World->SpawnActorDeferred<ASkyLight>(ASkyLight::StaticClass(), FTransform::Identity))
	{
		// (a real place all round, that nobody sees but in what mirrors it: the one that Unreal shows its materials in)
		USkyLightComponent* Its = Sky->GetLightComponent();
		Its->SetMobility(EComponentMobility::Movable);
		Its->SourceType = SLS_SpecifiedCubemap;
		Its->Cubemap = LoadObject<UTextureCube>(nullptr, TEXT("/Engine/EditorMaterials/AssetViewer/EpicQuadPanorama_CC+EV1.EpicQuadPanorama_CC+EV1"));
		Its->bLowerHemisphereIsBlack = false;
		Its->Intensity = 1.f;
		Its->CubemapResolution = 512;
		Sky->FinishSpawning(FTransform::Identity);
	}
}

// ---- How it goes

void ASomaLiquidLab::StartPlay()
{
	const TCHAR* Told = FCommandLine::Get();
	FParse::Value(Told, TEXT("LiquidLab="), Scene);
	FParse::Value(Told, TEXT("LiquidLabOf="), Instead);
	FParse::Value(Told, TEXT("LiquidLabFilm="), Folder);
	const auto Sets = [](const FString& Name, const FString& Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name))
		{
			Variable->SetWithCurrentPriority(*Value);
		}
		else
		{
			UE_LOG(LogSomaLiquidLab, Error, TEXT("there is no console variable %s"), *Name);
		}
	};
	if (!Folder.IsEmpty())
	{
		FApp::SetFixedDeltaTime(1.0 / SomaLiquidLab::Rate);
		FApp::SetUseFixedTimeStep(true);
		// (each picture by itself: edges smoothed within it, and four of its points to one of the film's; and whatever is new is drawn at once, however long that takes)
		Sets(TEXT("r.AntiAliasingMethod"), TEXT("1"));
		Sets(TEXT("r.ScreenPercentage"), TEXT("100"));
		Sets(TEXT("r.PSOPrecache.ProxyCreationWhenPSOReady"), TEXT("0"));
		Shot = UGameViewportClient::OnScreenshotCaptured().AddUObject(this, &ASomaLiquidLab::Pictured);
	}
	FString All;
	FParse::Value(Told, TEXT("Set="), All, false);
	TArray<FString> Each;
	All.ParseIntoArray(Each, TEXT(","));
	for (const FString& One : Each)
	{
		if (FString Name, Value; One.Split(TEXT("="), &Name, &Value))
		{
			Sets(Name, Value);
		}
	}
	GAreScreenMessagesEnabled = false;

	Super::StartPlay();
	Room();
	const TPair<const TCHAR*, void (ASomaLiquidLab::*)()> Scenes[] = {
		{ TEXT("honey"), &ASomaLiquidLab::Honey }, { TEXT("kinds"), &ASomaLiquidLab::Kinds }, { TEXT("splash"), &ASomaLiquidLab::Splash },
		{ TEXT("ice"), &ASomaLiquidLab::Ice }, { TEXT("melt"), &ASomaLiquidLab::Melt }, { TEXT("upright"), &ASomaLiquidLab::Upright } };
	for (const auto& Is : Scenes)
	{
		if (Scene.Equals(Is.Key, ESearchCase::IgnoreCase))
		{
			(this->*Is.Value)();
		}
	}
	if (!Camera)
	{
		UE_LOG(LogSomaLiquidLab, Error, TEXT("there is no scene '%s'"), *Scene);
		FPlatformMisc::RequestExit(false);
	}
	// (a mesh that this Unreal has not prepared before is neither solid nor seen until it has)
	FAssetCompilingManager::Get().FinishAllCompilation();
	Now = -Before;
}

void ASomaLiquidLab::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Camera)
	{
		return;
	}
	if (APlayerController* Player = GetWorld()->GetFirstPlayerController(); Player && Player->GetViewTarget() != Camera)
	{
		Player->SetViewTarget(Camera);
	}
	const bool bFilm = !Folder.IsEmpty();
	const double Dt = bFilm ? 1.0 / SomaLiquidLab::Rate : double(DeltaSeconds);
	Now += Frame > 0 ? Dt : 0.0;
	for (int32 n = 0; n < Waiting.Num(); ++n)
	{
		if (Now >= Waiting[n].Key)
		{
			const TFunction<void()> Does = MoveTemp(Waiting[n].Value);
			Waiting.RemoveAt(n--);
			Does();
		}
	}
	if (Always)
	{
		Always(Dt);
	}
	if (bFilm && GEngine->GameViewport)
	{
		// Only what is kept is drawn, and before the first picture a few, for light and shadow to be there.
		const bool bKept = Now > -0.5 * Dt && Now < Lasts && Frame % 2 == 0;
		GEngine->GameViewport->bDisableWorldRendering = !bKept && !(Now < 0.0 && Frame % 10 == 0);
		if (bKept)
		{
			FScreenshotRequest::RequestScreenshot(TEXT("SomaLiquidLab"), false, false);
		}
		Unready += Now >= 0.0 && FAssetCompilingManager::Get().GetNumRemainingAssets() > 0 ? 1 : 0;
		if (Now > Lasts + 0.2)
		{
			FPlatformMisc::RequestExit(false);
		}
	}
	++Frame;
}

void ASomaLiquidLab::Pictured(int32 Width, int32 Height, const TArray<FColor>& Bitmap)
{
	const int32 Wide = Width / 2, High = Height / 2;
	if (Wide < 1 || High < 1 || Bitmap.Num() != Width * Height)
	{
		return;
	}
	TArray<FColor> Small;
	Small.SetNumUninitialized(Wide * High);
	for (int32 y = 0; y < High; ++y)
	{
		for (int32 x = 0; x < Wide; ++x)
		{
			// (evened out as light, and not as the numbers that a picture has for it)
			FLinearColor Sum(0.f, 0.f, 0.f, 0.f);
			for (int32 k = 0; k < 4; ++k)
			{
				Sum += FLinearColor(Bitmap[(2 * y + (k >> 1)) * Width + 2 * x + (k & 1)]);
			}
			FColor& Is = Small[y * Wide + x];
			Is = (Sum * 0.25f).ToFColorSRGB();
			Is.A = 255;
		}
	}
	const FString File = Folder / FString::Printf(TEXT("%04d.png"), Pictures);
	if (FImageUtils::SaveImageByExtension(*File, FImageView(Small.GetData(), Wide, High)))
	{
		++Pictures;
	}
	else
	{
		UE_LOG(LogSomaLiquidLab, Error, TEXT("%s could not be written"), *File);
	}
}

void ASomaLiquidLab::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Shot.IsValid())
	{
		UGameViewportClient::OnScreenshotCaptured().Remove(Shot);
		UE_LOG(LogSomaLiquidLab, Display, TEXT("%s: %d pictures of %.0f s in %s; in %d frames Unreal was still making something ready"), *Scene, Pictures, Lasts, *Folder, Unready);
	}
	Super::EndPlay(EndPlayReason);
}
