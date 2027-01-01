#include "SomaLiquidLab.h"

#include "Animation/AnimationAsset.h"
#include "AssetCompilingManager.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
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
#include "SomaFluidPull.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquids.h"
#include "SomaMeltComponent.h"
#include "SomaSplashComponent.h"
#include "SomaSpoutComponent.h"
#include "SomaLiquidColumnComponent.h"
#include "SomaLiquidPillarComponent.h"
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

	/** A stroke of a letter, by its centre line: a part of an ellipse about a point (Y to the right, Z up from the base line) from one angle to another (degrees), or a straight line from that point by Across and Up if both angles are 0. */
	struct FStroke
	{
		double Y, Z, Across, Up, From = 0.0, To = 0.0;
	};

	struct FLetter
	{
		double Width;
		/** Height of the liquid surface over the base line while the letter floats. The q floats higher than the others: without its tail in sight it reads as an a. */
		double Water;
		TArray<FStroke> Strokes;
	};

	/** The radius of a stroke and the gap between two letters (cm). A lower-case letter is 32 cm high. */
	constexpr double Stroke = 4.3, Gap = 5.4;

	/** "soma-liquid". The hyphen is part of the letter before it, since a hyphen by itself would float on the surface. */
	const TArray<FLetter>& Name()
	{
		static const FStroke Bowl{ 16.0, 16.0, 12.0, 12.0, 0.0, 360.0 };
		static const TArray<FLetter> Is = {
			{ 25.0, 3.5, { { 12.5, 22.5, 8.5, 6.5, 30.0, 270.0 }, { 12.5, 9.5, 8.5, 6.5, 90.0, -150.0 } } },
			{ 32.0, 3.5, { Bowl } },
			{ 42.0, 3.5, { { 4.0, 4.0, 0.0, 24.0 }, { 12.5, 19.5, 8.5, 8.5, 180.0, 0.0 }, { 21.0, 4.0, 0.0, 15.5 }, { 29.5, 19.5, 8.5, 8.5, 180.0, 0.0 }, { 38.0, 4.0, 0.0, 15.5 } } },
			{ 57.0, 3.5, { Bowl, { 28.0, 4.0, 0.0, 24.0 }, { 42.0, 16.0, 11.0, 0.0 } } },
			{ 8.0, 3.5, { { 4.0, 4.0, 0.0, 41.0 } } },
			{ 8.0, 3.5, { { 4.0, 4.0, 0.0, 24.0 }, { 4.0, 41.0, 0.0, 0.01 } } },
			{ 32.0, -4.0, { Bowl, { 28.0, -8.0, 0.0, 36.0 } } },
			{ 30.0, 3.5, { { 4.0, 15.0, 0.0, 13.0 }, { 15.0, 15.0, 11.0, 11.0, 180.0, 360.0 }, { 26.0, 4.0, 0.0, 24.0 } } },
			{ 8.0, 3.5, { { 4.0, 4.0, 0.0, 24.0 }, { 4.0, 41.0, 0.0, 0.01 } } },
			{ 32.0, 3.5, { Bowl, { 28.0, 4.0, 0.0, 41.0 } } } };
		return Is;
	}

	/** The centre lines of a letter as straight pieces. */
	TArray<TPair<FVector2D, FVector2D>> Lines(const FLetter& Letter)
	{
		TArray<TPair<FVector2D, FVector2D>> Out;
		for (const FStroke& Each : Letter.Strokes)
		{
			const int32 Bits = FMath::Max(FMath::CeilToInt32(FMath::Abs(Each.To - Each.From) / 22.5), 1);
			const auto Along = [&Each](double Part)
			{
				const double Angle = FMath::DegreesToRadians(FMath::Lerp(Each.From, Each.To, Part));
				return Each.From != Each.To ? FVector2D(Each.Y + Each.Across * FMath::Cos(Angle), Each.Z + Each.Up * FMath::Sin(Angle)) : FVector2D(Each.Y + Part * Each.Across, Each.Z + Part * Each.Up);
			};
			for (int32 k = 0; k < Bits; ++k)
			{
				Out.Emplace(Along(double(k) / Bits), Along(double(k + 1) / Bits));
			}
		}
		return Out;
	}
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
	// (it shines like wet paint: as it comes, what is molten is as dull as stone)
	Its->RoughMolten = 0.3f;
	Its->DarkMolten = 0.75f;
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

