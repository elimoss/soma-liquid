#include "SomaLiquidStage.h"

#include "AssetCompilingManager.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

DEFINE_LOG_CATEGORY(LogSomaLiquidTest);

FSomaLiquidStage::FSomaLiquidStage(const TCHAR* Name) : Cube(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")))
{
	UWorld::InitializationValues IVS;
	IVS.CreatePhysicsScene(true).ShouldSimulatePhysics(true).EnableTraceCollision(true).CreateNavigation(false).CreateAISystem(false).AllowAudioPlayback(false).RequiresHitProxies(false);
	World = UWorld::CreateWorld(EWorldType::Game, false, Name, nullptr, true, ERHIFeatureLevel::Num, &IVS);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	// (without a game mode nobody says that play has begun, and no actor or component would begin it)
	World->GetWorldSettings()->NotifyBeginPlay();
}

FSomaLiquidStage::~FSomaLiquidStage()
{
	World->EndPlay(EEndPlayReason::Quit);
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
}

void FSomaLiquidStage::SetTo(const TCHAR* Name, const TCHAR* Value)
{
	if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
	{
		Variable->Set(Value);
	}
	else
	{
		UE_LOG(LogSomaLiquidTest, Error, TEXT("there is no console variable %s"), Name);
	}
}

void FSomaLiquidStage::Sets(const FString& Params)
{
	// (some of what the tests look at is how it is drawn, and there is no renderer as a rule)
	SetTo(TEXT("soma.FluidSkinUnseen"), TEXT("1"));
	FString Told;
	FParse::Value(*Params, TEXT("Set="), Told, false);
	TArray<FString> Each;
	Told.ParseIntoArray(Each, TEXT(","));
	for (const FString& One : Each)
	{
		FString Name, Value;
		if (One.Split(TEXT("="), &Name, &Value))
		{
			SetTo(*Name, *Value);
		}
	}
}

void FSomaLiquidStage::Go(double Seconds, double FramesASecond)
{
	// (a mesh that this Unreal has not prepared before is not solid until it has: the first time in a project all of it would fall through the floor)
	FAssetCompilingManager::Get().FinishAllCompilation();
	const float Dt = float(1.0 / FramesASecond);
	for (int32 i = FMath::RoundToInt32(Seconds / double(Dt)); i > 0; --i)
	{
		++GFrameCounter;
		World->Tick(LEVELTICK_All, Dt);
		World->SendAllEndOfFrameUpdates();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		if (IsAllowCommandletRendering())
		{
			// (a frame for the renderer too, as CommandletHelpers::TickEngine has it: or it never lets go of what it keeps for one)
			ENQUEUE_RENDER_COMMAND(SomaLiquidStageFrame)([](FRHICommandListImmediate& Commands)
			{
				++GFrameNumberRenderThread;
				FCoreDelegates::OnBeginFrameRT.Broadcast();
				FCoreDelegates::OnEndFrameRT.Broadcast();
				Commands.EndFrame();
			});
			FlushRenderingCommands();
		}
	}
}

AStaticMeshActor* FSomaLiquidStage::Block(const FVector& At, const FVector& Size, bool bSolid)
{
	FActorSpawnParameters How;
	How.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AStaticMeshActor* Is = World->SpawnActor<AStaticMeshActor>(At, FRotator::ZeroRotator, How);
	UStaticMeshComponent* Its = Is->GetStaticMeshComponent();
	Its->SetMobility(EComponentMobility::Movable);
	Its->SetStaticMesh(Cube);
	Its->SetWorldScale3D(Size / 100.0);
	Its->SetCollisionProfileName(bSolid ? TEXT("BlockAll") : TEXT("NoCollision"));
	return Is;
}

void FSomaLiquidStage::Finds(bool bRight, const FString& What)
{
	(bRight ? Right : Wrong) += 1;
	if (bRight)
	{
		UE_LOG(LogSomaLiquidTest, Display, TEXT("right: %s"), *What);
	}
	else
	{
		UE_LOG(LogSomaLiquidTest, Warning, TEXT("WRONG: %s"), *What);
	}
}

int32 FSomaLiquidStage::Ends(const TCHAR* Test) const
{
	UE_LOG(LogSomaLiquidTest, Display, TEXT("%s: %d of %d right"), Test, Right, Right + Wrong);
	return Wrong > 0 ? 1 : 0;
}
