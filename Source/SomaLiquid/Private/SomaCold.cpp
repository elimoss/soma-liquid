#include "SomaCold.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "SomaLiquidLog.h"

FSomaColdReach::FSomaColdReach(const FSomaCold& Of)
	: Its(Of)
{
	Along = Of.To - Of.From;
	Long = Along.Size();
	if (Long > 1.0)
	{
		Along /= Long;
		Along.FindBestAxisVectors(Up, Right);
		Opens = FMath::Max(double(Of.WideAtEnd), double(Of.Wide)) / Long;
	}
}

float FSomaColdReach::At(const FVector& Place) const
{
	const FVector Off = Place - Its.From;
	if (Long <= 1.0)
	{
		const double Round = FMath::Max3(double(Its.Wide), double(Its.WideAtEnd), 1.e-3);
		return float(1.0 - FMath::SmoothStep(0.5, 1.0, Off.Size() / Round));
	}
	const double On = FVector::DotProduct(Off, Along);
	if (On < -double(Its.Wide) || On > Long)
	{
		return 0.f;
	}
	const double Part = FMath::Clamp(On / Long, 0.0, 1.0), Round = FMath::Max(FMath::Lerp(double(Its.Wide), double(Its.WideAtEnd), Part), 1.e-3);
	const double Aside = FMath::Sqrt(FMath::Max(Off.SizeSquared() - On * On, 0.0));
	if (Aside >= Round)
	{
		return 0.f;
	}
	const int32 Ways = Its.Ways;
	if (Ways > 1 && Its.Stops.Num() == Ways * Ways && On > 1.0)
	{
		// (as far as it gets on the nearest of the ways that were looked along, and a little further: those stand some way apart, and what lies aslant is nearer on the one than on the next)
		const double Wider = 1.0 / FMath::Max(Opens * On, 1.e-6);
		const int32 X = FMath::Clamp(FMath::FloorToInt32((FVector::DotProduct(Off, Right) * Wider * 0.5 + 0.5) * double(Ways)), 0, Ways - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt32((FVector::DotProduct(Off, Up) * Wider * 0.5 + 0.5) * double(Ways)), 0, Ways - 1);
		constexpr double Slack = 25.0;
		if (Off.SizeSquared() > FMath::Square(double(Its.Stops[Y * Ways + X]) + Slack))
		{
			return 0.f;
		}
	}
	return float((1.0 - FMath::SmoothStep(0.5, 1.0, Aside / Round)) * (1.0 - FMath::SmoothStep(0.8, 1.0, Part)));
}

float FSomaCold::At(const FVector& Place) const
{
	return FSomaColdReach(*this).At(Place);
}

bool FSomaCold::ComesTo(const FVector& Place, double Round) const
{
	const FVector Off = Place - From, Way = To - From;
	const double Long = Way.Size();
	if (Long <= 1.0)
	{
		return Off.Size() <= FMath::Max(double(Wide), double(WideAtEnd)) + Round;
	}
	// (it goes on opening as it does so far)
	const double On = FVector::DotProduct(Off, Way) / Long, Opens = double(Wide) + (double(WideAtEnd) - double(Wide)) * On / Long;
	return On >= -Round && On <= FMath::Max(Long, double(Reaches)) + Round && FMath::Sqrt(FMath::Max(Off.SizeSquared() - On * On, 0.0)) <= FMath::Max(Opens, 0.0) + Round;
}

void FSomaCold::LooksAhead(const UWorld* World, TConstArrayView<const AActor*> But, ECollisionChannel Channel, int32 InWays)
{
	Stops.Reset();
	Ways = 0;
	const FSomaColdReach Its(*this);
	if (!World || Its.Long <= 1.0 || InWays < 2)
	{
		return;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SomaCold), false);
	for (const AActor* Each : But)
	{
		if (Each)
		{
			Params.AddIgnoredActor(Each);
		}
	}
	Ways = FMath::Min(InWays, 32);
	Stops.SetNumUninitialized(Ways * Ways);
	const double Looks = Its.Long + double(WideAtEnd);
	for (int32 n = 0; n < Stops.Num(); ++n)
	{
		const double X = 2.0 * (double(n % Ways) + 0.5) / double(Ways) - 1.0, Y = 2.0 * (double(n / Ways) + 0.5) / double(Ways) - 1.0;
		const FVector Way = (Its.Along + (Its.Right * X + Its.Up * Y) * Its.Opens).GetSafeNormal();
		FHitResult Hit;
		// (its corners are out of it: nobody asks how far it gets there)
		const bool bStops = X * X + Y * Y < 1.5 && World->LineTraceSingleByChannel(Hit, From, From + Way * Looks, Channel, Params);
		Stops[n] = bStops ? Hit.Distance : float(Looks);
	}
}