void ASomaLiquidLab::Column()
{
	// Three columns whose gravity points to their own axes: a straight one from post to post, one that comes up out of the floor and winds round a pipe, and a ring. Balls go through all three, and the straight one lets go at the last touch and runs in again.
	const auto Lays = [this](const TArray<FVector>& Through, float Radius, float Runs, bool bRing)
	{
		USomaLiquidColumnComponent* Is = NewObject<USomaLiquidColumnComponent>(Holds);
		Is->Preset = ESomaLiquidPreset::Custom;
		Is->Liquid = Of(ESomaLiquidPreset::Water);
		Is->Points = Through;
		Is->Radius = Radius;
		Is->Runs = Runs;
		Is->bRing = bRing;
		Is->RegisterComponent();
		return Is;
	};
	for (const double Side : { -1.0, 1.0 })
	{
		Put(SomaLiquidLab::Block, FVector(0.0, Side * 172.0, 70.0), FVector(24.0, 24.0, 140.0), SomaLiquidLab::Clay);
	}
	USomaLiquidColumnComponent* const Straight = Lays({ FVector(0.0, -162.0, 58.0), FVector(0.0, 162.0, 104.0) }, 2.4f, 90.f, false);
	const FVector Pipe(110.0, 78.0, 0.0);
	Put(SomaLiquidLab::Pipe, Pipe + FVector(0.0, 0.0, 95.0), FVector(18.0, 18.0, 190.0), SomaLiquidLab::Clay);
	TArray<FVector> Winds = { Pipe + FVector(-34.0, 0.0, -4.0) };
	for (int32 k = 0; k <= 20; ++k)
	{
		const double Turn = UE_DOUBLE_PI + 0.25 * UE_DOUBLE_PI * double(k);
		Winds.Add(Pipe + FVector(24.0 * FMath::Cos(Turn), 24.0 * FMath::Sin(Turn), 20.0 + 7.0 * double(k)));
	}
	Winds.Add(Pipe + FVector(-4.0, 0.0, 176.0));
	Lays(Winds, 2.8f, 120.f, false);
	TArray<FVector> Round;
	for (int32 k = 0; k < 8; ++k)
	{
		const double Turn = 0.25 * UE_DOUBLE_PI * double(k);
		Round.Add(FVector(105.0 + 14.0 * FMath::Sin(Turn), -82.0 + 44.0 * FMath::Cos(Turn), 112.0 + 42.0 * FMath::Sin(Turn)));
	}
	Lays(Round, 3.f, 110.f, true);
	// (thrown so that each meets the water: at that place, so long after it is let go)
	const auto Meets = [this](const FVector& From, const FVector& There, double In, double Size, const FLinearColor& Colour)
	{
		Throws(From, (There - From) / In + FVector(0.0, 0.0, 490.0 * In), Size, Colour);
	};
	At(0.5, [Meets] { Meets(FVector(-190.0, -70.0, 60.0), FVector(0.0, -58.0, 73.0), 0.36, 16.0, SomaLiquidLab::Coral); });
	At(1.6, [Meets] { Meets(FVector(-150.0, 130.0, 110.0), FVector(86.0, 88.0, 78.0), 0.5, 20.0, SomaLiquidLab::Sand); });
	At(2.4, [Meets] { Meets(FVector(-170.0, -140.0, 90.0), FVector(95.0, -113.0, 84.0), 0.55, 18.0, SomaLiquidLab::Coral); });
	At(3.8, [Straight] { Straight->bLetsGoWhenTouched = true; });
	At(3.9, [Meets] { Meets(FVector(-190.0, -20.0, 60.0), FVector(0.0, -10.0, 80.0), 0.36, 16.0, SomaLiquidLab::Coral); });
	At(5.7, [Straight] { Straight->bLetsGoWhenTouched = false; Straight->Fill(); });
	Seen(FVector(-430.0, -70.0, 125.0), FVector(20.0, 0.0, 82.0), 385.0);
	Lasts = 8.0;
}

void ASomaLiquidLab::Falls()
{
	// Columns whose gravity ends. Three thin ones, wound round each other in an arch from one foot to the other over a ball, fall from their first foot on (FallDownFrom), and a thick one between floor and beam falls all at once (FallDown). They break up
	// on the way, and splash where they come down.
	Dims(0.25f, 0.3f);
	const FVector Foot(0.0, -80.0, 0.0), Other(0.0, 82.0, 0.0);
	Put(SomaLiquidLab::Pipe, Foot + FVector(0.0, 0.0, 30.0), FVector(26.0, 26.0, 60.0), SomaLiquidLab::Clay);
	Put(SomaLiquidLab::Ball, FVector(0.0, 40.0, 26.0), FVector(52.0), SomaLiquidLab::Sand);
	Put(SomaLiquidLab::Block, FVector(40.0, 135.0, 222.0), FVector(30.0, 60.0, 14.0), SomaLiquidLab::Clay);
	const auto Lays = [this](const TArray<FVector>& Through, float Thick, float ThinAtEnd)
	{
		USomaLiquidColumnComponent* const Is = NewObject<USomaLiquidColumnComponent>(Holds);
		Is->Preset = ESomaLiquidPreset::Custom;
		Is->Liquid = Of(ESomaLiquidPreset::Oil);
		Is->Glow = FLinearColor(0.05f, 0.01f, 0.11f);
		Is->GlowDeep = 8.f;
		Is->Points = Through;
		Is->Radius = Thick;
		for (int32 k = 0; k < Through.Num(); ++k)
		{
			Is->Radii.Add(FMath::Lerp(Thick, ThinAtEnd, float(k) / float(Through.Num() - 1)));
		}
		Is->Runs = 60.f;
		Is->DropSize = 2.f;
		Is->Falls = 0.7f;
		Is->RegisterComponent();
		ToFall.Add(Is);
	};
	ToFall.Reset();
	for (int32 Strand = 0; Strand < 3; ++Strand)
	{
		TArray<FVector> Through;
		constexpr int32 Bits = 44;
		for (int32 k = 0; k <= Bits; ++k)
		{
			const double Part = double(k) / double(Bits), Turn = UE_DOUBLE_TWO_PI * (double(Strand) / 3.0 + 3.0 * Part);
			const FVector Middle(0.0, FMath::Lerp(Foot.Y, Other.Y, Part), 58.0 * (1.0 - Part) + 4.0 * 150.0 * Part * (1.0 - Part) - 3.0 * Part);
			Through.Add(Middle + FVector(FMath::Cos(Turn), 0.7 * FMath::Sin(Turn), 0.7 * FMath::Sin(Turn)) * 3.6);
		}
		Lays(Through, 2.4f, 1.3f);
	}
	Lays({ FVector(40.0, 135.0, -3.0), FVector(44.0, 131.0, 70.0), FVector(37.0, 138.0, 145.0), FVector(40.0, 135.0, 219.0) }, 3.4f, 3.4f);
	At(0.5, [this, Foot]
	{
		for (int32 n = 0; n < ToFall.Num(); ++n)
		{
			n < 3 ? ToFall[n]->FallDownFrom(Foot + FVector(0.0, 0.0, 58.0), 900.f) : ToFall[n]->FallDown();
		}
	});
	Seen(FVector(-470.0, -60.0, 120.0), FVector(0.0, 20.0, 104.0), 370.0);
	Lasts = 2.5;
}

void ASomaLiquidLab::Tube()
{
	// Columns whose paths move. A thick tube of water hangs from a beam with its lower end in the open and swings through three skittles: its axis is a pendulum of six masses that is worked out here, and the water is pulled after it.
	// A ring turns beside it, for its component does.
	const FVector Top(0.0, -10.0, 212.0);
	constexpr int32 Links = 6;
	constexpr double Link = 29.0;
	Put(SomaLiquidLab::Block, Top + FVector(0.0, 0.0, 10.0), FVector(26.0, 90.0, 20.0), SomaLiquidLab::Clay);
	struct FPendulum
	{
		TArray<FVector> At, Goes;
		bool bHeld = true;
	};
	const TSharedRef<FPendulum> Axis = MakeShared<FPendulum>();
	const double Raised = FMath::DegreesToRadians(62.0);
	for (int32 k = 0; k <= Links; ++k)
	{
		Axis->At.Add(Top + FVector(0.0, -FMath::Sin(Raised), -FMath::Cos(Raised)) * (Link * double(k)));
		Axis->Goes.Add(FVector::ZeroVector);
	}
	USomaLiquidColumnComponent* const Hangs = NewObject<USomaLiquidColumnComponent>(Holds);
	Hangs->Preset = ESomaLiquidPreset::Custom;
	Hangs->Liquid = Of(ESomaLiquidPreset::Water);
	Hangs->Radius = 8.f;
	Hangs->bOpenEnd = true;
	Hangs->Pulls = 1500.f;
	Hangs->Runs = 30.f;
	Hangs->FlaresOver = 14.f;
	Hangs->DropSize = 1.6f;
	Hangs->Splashes = 0.8f;
	Hangs->SetPoints(Axis->At, true);
	Hangs->RegisterComponent();

	USomaLiquidColumnComponent* const Ring = NewObject<USomaLiquidColumnComponent>(Holds);
	Ring->Preset = ESomaLiquidPreset::Custom;
	Ring->Liquid = Of(ESomaLiquidPreset::Water);
	Ring->Points.Reset();
	for (int32 k = 0; k < 8; ++k)
	{
		const double Turn = 0.25 * UE_DOUBLE_PI * double(k);
		Ring->Points.Add(FVector(0.0, 38.0 * FMath::Cos(Turn), 38.0 * FMath::Sin(Turn)));
	}
	Ring->Radius = 3.f;
	Ring->bRing = true;
	Ring->SetWorldLocation(FVector(140.0, -150.0, 120.0));
	Ring->RegisterComponent();

	for (int32 k = 0; k < 3; ++k)
	{
		UStaticMeshComponent* const Skittle = Put(SomaLiquidLab::Pipe, FVector(0.0, -8.0 + 26.0 * double(k), 34.0 + 6.0 * double(k)), FVector(15.0, 15.0, 68.0 + 12.0 * double(k)), k == 1 ? SomaLiquidLab::Sand : SomaLiquidLab::Coral);
		Skittle->SetSimulatePhysics(true);
	}
	At(0.4, [Axis] { Axis->bHeld = false; });
	Always = [Axis, Hangs, Ring, Top](double Dt)
	{
		Ring->AddWorldRotation(FRotator(0.0, 100.0 * Dt, 0.0));
		if (Axis->bHeld)
		{
			return;
		}
		constexpr int32 Steps = 8;
		const double Each = Dt / double(Steps);
		for (int32 n = 0; n < Steps; ++n)
		{
			const TArray<FVector> Was = Axis->At;
			for (int32 k = 1; k <= Links; ++k)
			{
				Axis->Goes[k].Z -= 980.0 * Each;
				Axis->At[k] += Axis->Goes[k] * Each;
			}
			for (int32 Round = 0; Round < 12; ++Round)
			{
				for (int32 k = 1; k <= Links; ++k)
				{
					const FVector Along = Axis->At[k] - Axis->At[k - 1];
					const FVector Off = Along * (1.0 - Link / FMath::Max(Along.Size(), 1.0));
					Axis->At[k] -= k == 1 ? Off : Off * 0.5;
					Axis->At[k - 1] += k == 1 ? FVector::ZeroVector : Off * 0.5;
				}
			}
			for (int32 k = 1; k <= Links; ++k)
			{
				Axis->Goes[k] = (Axis->At[k] - Was[k]) / Each * (1.0 - 0.15 * Each);
			}
		}
		Hangs->SetPoints(Axis->At, true);
	};
	Seen(FVector(-430.0, 60.0, 120.0), FVector(0.0, -10.0, 108.0), 400.0);
	Lasts = 6.0;
}