FBox FSomaCold::GetBox() const
{
	return FBox(From - FVector(double(Wide)), From + FVector(double(Wide))) + FBox(To - FVector(double(WideAtEnd)), To + FVector(double(WideAtEnd)));
}

USomaColds* USomaColds::Of(const UObject* In)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(In, EGetWorldErrorMode::ReturnNull) : nullptr;
	return World ? World->GetSubsystem<USomaColds>() : nullptr;
}

void USomaColds::Answers(UObject* Who, bool bDoes)
{
	USomaColds* Is = Of(Who);
	if (!Is || !Who->Implements<USomaChills>())
	{
		return;
	}
	Is->Answerers.RemoveAll([Who](const TWeakObjectPtr<UObject>& Each) { return !Each.IsValid() || Each.Get() == Who; });
	if (bDoes)
	{
		Is->Answerers.Add(Who);
	}
}

int32 USomaColds::Chill(const UObject* In, const FSomaCold& Cold)
{
	USomaColds* Is = Of(In);
	const UWorld* World = Is ? Is->GetWorld() : nullptr;
	if (!World || Cold.Much == 0.f)
	{
		return 0;
	}
	// (Whoever is told may make something, or take something away: so first all are found, and then told.)
	TArray<TWeakObjectPtr<UObject>> Told;
	for (const TWeakObjectPtr<UObject>& Each : Is->Answerers)
	{
		if (Each.IsValid())
		{
			Told.Add(Each);
		}
	}
	const FBox Round = Cold.GetBox();
	TArray<FOverlapResult> Hits;
	World->OverlapMultiByObjectType(Hits, Round.GetCenter(), FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), FCollisionShape::MakeBox(Round.GetExtent()),
		FCollisionQueryParams(SCENE_QUERY_STAT(SomaColdReaches), false));
	for (const FOverlapResult& Hit : Hits)
	{
		for (UObject* Each : { static_cast<UObject*>(Hit.GetComponent()), static_cast<UObject*>(Hit.GetActor()) })
		{
			if (Each && Each->Implements<USomaChills>())
			{
				Told.AddUnique(Each);
			}
		}
	}
	int32 Took = 0;
	for (const TWeakObjectPtr<UObject>& Each : Told)
	{
		Took += Each.IsValid() && ISomaChills::Execute_Chill(Each.Get(), Cold) ? 1 : 0;
	}
	Is->OnChill.Broadcast(Cold);
	return Took;
}

/** To try it by hand: cold out of nowhere, straight down on whatever is so far ahead of who plays. */
static void SomaColdHere(const TArray<FString>& Said, UWorld* World)
{
	const APlayerController* Plays = World ? World->GetFirstPlayerController() : nullptr;
	const APawn* Who = Plays ? Plays->GetPawn() : nullptr;
	if (!Who)
	{
		return;
	}
	const auto Number = [&Said](int32 Which, double Else) { return Said.IsValidIndex(Which) ? FCString::Atod(*Said[Which]) : Else; };
	FVector Ahead = Who->GetActorForwardVector();
	Ahead.Z = 0.0;
	const FVector On = Who->GetActorLocation() + Ahead.GetSafeNormal() * Number(0, 200.0);
	FSomaCold Cold;
	Cold.From = On;
	Cold.To = On - FVector(0.0, 0.0, 400.0);
	Cold.Wide = Cold.WideAtEnd = float(Number(1, 80.0));
	Cold.Much = float(Number(2, 1.0));
	Cold.StaysFor = float(Number(3, double(Cold.StaysFor)));
	Cold.By = const_cast<APawn*>(Who);
	const int32 Took = USomaColds::Chill(World, Cold);
	UE_LOG(LogSomaLiquid, Display, TEXT("soma.ChillHere: %.2f of cold over %.0f cm at %.0f %.0f: %d took some of it"), Cold.Much, 2.f * Cold.Wide, On.X, On.Y, Took);
}

static FAutoConsoleCommandWithWorldAndArgs CmdSomaChillHere(TEXT("soma.ChillHere"),
	TEXT("Freezes whatever liquid is ahead of who plays, at once: [how far ahead, 200 cm] [how far to either side, 80 cm] [how much: 1 is solid, -1 thaws] [for how long it stays, s]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SomaColdHere));