void ASomaLiquidLab::Pillar()
{
	// A wide column of water that stands in the open and is lit by itself, with air bubbles that rise in it and drive its flow. A ball goes right through. For a second one, which flies past, the water stretches out, spreads over the ball and draws it in, and there it floats:
	// the component moves nobody, so the forces on the ball are this scene's own.
	Dims(0.1f, 0.12f);
	const FVector Foot(30.0, 0.0, 12.0);
	Put(SomaLiquidLab::Pipe, Foot - FVector(0.0, 0.0, 6.0), FVector(132.0, 132.0, 12.0), SomaLiquidLab::Clay);
	USomaLiquidPillarComponent* const Stands = NewObject<USomaLiquidPillarComponent>(Holds);
	Stands->Preset = ESomaLiquidPreset::Custom;
	Stands->Liquid = Of(ESomaLiquidPreset::Water);
	Stands->Radius = 42.f;
	Stands->Height = 205.f;
	Stands->RoundedTop = 32.f;
	Stands->Glow = FLinearColor(0.005f, 0.036f, 0.054f);
	Stands->GlowDeep = 130.f;
	Stands->GlowAtFoot = 14.f;
	Stands->GlowAtTop = 11.f;
	Stands->GlowEndsOver = 32.f;
	Stands->Shines = 2.4f;
	Stands->Ripples = 1.2f;
	Stands->Swells = 1.6f;
	Stands->SetWorldLocation(Foot);
	Stands->RegisterComponent();
	const TSharedRef<TWeakObjectPtr<UStaticMeshComponent>> Second = MakeShared<TWeakObjectPtr<UStaticMeshComponent>>();
	At(0.6, [this, Foot]
	{
		const FVector From(-230.0, -60.0, 100.0), There = Foot + FVector(0.0, 6.0, 118.0);
		Throws(From, (There - From) / 0.45 + FVector(0.0, 0.0, 490.0 * 0.45), 24.0, SomaLiquidLab::Coral);
	});
	At(2.6, [this, Second] { *Second = Throws(FVector(-62.0, -300.0, 95.0), FVector(0.0, 390.0, 330.0), 26.0, SomaLiquidLab::Sand); });
	Always = [Stands, Second, Foot, bHas = false](double Dt) mutable
	{
		UStaticMeshComponent* const Ball = Second->Get();
		if (!Ball)
		{
			return;
		}
		const FVector P = Ball->GetComponentLocation(), Goes = Ball->GetPhysicsLinearVelocity(), Off(P.X - Foot.X, P.Y - Foot.Y, 0.0);
		if (!bHas && Off.Size() < 150.0)
		{
			// (to where the ball will be when the water is there)
			Stands->ReachFor(P + Goes * 0.12, 24.f, 13.f);
			FVector Out;
			if (Stands->GetDistance(P, Out) < 14.f)
			{
				bHas = true;
				Stands->Engulf(Ball->GetOwner(), P - Off.GetSafeNormal() * 13.0, 400.f);
			}
		}
		if (bHas)
		{
			const FVector Want = -Off.GetClampedToMaxSize(20.0) * 10.0 + FVector(0.0, 0.0, 1.5 * (Foot.Z + 118.0 + 8.0 * FMath::Sin(1.7 * Stands->GetWorld()->GetTimeSeconds()) - P.Z));
			Ball->AddForce(FVector(0.0, 0.0, 980.0) + (Want - Goes) * 9.0, NAME_None, true);
			if (Stands->GetShareInside(Ball->GetOwner()) > 0.95f)
			{
				Stands->EndReach();
				Stands->LetOff(Ball->GetOwner());
			}
		}
	};
	Seen(FVector(-430.0, -90.0, 130.0), FVector(10.0, 0.0, 112.0), 400.0);
	Lasts = 7.0;
}

void ASomaLiquidLab::Streams()
{
	// For measuring: as many thin columns as asked for (-LiquidLabMany=<n>, 6 if it isn't), each 4 m long, one behind the other. They stand undisturbed for the first two seconds, and then a ball goes through each of them. With soma.ColumnTrace=1 the log says what
	// each one costs.
	int32 Many = 6;
	FParse::Value(FCommandLine::Get(), TEXT("LiquidLabMany="), Many);
	Many = FMath::Clamp(Many, 0, 40);
	for (const double Side : { -1.0, 1.0 })
	{
		Put(SomaLiquidLab::Block, FVector(150.0, Side * 210.0, 70.0), FVector(340.0, 20.0, 140.0), SomaLiquidLab::Clay);
	}
	for (int32 k = 0; k < Many; ++k)
	{
		const double Ahead = 300.0 * (double(k) + 0.5) / double(Many), High = 24.0 + 92.0 * FMath::Frac(0.618 * double(k));
		USomaLiquidColumnComponent* const Is = NewObject<USomaLiquidColumnComponent>(Holds);
		Is->Preset = ESomaLiquidPreset::Custom;
		Is->Liquid = Of(ESomaLiquidPreset::Water);
		Is->Points = { FVector(Ahead, -202.0, High), FVector(Ahead, 202.0, High) };
		Is->Radius = 2.6f;
		Is->DropSize = 1.6f;
		Is->RegisterComponent();
		At(2.0 + 0.05 * double(k), [this, Ahead, High, k]
		{
			const FVector There(Ahead, -120.0 + 240.0 * FMath::Frac(0.382 * double(k)), High);
			const FVector From = There + FVector(-60.0, 0.0, 50.0);
			Throws(From, (There - From) / 0.2 + FVector(0.0, 0.0, 98.0), 16.0, k % 2 == 0 ? SomaLiquidLab::Coral : SomaLiquidLab::Sand);
		});
	}
	Seen(FVector(-330.0, -40.0, 150.0), FVector(120.0, 0.0, 66.0), 430.0);
	Lasts = 5.0;
}

void ASomaLiquidLab::Coat()
{
	// A character with the mesh of Unreal's own mannequin is dipped into a basin of glue up to the chest and lifted out again. The pool wets the character, as it does any pawn that is in it, and the glue stays on the mesh with a thickness and runs down it
	// (FSomaLiquidLook::CoatThick). No particle takes part in that. The coat is laid out over the mesh in the seconds before the first picture, since the pool tells USomaFluidComponent of its liquid in its first frame.
	USomaFluidComponent::Of(this);
	constexpr double Level = 122.0, Over = Level + 24.0, Dip = 136.0, Half = 92.0;
	Basin(ESomaLiquidPreset::Glue, FVector2D(64.0, 64.0), Level, 118.0);
	const FString From = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/");
	USkeletalMesh* const Mesh = LoadObject<USkeletalMesh>(nullptr, *(From + TEXT("TutorialTPP.TutorialTPP")));
	FActorSpawnParameters How;
	How.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACharacter* const Body = GetWorld()->SpawnActor<ACharacter>(FVector(0.0, 0.0, Over + Half), FRotator(0.0, 180.0, 0.0), How);
	if (!Mesh || !Body)
	{
		UE_LOG(LogSomaLiquidLab, Error, TEXT("this Unreal has no mannequin to put into the glue (TutorialTPP)"));
		return;
	}
	Body->GetCapsuleComponent()->SetCapsuleSize(34.f, float(Half));
	USkeletalMeshComponent* const Skin = Body->GetMesh();
	Skin->SetSkeletalMesh(Mesh);
	Skin->SetRelativeLocationAndRotation(FVector(0.0, 0.0, -Half), FRotator(0.0, -90.0, 0.0));
	if (UAnimationAsset* const Idle = LoadObject<UAnimationAsset>(nullptr, *(From + TEXT("Tutorial_Idle.Tutorial_Idle"))))
	{
		Skin->PlayAnimation(Idle, true);
	}
	// (nobody controls the character, so its movement component leaves it where this puts it)
	Always = [this, Body](double)
	{
		Body->SetActorLocation(FVector(0.0, 0.0, Over + Half - Dip * (FMath::SmoothStep(0.1, 1.5, Now) - FMath::SmoothStep(1.9, 3.7, Now))));
	};
	Seen(FVector(-560.0, -170.0, 262.0), FVector(0.0, 0.0, 226.0), 196.0);
	Before = 4.0;
	Lasts = 8.0;
}

void ASomaLiquidLab::Title()
{
	// "soma-liquid" in letters of honey, all of it one particle simulation. A pull along the strokes of each letter (FSomaFluidPull) holds the letter's liquid in shape. The letters fall into a basin of the same liquid, go under, come up and
	// float. Then the pulls fade, and the letters run down into the basin. The scene repeats, and a film of it runs round.
	using namespace SomaLiquidLab;
	USomaFluidComponent* Loose = USomaFluidComponent::Of(this);
	if (!Loose)
	{
		return;
	}
	// One letter begins to fall every After seconds, and all of them again every Loop seconds. Each floats until Stands, and its pull is gone Melts later.
	constexpr double Loop = 7.2, After = 0.06, Stands = 3.2, Melts = 2.0;
	// The basin (cm), the height of the deck round it and of its edge, and the height that the letters fall from.
	constexpr double HalfWide = 206.0, Front = 62.0, Back = 20.0, Bottom = 4.0, Level = 28.0, Deck = 31.0, Edge = 32.2, Wall = 5.0, Top = 155.0;
	// Viscosities (cm2/s): the basin while the letters fall, and once they have melted; a letter, and a letter that melts.
	constexpr double Thin = 3.0, Calm = 60.0, Firm = 40.0, Melting = 100.0;

	// (170,000 particles and 120 steps a second for a film, 62,000 and the usual rate to look at it live)
	const double Grain = Folder.IsEmpty() ? 2.4 : 1.7;
	if (IConsoleVariable* Steps = IConsoleManager::Get().FindConsoleVariable(TEXT("soma.FluidStepRate")); Steps && Steps->GetFloat() <= 0.f && !Folder.IsEmpty())
	{
		Steps->Set(120.f);
	}
	Fine(float(Grain), 200000);
	Loose->bRestsSeen = Loose->bRestsUnseen = false;
	Loose->bPushes = false;
	Loose->bDrawnAsOne = true;
	Loose->AddBasin(FVector::ZeroVector, FVector(1000.0));

	// The basin is let into a dark deck that rises behind it. What splashes onto the deck falls through it, and is taken out below.
	const FLinearColor Night(0.02f, 0.032f, 0.048f);
	const auto Box = [this](const FVector& Least, const FVector& Most, const FLinearColor& Colour) { return Put(Block, 0.5 * (Least + Most), Most - Least, Colour); };
	Box(FVector(-Front, -HalfWide, 0.0), FVector(Back, HalfWide, Bottom), Plaster);
	Box(FVector(-Front - Wall, -HalfWide - Wall, 0.0), FVector(-Front, HalfWide + Wall, Edge), Night);
	Box(FVector(Back, -HalfWide - Wall, 0.0), FVector(Back + Wall, HalfWide + Wall, Edge), Night);
	Box(FVector(-Front, -HalfWide - Wall, 0.0), FVector(Back, -HalfWide, Edge), Night);
	Box(FVector(-Front, HalfWide, 0.0), FVector(Back, HalfWide + Wall, Edge), Night);
	Box(FVector(-600.0, -900.0, 20.0), FVector(-Front - Wall, 900.0, Deck), Night)->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	UStaticMeshComponent* Behind = Box(FVector(-200.0, -900.0, -10.0), FVector(200.0, 900.0, 0.0), Night);
	Behind->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	const FRotator Rises(12.0, 0.0, 0.0);
	Behind->SetWorldLocationAndRotation(FVector(Back + Wall, 0.0, Deck) + Rises.RotateVector(FVector(200.0, 0.0, -5.0)), Rises);
	// (the calm basin mirrors a dark part of the sky)
	for (TActorIterator<ASkyLight> It(GetWorld()); It; ++It)
	{
		CastChecked<USkyLightComponent>(It->GetLightComponent())->SetSourceCubemapAngle(120.f);
	}

	// The honey of the presets, thinner by far, and with a softer gloss that shows along a stroke.
	FSomaLiquid Liquid = Of(ESomaLiquidPreset::Honey);
	Liquid.Behaviour = USomaLiquids::Preset(ESomaLiquidPreset::Pearl).Behaviour;
	Liquid.Behaviour.Viscosity = float(Thin);
	Liquid.Behaviour.Coheres = 1.f;
	Liquid.Look.Roughness = 0.12f;
	const int32 Pool = Loose->AddLiquidOf(Liquid);

	// Places in a box for one particle per cube of the particle size, in staggered rows.
	const auto Fills = [Grain](const FBox& In, TFunctionRef<bool(const FVector&)> Is)
	{
		TArray<FVector> Out;
		const double Along = Grain * 1.0746, Up = Grain * Grain / Along;
		const int32 Deep = FMath::Max(FMath::RoundToInt32((In.Max.X - In.Min.X) / Grain), 1);
		int32 Row = 0;
		for (double Z = In.Min.Z + 0.5 * Up; Z < In.Max.Z; Z += Up, ++Row)
		{
			for (double Y = In.Min.Y + (Row % 2 ? 0.75 : 0.25) * Along; Y < In.Max.Y; Y += Along)
			{
				for (int32 n = 0; n < Deep; ++n)
				{
					if (const FVector Place(FMath::Lerp(In.Min.X, In.Max.X, (n + 0.5) / Deep), Y, Z); Is(Place))
					{
						Out.Add(Place);
					}
				}
			}
		}
		return Out;
	};
	const int32 Filled = Loose->PourAt(Pool, Fills(FBox(FVector(-Front, -HalfWide, Bottom), FVector(Back, HalfWide, Level)), [](const FVector&) { return true; }));

	struct FFalling
	{
		/** Its pull with the rods where they are when the base line is at a height of 0, and the places of its particles then. */
		FSomaFluidPull Rods;
		TArray<FVector> Places;
		/** The mean height of its liquid over the base line, the height of the surface there when it floats, and the share of the letter below that. */
		double Centre = 0.0, Water = 0.0, Sunk = 0.0;
		/** The number of its liquid and of its pull (INDEX_NONE: not there, or melted), and how long it has been there. */
		int32 Number = INDEX_NONE, Pull = INDEX_NONE, Grains = 0;
		double Since = 0.0;
		/** The height of its base line, the speed of that, and the speed of its liquid before the last steps. */
		double High = 0.0, Goes = 0.0, Went = 0.0;
	};
	struct FAll
	{
		TArray<FFalling> Letters;
		int32 Fallen = 0, There = 0, Low = 0;
	};
	TSharedRef<FAll> All = MakeShared<FAll>();
	double Left = 0.5 * Gap;
	for (const FLetter& Each : Name())
	{
		Left -= 0.5 * (Each.Width + Gap);
	}
	for (const FLetter& Letter : Name())
	{
		FFalling& Its = All->Letters.AddDefaulted_GetRef();
		Its.Rods.SetOnNone();
		double Lowest = 0.0;
		for (const TPair<FVector2D, FVector2D>& Line : Lines(Letter))
		{
			FSomaFluidPull::FRod& Rod = Its.Rods.Rods.AddDefaulted_GetRef();
			Rod.A = FVector3f(0.f, float(Left + Line.Key.X), float(Line.Key.Y));
			Rod.B = FVector3f(0.f, float(Left + Line.Value.X), float(Line.Value.Y));
			Rod.WideA = Rod.WideB = float(Stroke);
			Lowest = FMath::Min3(Lowest, Line.Key.Y - Stroke, Line.Value.Y - Stroke);
		}
		Its.Places = Fills(FBox(FVector(-Stroke, Left - 1.0, Lowest), FVector(Stroke, Left + Letter.Width + 1.0, 50.0)), [&Its, Grain](const FVector& Place)
		{
			return Its.Rods.Rods.ContainsByPredicate([&Place, Grain](const FSomaFluidPull::FRod& Rod) { return FMath::PointDistToSegment(Place, FVector(Rod.A), FVector(Rod.B)) < Stroke - 0.2 * Grain; });
		});
		Its.Water = Letter.Water;
		for (const FVector& Place : Its.Places)
		{
			Its.Centre += Place.Z / Its.Places.Num();
			Its.Sunk += Place.Z < Its.Water ? 1.0 / Its.Places.Num() : 0.0;
		}
		Left += Letter.Width + Gap;
	}

	Loose->OnBeforeSteps.AddWeakLambda(this, [Loose, All](float Dt)
	{
		for (FFalling& Each : All->Letters)
		{
			if (Each.Pull == INDEX_NONE || Dt <= 0.f)
			{
				continue;
			}
			const double Melted = FMath::Clamp((Each.Since - Stands) / Melts, 0.0, 1.0);
			// (1 in the liquid, 0 in the air above it)
			const double Under = FMath::Clamp((Level - Each.Water + 8.0 - Each.High) / 6.0, 0.0, 1.0);
			// The pull goes where the letter's liquid goes: from where the last steps have left the middle of that, at its speed and with the acceleration of the last frame. So it is the simulation that stops the letter in the basin, lifts it and
			// lets it bob. A drag of 5 per second brings it to rest. While it melts the pull stays where it is.
			FVector Middle = FVector::ZeroVector, Going = FVector::ZeroVector;
			if (Melted > 0.0)
			{
				Each.Goes *= FMath::Exp(-10.0 * Dt);
			}
			else if (Loose->GetPulled(Each.Pull, &Middle, &Going) > 0.f)
			{
				Each.Goes = (Going.Z + 0.5 * (Going.Z - Each.Went)) * (1.0 - 5.0 * Under * Dt);
				Each.Went = Going.Z;
				Each.High = Middle.Z - Each.Centre;
			}
			else
			{
				Each.Goes = 0.5 * Loose->Gravity.Z * Dt;
			}
			Each.High += Each.Goes * Dt;
			// It floats since the pull carries as much of its weight as there is of it above the surface. It melts from the top: first the pull carries less and less of the weight, and then it holds the liquid less and less.
			const double Holds = FMath::Exp(-4.5 * FMath::Clamp((Melted - 0.45) / 0.9, 0.0, 1.0)) * (1.0 - FMath::SmoothStep(0.78, 1.0, Melted));
			FSomaFluidPull Now = Each.Rods;
			Now.Worth = float(1500.0 * Stroke * Stroke * Holds);
			Now.Drag = float(12.0 * Holds);
			Now.Carries = float((1.0 - Each.Sunk) * Under * FMath::Max(1.0 - Melted / 0.75, 0.0));
			for (FSomaFluidPull::FRod& Rod : Now.Rods)
			{
				Rod.A.Z += float(Each.High);
				Rod.B.Z += float(Each.High);
				Rod.GoesA = Rod.GoesB = FVector3f(0.f, 0.f, float(Each.Goes));
			}
			Loose->SetPull(Each.Pull, Now);
		}
	});
	Always = [=, this](double Dt)
	{
		TArray<FFalling>& Letters = All->Letters;
		for (int32 Time = All->Fallen / Letters.Num(), n = All->Fallen % Letters.Num(); Now >= (Time - 1) * Loop + n * After; Time = All->Fallen / Letters.Num(), n = All->Fallen % Letters.Num())
		{
			FFalling& Each = Letters[n];
			FSomaLiquid Own = Liquid;
			Own.Behaviour.Viscosity = float(Firm);
			Each.Number = Loose->AddApart(Pool, Own);
			TArray<FVector> Places = Each.Places;
			for (FVector& Place : Places)
			{
				Place.Z += Top;
			}
			Each.Grains = Loose->PourAt(Each.Number, Places);
			Each.Rods.SetOnNone();
			Each.Rods.SetOn(Each.Number);
			Each.Pull = Loose->AddPull(Each.Rods);
			Each.High = Top;
			Each.Since = Each.Goes = Each.Went = 0.0;
			++All->Fallen;
		}

		// The liquid in the basin gets thicker while the last letter melts, so that it is calm when the first one falls again.
		const double Last = Letters.Last().Since;
		FSomaLiquid Own = Liquid;
		Own.Behaviour.Viscosity = float(FMath::Lerp(Thin, Calm, Letters[0].Since < Stands ? 0.0 : FMath::SmoothStep(Stands + 1.0, Stands + 2.6, Last)));
		Loose->SetLiquid(Pool, Own);
		const double Thick = Own.Behaviour.Viscosity;
		int32 Held = 0;
		for (FFalling& Each : Letters)
		{
			Each.Since += Dt;
			if (Each.Pull != INDEX_NONE && Each.Since > Stands + Melts)
			{
				Loose->RemovePull(Each.Pull);
				Loose->RemoveApart(Each.Number);
				Each.Pull = Each.Number = INDEX_NONE;
			}
			else if (Each.Pull != INDEX_NONE && Each.Since > Stands)
			{
				Own.Behaviour.Viscosity = float(FMath::Lerp(Melting, Thick, FMath::SmoothStep(0.8, 1.0, (Each.Since - Stands) / Melts)));
				Loose->SetLiquid(Each.Number, Own);
			}
			Held += Each.Pull != INDEX_NONE ? Each.Grains : 0;
		}

		// The letters bring more liquid each time. The floor of the basin lets out what there is too much, evenly, within about half a second. What lies on the edge goes too once the letters melt, and at once what has fallen through the deck.
		const double Chance = All->Low > 0 ? FMath::Max(All->There - Held - Filled, 0) * Dt / (0.5 * All->Low) : 0.0;
		const bool bClears = Last > Stands;
		int32 There = 0, Low = 0;
		Loose->TakeWhere([&](int32, const FVector& Place, const FVector&, bool)
		{
			const bool bOut = Place.X < -Front - Wall || Place.X > Back + Wall || FMath::Abs(Place.Y) > HalfWide + Wall;
			const bool bLow = !bOut && Place.Z < Bottom + 0.4 * (Level - Bottom);
			const bool bOnEdge = !bOut && (Place.X < -Front || Place.X > Back) && Place.Z > Level + 2.0 && Place.Z < Edge + 2.0;
			const bool bGoes = bOut ? Place.Z < 20.0 : (bLow && FMath::FRand() < Chance) || (bOnEdge && bClears && FMath::FRand() < 2.5 * Dt);
			There += bGoes ? 0 : 1;
			Low += bLow ? 1 : 0;
			return bGoes;
		});
		All->There = There;
		All->Low = Low;
	};
	int32 InLetters = 0;
	for (const FFalling& Each : All->Letters)
	{
		InLetters += Each.Places.Num();
	}
	for (const double Time : { 0.0, Loop })
	{
		At(Time, [All, Filled, InLetters] { UE_LOG(LogSomaLiquidLab, Display, TEXT("title: %d particles in the basin, %d at first, %d in the letters"), All->There, Filled, InLetters); });
	}

	const FVector Middle(0.0, 0.0, 72.2);
	Seen(Middle + 900.0 * FVector(-0.961, 0.0, 0.276), Middle, 382.0);
	// (the letters fall once unseen, so that a film begins as it ends)
	Before = Loop + 0.5;
	Lasts = Loop;
	Joins = 0.2;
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

UStaticMeshComponent* ASomaLiquidLab::Throws(const FVector& From, const FVector& Going, double Size, const FLinearColor& Colour)
{
	UStaticMeshComponent* Its = Put(SomaLiquidLab::Ball, From, FVector(Size), Colour);
	Its->SetCollisionProfileName(TEXT("PhysicsActor"));
	Its->SetSimulatePhysics(true);
	Its->SetPhysicsLinearVelocity(Going);
	return Its;
}

void ASomaLiquidLab::Dims(float Sunlight, float Skylight)
{
	Sun->GetLightComponent()->SetIntensity(5.f * Sunlight);
	Sky->GetLightComponent()->SetIntensity(Skylight);
}

void ASomaLiquidLab::Seen(const FVector& From, const FVector& Middle, double Wide)
{
	const double Off = FVector::Dist(From, Middle);
	ACameraActor* Eye = GetWorld()->SpawnActor<ACameraActor>(From, (Middle - From).Rotation());
	UCameraComponent* Its = Eye->GetCameraComponent();
	Its->SetConstraintAspectRatio(false);
	Its->SetFieldOfView(float(FMath::RadiansToDegrees(2.0 * FMath::Atan(0.5 * Wide / Off))));
	// (whatever the shape of the picture)
	Its->bOverrideAspectRatioAxisConstraint = true;
	Its->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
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
	Sky = World->SpawnActorDeferred<ASkyLight>(ASkyLight::StaticClass(), FTransform::Identity);
	if (Sky)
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
	All.Reset();
	FParse::Value(Told, TEXT("LiquidLabStills="), All, false);
	All.ParseIntoArray(Each, TEXT(","));
	for (const FString& One : Each)
	{
		Stills.Add(FCString::Atod(*One));
	}
	Stills.Sort();
	GAreScreenMessagesEnabled = false;

	Super::StartPlay();
	Room();
	const TPair<const TCHAR*, void (ASomaLiquidLab::*)()> Scenes[] = {
		{ TEXT("honey"), &ASomaLiquidLab::Honey }, { TEXT("kinds"), &ASomaLiquidLab::Kinds }, { TEXT("splash"), &ASomaLiquidLab::Splash },
		{ TEXT("ice"), &ASomaLiquidLab::Ice }, { TEXT("melt"), &ASomaLiquidLab::Melt }, { TEXT("upright"), &ASomaLiquidLab::Upright }, { TEXT("title"), &ASomaLiquidLab::Title },
		{ TEXT("column"), &ASomaLiquidLab::Column }, { TEXT("falls"), &ASomaLiquidLab::Falls }, { TEXT("tube"), &ASomaLiquidLab::Tube }, { TEXT("pillar"), &ASomaLiquidLab::Pillar }, { TEXT("streams"), &ASomaLiquidLab::Streams },
		{ TEXT("coat"), &ASomaLiquidLab::Coat } };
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
	if (Stills.Num() > 0)
	{
		Lasts = Stills.Last() + 1.0 / SomaLiquidLab::Rate;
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
		const bool bStill = Stills.IsValidIndex(Pictures) && Now > Stills[Pictures] - 0.5 * Dt;
		const bool bKept = Stills.Num() > 0 ? bStill : Now > -0.5 * Dt && Now < Lasts + (Joins > 0.0 ? Joins - 0.5 * Dt : 0.0) && Frame % 2 == 0;
		GEngine->GameViewport->bDisableWorldRendering = !bKept && !(Now < 0.0 && Frame % 10 == 0);
		if (bKept)
		{
			FScreenshotRequest::RequestScreenshot(TEXT("SomaLiquidLab"), false, false);
		}
		Unready += Now >= 0.0 && FAssetCompilingManager::Get().GetNumRemainingAssets() > 0 ? 1 : 0;
		if (Now > Lasts + Joins + 0.2)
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
	// What comes after the end of a film that runs round goes over into its first pictures.
	const int32 Round = FMath::RoundToInt32(0.5 * Lasts * SomaLiquidLab::Rate), Joined = FMath::RoundToInt32(0.5 * Joins * SomaLiquidLab::Rate), Again = Joined > 0 ? Pictures - Round : INDEX_NONE;
	if (Pictures < Joined)
	{
		First.Add(Small);
	}
	else if (First.IsValidIndex(Again))
	{
		for (int32 n = 0; n < Small.Num(); ++n)
		{
			Small[n] = FMath::Lerp(FLinearColor(Small[n]), FLinearColor(First[Again][n]), float(Again + 1) / float(Joined + 1)).ToFColorSRGB();
		}
	}
	const FString File = Folder / FString::Printf(TEXT("%04d.png"), Again >= 0 ? Again : Pictures);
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
