#include "SomaRestsTestCommandlet.h"

#include "Async/TaskGraphInterfaces.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "SomaFluidBudgetComponent.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidStage.h"
#include "SomaLiquids.h"
#include "SomaSpoutComponent.h"
#include "UObject/UObjectIterator.h"

namespace SomaRestsTest
{
	void Go(UWorld* World, double Seconds)
	{
		constexpr float Dt = 1.f / 60.f;
		for (int32 i = FMath::RoundToInt32(Seconds / Dt); i > 0; --i)
		{
			++GFrameCounter;
			World->Tick(LEVELTICK_All, Dt);
			World->SendAllEndOfFrameUpdates();
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
	}

	/** So many seconds until something is so (less than nothing: it was not, for as long as it was waited for). */
	double Until(UWorld* World, double AtMost, TFunctionRef<bool()> IsSo)
	{
		for (double At = 0.0; At < AtMost; At += 1.0 / 60.0)
		{
			if (IsSo())
			{
				return At;
			}
			Go(World, 1.0 / 60.0);
		}
		return IsSo() ? AtMost : -1.0;
	}

	/** Where the liquid is within so far of a place, the lowest first. */
	TArray<FVector> About(const USomaFluidComponent* Loose, const FVector& Place, double Within)
	{
		TArray<FVector> At;
		TArray<uint8> Of;
		Loose->GetParticles(At, Of);
		At.RemoveAll([&](const FVector& Each) { return FVector::DistXY(Each, Place) > Within; });
		At.Sort([](const FVector& A, const FVector& B) { return A.Z < B.Z; });
		return At;
	}

	/** How far each of them is from the nearest of the others, at the most, and on the whole. */
	double Apart(const TArray<FVector>& A, const TArray<FVector>& B, double& OutMean)
	{
		double Most = 0.0;
		OutMean = 0.0;
		for (const FVector& One : A)
		{
			double Nearest = 1.e9;
			for (const FVector& Other : B)
			{
				Nearest = FMath::Min(Nearest, FVector::DistSquared(One, Other));
			}
			Nearest = FMath::Sqrt(Nearest);
			Most = FMath::Max(Most, Nearest);
			OutMean += Nearest / double(FMath::Max(A.Num(), 1));
		}
		return Most;
	}

	/** The box round all that is drawn of the loose liquid, and by how many surfaces. */
	FBox Drawn(const UWorld* World, int32& OutSurfaces)
	{
		FBox In(ForceInit);
		OutSurfaces = 0;
		for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
		{
			if (It->GetWorld() == World && It->IsRegistered() && It->GetClass()->GetName() == TEXT("SomaFluidSurfaceComponent") && It->Bounds.SphereRadius > 0.5)
			{
				In += It->Bounds.GetBox();
				++OutSurfaces;
			}
		}
		return In;
	}

	/** The longest gap in a stream that falls, from so high to so high. */
	double Gap(const TArray<FVector>& Stream, double From, double To)
	{
		double Last = From, Longest = 0.0;
		for (const FVector& Each : Stream)
		{
			if (Each.Z >= From && Each.Z <= To)
			{
				Longest = FMath::Max(Longest, Each.Z - Last);
				Last = Each.Z;
			}
		}
		return FMath::Max(Longest, To - Last);
	}
}

int32 USomaRestsTestCommandlet::Main(const FString& Params)
{
	using namespace SomaRestsTest;
	// (nothing is drawn, and there is no player: whether anything is seen is said here. 1: it is not known what is, so all is; 2: nothing is)
	const auto Seen = [](bool bIs) { FSomaLiquidStage::SetTo(TEXT("soma.FluidAway"), bIs ? TEXT("1") : TEXT("2")); };
	Seen(true);
	FSomaLiquidStage::SetTo(TEXT("soma.FluidTrace"), TEXT("1"));
	FSomaLiquidStage::Sets(Params);

	FSomaLiquidStage On(TEXT("SomaRestsTestWorld"));
	const auto Finds = [&On](bool bRight, const FString& What) { On.Finds(bRight, What); };

	// Two floors ten metres apart, each with a puddle on it: one of honey against a block, one of water.
	const FVector Here(0.0, 0.0, 0.0), There(1000.0, 0.0, 0.0);
	AStaticMeshActor* Floor = On.Block(FVector(0.0, 0.0, -25.0), FVector(600.0, 600.0, 50.0), true);
	On.Block(There + FVector(0.0, 0.0, -25.0), FVector(600.0, 600.0, 50.0), true);
	AStaticMeshActor* Beside = On.Block(FVector(12.0, 0.0, 10.0), FVector(10.0, 40.0, 20.0), true);
	USomaFluidComponent* Loose = USomaFluidComponent::Of(On.World, true);
	const int32 Honey = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Honey)), Water = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water));
	Loose->Pour(Honey, FVector(0.0, 0.0, 8.0), FVector::ZeroVector, 400.f);
	Loose->Pour(Water, There + FVector(0.0, 0.0, 8.0), FVector::ZeroVector, 300.f);
	const int32 All = Loose->GetNumParticles();
	// (first what nobody sees, by itself; what lies still in sight comes last)
	Loose->bRestsSeen = false;
	Go(On.World, 4.0);
	Finds(Loose->GetNumAway() == 0, FString::Printf(TEXT("as long as it's not known what is seen nothing goes (%d of %d particles are away)"), Loose->GetNumAway(), All));

	// 1. It goes, and is there all the same; and it is back when it may be seen.
	Seen(false);
	const double Goes = Until(On.World, 6.0, [&]() { return Loose->GetNumAway() == All; });
	Finds(Goes >= 0.9, FString::Printf(TEXT("unseen, both puddles are away after %.2f s (%d of %d particles)"), Goes, Loose->GetNumAway(), All));
	const TArray<FVector> HoneyThen = About(Loose, Here, 300.0), WaterThen = About(Loose, There, 300.0);
	const float VolumeThen = Loose->GetLooseVolume();
	Finds(Loose->GetNumParticles() == All && HoneyThen.Num() + WaterThen.Num() == All, FString::Printf(TEXT("and are counted and found as before (%d particles, %d of them found, %.0f cm3)"), Loose->GetNumParticles(), HoneyThen.Num() + WaterThen.Num(), VolumeThen));
	Go(On.World, 2.0);
	Seen(true);
	Go(On.World, 1.0 / 60.0);
	double Mean = 0.0;
	double Most = Apart(About(Loose, Here, 300.0), HoneyThen, Mean);
	Finds(Loose->GetNumAway() == 0 && Loose->GetNumParticles() == All && Most < 0.1, FString::Printf(TEXT("about to be seen it is back in that frame: honey %.4f cm from where it was on the whole, %.3f at the most"), Mean, Most));
	Most = Apart(About(Loose, There, 300.0), WaterThen, Mean);
	Finds(Most < 0.1, FString::Printf(TEXT("and water %.4f cm, %.3f at the most"), Mean, Most));
	Go(On.World, 1.0);
	Most = FMath::Max(Apart(About(Loose, Here, 300.0), HoneyThen, Mean), Apart(About(Loose, There, 300.0), WaterThen, Mean));
	Finds(Most < 1.0, FString::Printf(TEXT("and both lie still: a second later none is further than %.2f cm from where one was"), Most));

	// (it is not known what the players see, so anything may be seen, but for what the game says is behind a wall)
	Loose->OnMaySee.BindLambda([](const FBox& Box) { return Box.GetCenter().X < 500.0; });
	const double Behind = Until(On.World, 6.0, [&]() { return Loose->GetNumAway() == WaterThen.Num(); });
	Go(On.World, 1.0);
	Finds(Behind >= 0.9 && Loose->GetNumAway() == WaterThen.Num(), FString::Printf(TEXT("the puddle that the game says is behind a wall is away after %.2f s, and only that one (%d particles away)"), Behind, Loose->GetNumAway()));
	Loose->OnMaySee.Unbind();
	Go(On.World, 1.0 / 60.0);
	Finds(Loose->GetNumAway() == 0, TEXT("and back once the game says so no more"));

	// (and the part's own switch, in play: off, on, off, on again)
	Seen(false);
	Until(On.World, 6.0, [&]() { return Loose->GetNumAway() == All; });
	Loose->bRestsUnseen = false;
	Go(On.World, 1.0 / 60.0);
	const int32 AwayOff = Loose->GetNumAway();
	Go(On.World, 3.0);
	Finds(AwayOff == 0 && Loose->GetNumAway() == 0 && Loose->GetNumParticles() == All, FString::Printf(TEXT("turned off in play (bRestsUnseen) all of it is back in that frame, and stays (%d particles away)"), AwayOff));
	Loose->bRestsUnseen = true;
	const double Again = Until(On.World, 6.0, [&]() { return Loose->GetNumAway() == All; });
	Finds(Again >= 0.9, FString::Printf(TEXT("turned on again it goes again, after %.2f s"), Again));

	// 2. What brings one of them back, and leaves the other away.
	const auto OneIsBack = [&](const TCHAR* Why, double Within)
	{
		const double Took = Until(On.World, 1.0, [&]() { return Loose->GetNumAway() == WaterThen.Num(); });
		Finds(Took >= 0.0 && Took <= Within, FString::Printf(TEXT("%s: the puddle there is back after %.2f s, and the other stays away (%d particles away)"), Why, Took, Loose->GetNumAway()));
		Finds(Until(On.World, 8.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); }) >= 0.0, TEXT("and when all is quiet it goes again"));
	};
	Seen(false);
	Until(On.World, 6.0, [&]() { return Loose->GetNumAway() == All; });
	Beside->SetActorLocation(Beside->GetActorLocation() + FVector(3.0, 0.0, 0.0));
	OneIsBack(TEXT("the block beside it has moved"), 0.05);
	double Edge = 0.0;
	for (const FVector& Each : About(Loose, Here, 300.0))
	{
		Edge = FMath::Min(Edge, Each.X);
	}
	AStaticMeshActor* New = On.Block(FVector(Edge - 15.0, 0.0, 10.0), FVector(20.0, 20.0, 20.0), true);
	OneIsBack(TEXT("another block has come to stand beside it"), 0.2);
	const FBox Near(FVector(-20.0, -20.0, -5.0), FVector(20.0, 20.0, 30.0));
	int32 InIt = 0;
	Loose->Wake(Near);
	Loose->ForEachIn(Near, [&InIt](const FVector&, uint8) { ++InIt; });
	Finds(InIt > 0, FString::Printf(TEXT("who asks finds it, away or not (%d particles of it)"), InIt));
	OneIsBack(TEXT("somebody has asked what liquid there is"), 0.05);
	// (it falls for a third of a second)
	Loose->Pour(Honey, FVector(0.0, 0.0, 60.0), FVector::ZeroVector, 5.f);
	OneIsBack(TEXT("more has been poured on it"), 0.33);

	// (what has come to stand right in it, in the very frame in which it may be seen again, is solid to it from then on)
	const int32 WithMore = Loose->GetNumParticles();
	const FBox CrateIs(FVector(-9.0, -4.0, 0.0), FVector(-1.0, 4.0, 10.0));
	const auto InCrate = [&]() { return About(Loose, Here, 300.0).FilterByPredicate([&CrateIs](const FVector& Each) { return CrateIs.ExpandBy(-0.3).IsInside(Each); }).Num(); };
	const int32 InItThen = InCrate();
	AStaticMeshActor* Crate = On.Block(CrateIs.GetCenter(), CrateIs.GetSize(), true);
	Seen(true);
	Go(On.World, 1.0 / 60.0);
	const int32 AwayWithIt = Loose->GetNumAway();
	Go(On.World, 0.5);
	Finds(AwayWithIt == 0 && InItThen > 20 && InCrate() == 0 && Loose->GetNumParticles() == WithMore, FString::Printf(TEXT("a crate that stands right in it when it is seen again is solid to it: %d particles lay where it stands, and half a second later %d do"), InItThen, InCrate()));
	Crate->Destroy();
	Seen(false);
	Until(On.World, 8.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); });

	// 3. The floor goes out of the game, with what stood on it, as the part of a level does; and comes again.
	Beside->Destroy();
	New->Destroy();
	Floor->Destroy();
	Go(On.World, 3.0);
	Finds(Loose->GetNumAway() == Loose->GetNumParticles(), FString::Printf(TEXT("with the floor out of the game what lay on it stays away (%d of %d)"), Loose->GetNumAway(), Loose->GetNumParticles()));
	AStaticMeshActor* Ground = On.Block(FVector(0.0, 0.0, -25.0), FVector(600.0, 600.0, 50.0), true);
	Go(On.World, 1.0);
	const int32 Before = Loose->GetNumParticles();
	Seen(true);
	Go(On.World, 1.5);
	TArray<FVector> Lies = About(Loose, Here, 300.0);
	Finds(Loose->GetNumParticles() == Before && Lies.Num() > 0 && Lies[0].Z > -1.0, FString::Printf(TEXT("and lies on the new floor when it is seen (the lowest %.2f cm above it)"), Lies.Num() > 0 ? Lies[0].Z : -1.e9));

	// 4. A spout that pours into a drain.
	Loose->Clear();
	const FVector Under(0.0, 200.0, 0.0);
	const int32 Drain = Loose->AddDrain(Under, FVector(40.0, 40.0, 4.0));
	USomaSpoutComponent* Spout = USomaSpoutComponent::StandOf(On.Block(Under + FVector(0.0, 0.0, 230.0), FVector(1.0), false), Under + FVector(0.0, 0.0, 200.0), Under, 150.f, 60.f, USomaLiquids::Preset(ESomaLiquidPreset::Water));
	Go(On.World, 3.0);
	// (what falls so far is drawn out into beads: its longest gap in a second)
	const auto Watch = [&](int32& OutFewest, int32& OutMost)
	{
		double Longest = 0.0;
		OutFewest = MAX_int32;
		OutMost = 0;
		for (int32 i = 0; i < 60; ++i)
		{
			Go(On.World, 1.0 / 60.0);
			Longest = FMath::Max(Longest, Gap(About(Loose, Under, 100.0), 10.0, 195.0));
			OutFewest = FMath::Min(OutFewest, Loose->GetNumParticles());
			OutMost = FMath::Max(OutMost, Loose->GetNumParticles());
		}
		return Longest;
	};
	int32 FewestThen = 0, MostThen = 0, Fewest = 0, Many = 0;
	const double GapThen = Watch(FewestThen, MostThen);
	Seen(false);
	const double PourGoes = Until(On.World, 6.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); });
	Finds(PourGoes >= 0.9 && Loose->GetNumAway() > 0, FString::Printf(TEXT("a stream that runs into a drain is away after %.2f s (%d particles)"), PourGoes, Loose->GetNumAway()));
	const float PouredThen = Spout->GetPoured();
	Go(On.World, 2.0);
	Finds(Spout->GetPoured() == PouredThen && Loose->GetNumAway() == Loose->GetNumParticles(), FString::Printf(TEXT("and its spout lets nothing out meanwhile (%.1f cm3 in two seconds)"), Spout->GetPoured() - PouredThen));
	Seen(true);
	const double Longest = Watch(Fewest, Many);
	Finds(Loose->GetNumAway() == 0 && Longest < 1.3 * GapThen + 0.5 && Fewest > FewestThen * 95 / 100 && Many < MostThen * 105 / 100,
		FString::Printf(TEXT("seen again it runs on, as whole as it was: the longest gap in it in a second is %.2f cm (%.2f before), and it is of %d to %d particles (%d to %d before)"), Longest, GapThen, Fewest, Many, FewestThen, MostThen));
	Seen(false);
	Until(On.World, 6.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); });
	Spout->bPours = false;
	const double RunsOut = Until(On.World, 6.0, [&]() { return Loose->GetNumParticles() < 20; });
	Finds(RunsOut >= 0.0, FString::Printf(TEXT("shut off while it is away it runs out, in %.2f s (%d particles left)"), RunsOut, Loose->GetNumParticles()));

	// 5. Room, and drying.
	Loose->RemoveDrain(Drain);
	Loose->Clear();
	Loose->LiesFor = 1.f;
	Loose->MostParticles = 3000;
	const float Each = Loose->GetParticleVolume();
	Loose->Pour(Honey, FVector(0.0, 0.0, 8.0), FVector::ZeroVector, 1800.f * Each);
	Go(On.World, 3.0);
	Until(On.World, 8.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); });
	const int32 LaidAway = Loose->GetNumAway();
	Go(On.World, 1.5);
	Loose->Pour(Honey, There + FVector(0.0, 0.0, 30.0), FVector::ZeroVector, 1150.f * Each);
	Go(On.World, 0.2);
	const int32 New2 = About(Loose, There, 300.0).Num();
	Finds(LaidAway >= 1700 && Loose->GetNumAway() < LaidAway && Loose->GetNumParticles() <= 2700 && New2 > 1100, FString::Printf(TEXT("room is made of what is away: %d of %d particles there are left, and all %d of the new"), Loose->GetNumAway(), LaidAway, New2));
	Loose->DriesIn = 1.f;
	Until(On.World, 8.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); });
	Go(On.World, 4.0);
	Finds(Loose->GetNumParticles() < 20, FString::Printf(TEXT("what dries up goes on drying (%d particles left)"), Loose->GetNumParticles()));

	// 6. A liquid that springs back takes along how it is drawn out; and one call empties a level of what is away as well.
	Loose->DriesIn = 0.f;
	Loose->Clear();
	Seen(true);
	Loose->Pour(Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Cheese)), FVector(0.0, 0.0, 8.0), FVector::ZeroVector, 300.f);
	Go(On.World, 4.0);
	Seen(false);
	Until(On.World, 8.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); });
	const int32 CheeseAway = Loose->GetNumAway();
	const TArray<FVector> CheeseThen = About(Loose, Here, 300.0);
	Go(On.World, 2.0);
	Seen(true);
	Go(On.World, 1.0 / 60.0);
	Most = Apart(About(Loose, Here, 300.0), CheeseThen, Mean);
	Go(On.World, 1.0);
	const double Later = Apart(About(Loose, Here, 300.0), CheeseThen, Mean);
	Finds(CheeseAway > 1000 && Loose->GetNumAway() == 0 && Most < 0.1 && Later < 1.0, FString::Printf(TEXT("melted cheese goes and comes back too (%d particles): %.3f cm from where it was at the most, and %.2f a second later"), CheeseAway, Most, Later));
	Seen(false);
	Until(On.World, 8.0, [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); });
	const int32 ToGo = Loose->GetNumAway(), Dried = USomaFluidBudgetComponent::DryLoose(On.World);
	Finds(ToGo > 1000 && Dried == ToGo && Loose->GetNumParticles() == 0 && Loose->GetNumAway() == 0, FString::Printf(TEXT("the call that takes all loose liquid out of a level takes what is away too (%d of %d particles)"), Dried, ToGo));

	// 7. What lies still in sight (bRestsSeen) is drawn on as it lies, and is awake again before anything comes to it.
	Loose->bRestsSeen = true;
	Loose->LiesFor = 4.f;
	Loose->MostParticles = 24000;
	Seen(true);
	Loose->Pour(Honey, FVector(0.0, 0.0, 8.0), FVector::ZeroVector, 400.f);
	Loose->Pour(Water, There + FVector(0.0, 0.0, 8.0), FVector::ZeroVector, 300.f);
	const int32 Both = Loose->GetNumParticles();
	const auto RestsAll = [&]() { return Loose->GetNumAway() == Loose->GetNumParticles(); };
	int32 SurfacesThen = 0, SurfacesNow = 0;
	FBox DrawnThen(ForceInit);
	const double Rests = Until(On.World, 25.0, [&]()
	{
		const bool bSo = RestsAll();
		DrawnThen = bSo ? DrawnThen : Drawn(On.World, SurfacesThen);
		return bSo;
	});
	const FBox DrawnNow = Drawn(On.World, SurfacesNow);
	const TArray<FVector> StillHoney = About(Loose, Here, 300.0), StillWater = About(Loose, There, 300.0);
	Finds(Rests >= 2.0 && Loose->GetNumParticles() == Both, FString::Printf(TEXT("in plain sight both puddles have come to rest after %.2f s (%d of %d particles)"), Rests, Loose->GetNumAway(), Both));
	Finds(SurfacesNow > SurfacesThen - 1 && DrawnThen.IsValid && DrawnNow.IsValid && DrawnNow.Min.Equals(DrawnThen.Min, 1.5) && DrawnNow.Max.Equals(DrawnThen.Max, 1.5),
		FString::Printf(TEXT("and are drawn on, from %s to %s, by %d surfaces (from %s to %s by %d in the frame before)"), *DrawnNow.Min.ToCompactString(), *DrawnNow.Max.ToCompactString(), SurfacesNow, *DrawnThen.Min.ToCompactString(), *DrawnThen.Max.ToCompactString(), SurfacesThen));
	Go(On.World, 5.0);
	Most = FMath::Max(Apart(About(Loose, Here, 300.0), StillHoney, Mean), Apart(About(Loose, There, 300.0), StillWater, Mean));
	Finds(RestsAll() && Most < 1.e-3, FString::Printf(TEXT("five seconds later both rest as they did (%.4f cm from there at the most)"), Most));

	// (something that flies at it, along the floor at eight metres a second and down from above: how far off that was when it woke)
	const FBox Puddle(StillHoney);
	const auto WakesFor = [&](TFunctionRef<double()> Off, double AtMost)
	{
		double Was = 1.e9;
		for (double At = 0.0; At < AtMost && Loose->GetNumAway() > StillWater.Num(); At += 1.0 / 60.0)
		{
			Was = Off();
			Go(On.World, 1.0 / 60.0);
		}
		return Loose->GetNumAway() == StillWater.Num() ? Was : -1.0;
	};
	AStaticMeshActor* Flies = On.Block(FVector(Puddle.Min.X - 300.0, 0.0, 6.0), FVector(10.0, 10.0, 10.0), true);
	Flies->GetStaticMeshComponent()->SetCollisionObjectType(ECC_WorldDynamic);
	Go(On.World, 0.5);
	const int32 AwayWithIt2 = Loose->GetNumAway();
	const double FliesOff = WakesFor([&]() { Flies->SetActorLocation(Flies->GetActorLocation() + FVector(800.0 / 60.0, 0.0, 0.0)); return Puddle.Min.X - Flies->GetActorLocation().X - 5.0; }, 1.0);
	Finds(AwayWithIt2 == Both && FliesOff > 10.0, FString::Printf(TEXT("a block that comes along the floor at 8 m/s: the puddle is awake when it is still %.0f cm off"), FliesOff));
	Flies->Destroy();
	Finds(Until(On.World, 25.0, RestsAll) >= 0.0, TEXT("and rests again when that is gone"));
	AStaticMeshActor* Falls = On.Block(FVector(0.0, 0.0, 300.0), FVector(12.0, 12.0, 12.0), true);
	Falls->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("PhysicsActor"));
	Falls->GetStaticMeshComponent()->SetSimulatePhysics(true);
	const double FallsOff = WakesFor([&]() { return Falls->GetActorLocation().Z - 6.0 - Puddle.Max.Z; }, 2.0);
	Finds(FallsOff > 5.0, FString::Printf(TEXT("a crate that falls on it from three metres: it is awake when that is still %.0f cm above it"), FallsOff));
	Go(On.World, 0.5);
	Falls->Destroy();
	Until(On.World, 25.0, RestsAll);
	Loose->Pour(Honey, FVector(0.0, 0.0, 150.0), FVector::ZeroVector, 5.f);
	const double DropOff = WakesFor([&]()
	{
		const TArray<FVector> There2 = About(Loose, Here, 300.0);
		return There2.Num() > 5 ? There2[There2.Num() - 5].Z - Puddle.Max.Z : -1.0;
	}, 2.0);
	Finds(DropOff > 5.0, FString::Printf(TEXT("a few drops that fall on it: it is awake when they are still %.0f cm above it"), DropOff));

	// (its own numbers changed, and its switches)
	Until(On.World, 25.0, RestsAll);
	FSomaLiquid Told;
	Loose->GetLiquid(Honey, Told);
	const FSomaLiquid ToldThen = Told;
	Told.Behaviour.Viscosity *= 0.5f;
	Loose->SetLiquid(Honey, Told);
	Go(On.World, 1.0 / 60.0);
	const int32 AwayThinned = Loose->GetNumAway();
	Loose->SetLiquid(Honey, ToldThen);
	Finds(AwayThinned == WaterThen.Num(), FString::Printf(TEXT("told to be another liquid it is awake, and the puddle of the other stays away (%d particles away)"), AwayThinned));
	const double RestsMore = Until(On.World, 25.0, RestsAll);
	FSomaLiquidStage::SetTo(TEXT("soma.FluidStill"), TEXT("0"));
	Go(On.World, 1.0 / 60.0);
	const int32 AwayStill0 = Loose->GetNumAway();
	Go(On.World, 5.0);
	Finds(RestsMore >= 0.0 && AwayStill0 == 0 && Loose->GetNumAway() == 0, FString::Printf(TEXT("with soma.FluidStill 0 all of it is back in that frame, and stays (%d particles away)"), AwayStill0));
	FSomaLiquidStage::SetTo(TEXT("soma.FluidStill"), TEXT("1"));
	Until(On.World, 25.0, RestsAll);

	// (its floor is gone, in sight: it falls)
	const int32 RestThen = Loose->GetNumAway();
	Ground->Destroy();
	Go(On.World, 1.0);
	const TArray<FVector> Fell = About(Loose, Here, 300.0);
	Finds(RestThen == Loose->GetNumParticles() && Fell.Num() > 0 && Fell.Last().Z < -50.0, FString::Printf(TEXT("without its floor it falls: a second later the highest of it is at %.0f cm"), Fell.Num() > 0 ? Fell.Last().Z : 0.0));
	Loose->Clear();

	// 8. What creeps on is not taken for still: honey on a slope of fifteen degrees, by how fast its foremost edge went in the two seconds before it went.
	AStaticMeshActor* Slope = On.Block(FVector(0.0, 0.0, 60.0), FVector(300.0, 100.0, 10.0), true);
	Slope->SetActorRotation(FRotator(-15.0, 0.0, 0.0));
	Loose->Pour(Honey, FVector(-100.0, 0.0, 60.0 + 5.0 + 100.0 * FMath::Tan(FMath::DegreesToRadians(15.0)) + 8.0), FVector::ZeroVector, 200.f);
	TArray<double> Front;
	const double SlopeRests = Until(On.World, 20.0, [&]()
	{
		double Furthest = -1.e9;
		for (const FVector& Each : About(Loose, Here, 300.0))
		{
			Furthest = FMath::Max(Furthest, Each.X);
		}
		Front.Add(Furthest);
		return Loose->GetNumAway() > 0;
	});
	const int32 Two = FMath::Max(Front.Num() - 136, 0);
	const double Crept = (Front.Last() - Front[Two]) / (double(Front.Num() - 1 - Two) / 60.0);
	Finds(SlopeRests < 0.0 || Crept < 0.5, SlopeRests < 0.0 ? FString::Printf(TEXT("honey that creeps down a slope is worked out for as long as it does (after twenty seconds at %.2f cm/s, %.0f cm down)"), Crept, Front.Last() + 100.0)
		: FString::Printf(TEXT("honey on a slope comes to rest after %.1f s, when its edge goes at %.2f cm/s (%.0f cm down)"), SlopeRests, Crept, Front.Last() + 100.0));
	Loose->Clear();
	Slope->Destroy();

	// 9. A pool that only stirs in itself lies still; and a drop that falls into it wakes it, and it goes again when the ripples of that are gone.
	On.Block(FVector(0.0, 0.0, -5.0), FVector(50.0, 50.0, 10.0), true);
	for (const FVector& Side : { FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), FVector(0.0, -1.0, 0.0) })
	{
		On.Block(Side * 20.0 + FVector(0.0, 0.0, 15.0), Side.X != 0.0 ? FVector(10.0, 50.0, 30.0) : FVector(50.0, 10.0, 30.0), true);
	}
	Loose->Pour(Water, FVector(0.0, 0.0, 13.0), FVector::ZeroVector, 6000.f);
	const int32 InPool = Loose->GetNumParticles();
	const double PoolRests = Until(On.World, 30.0, RestsAll);
	Finds(PoolRests >= 2.0, FString::Printf(TEXT("a pool of %d particles lies still after %.2f s (%d of them away)"), InPool, PoolRests, Loose->GetNumAway()));
	TArray<FVector> PoolAt = About(Loose, Here, 300.0);
	const double Top = PoolAt.Last().Z;
	Loose->Pour(Water, FVector(0.0, 0.0, 120.0), FVector::ZeroVector, 3.f);
	double PoolOff = -1.0;
	for (int32 i = 0; i < 120 && Loose->GetNumAway() > 0; ++i)
	{
		PoolAt = About(Loose, Here, 300.0);
		PoolOff = PoolAt[PoolAt.Num() - 3].Z - Top;
		Go(On.World, 1.0 / 60.0);
	}
	Finds(Loose->GetNumAway() == 0 && PoolOff > 5.0, FString::Printf(TEXT("a drop that falls into it: it is awake when that is still %.0f cm above it"), PoolOff));
	const double PoolAgain = Until(On.World, 30.0, RestsAll);
	Finds(PoolAgain >= 0.0, FString::Printf(TEXT("and lies still again %.2f s later"), PoolAgain));
	// (and what dries up does so in sight as well)
	Loose->DriesIn = 1.f;
	const double PoolDries = Until(On.World, 20.0, [&]() { return Loose->GetNumParticles() < 20; });
	Finds(PoolDries >= 0.25, FString::Printf(TEXT("told to dry up it does, in %.1f s (%d particles left)"), PoolDries, Loose->GetNumParticles()));
	Loose->DriesIn = 0.f;
	Loose->Clear();

	// 10. What rests does not count toward what may be worked out, up to so many (MostAtRest); nothing goes because some of it is awake again; and room is made of what rests, evenly.
	On.Block(FVector(0.0, 600.0, -25.0), FVector(300.0, 600.0, 50.0), true);
	const FVector Rooms[3] = { FVector(0.0, 400.0, 0.0), FVector(0.0, 600.0, 0.0), FVector(0.0, 800.0, 0.0) };
	Loose->MostParticles = 3000;
	Loose->MostAtRest = 3000;
	Loose->LiesFor = 0.5f;
	int32 Poured3 = 0;
	double Rests3 = 0.0;
	for (const FVector& Room : Rooms)
	{
		Loose->Pour(Water, Room + FVector(0.0, 0.0, 6.0), FVector::ZeroVector, 350.f);
		Poured3 += FMath::RoundToInt32(350.0 / FMath::Cube(double(Loose->ParticleSize)));
		Rests3 = FMath::Min(Rests3, Until(On.World, 25.0, RestsAll));
	}
	Finds(Rests3 >= 0.0 && Loose->GetNumParticles() == Poured3 && Poured3 > Loose->MostParticles, FString::Printf(TEXT("beside a limit of %d so many more may rest: %d of the %d particles poured are there, %d of them at rest"), Loose->MostParticles, Loose->GetNumParticles(), Poured3, Loose->GetNumAway()));
	for (const FVector& Room : Rooms)
	{
		Loose->Wake(FBox(Room - FVector(30.0), Room + FVector(30.0)));
	}
	Go(On.World, 1.0);
	Finds(Loose->GetNumAway() == 0 && Loose->GetNumParticles() == Poured3, FString::Printf(TEXT("with somebody at each of the puddles all of it is worked out, and none has gone (%d particles, %d of them away)"), Loose->GetNumParticles(), Loose->GetNumAway()));
	Loose->Pour(Water, Rooms[0] + FVector(0.0, 0.0, 30.0), FVector::ZeroVector, 40.f);
	const int32 NewA = FMath::RoundToInt32(40.0 / FMath::Cube(double(Loose->ParticleSize)));
	Go(On.World, 1.0 / 60.0);
	const int32 Soon = Loose->GetNumParticles();
	Go(On.World, 1.0);
	Finds(Soon == Poured3 + NewA && Loose->GetNumParticles() == Poured3, FString::Printf(TEXT("and for %d that come in then, as many go, and sink away (%d particles at first, and %d a second later)"), NewA, Soon, Loose->GetNumParticles()));
	// (somebody goes to the first of them once more, so that it is the last to come to rest)
	Until(On.World, 25.0, RestsAll);
	Loose->Wake(FBox(Rooms[0] - FVector(30.0), Rooms[0] + FVector(30.0)));
	Go(On.World, 0.1);
	const double AllRest = Until(On.World, 25.0, RestsAll);
	int32 Were[3] = {}, Left[3] = {};
	for (int32 n = 0; n < 3; ++n)
	{
		Were[n] = About(Loose, Rooms[n], 90.0).Num();
	}
	Loose->Pour(Honey, Rooms[1] + FVector(0.0, 0.0, 40.0), FVector::ZeroVector, 300.f);
	const int32 NewB = FMath::RoundToInt32(300.0 / FMath::Cube(double(Loose->ParticleSize)));
	Go(On.World, 1.5);
	const int32 InAll = Loose->GetNumParticles(), Allowed = FMath::RoundToInt32(0.9 * Loose->MostParticles) + Loose->MostAtRest;
	for (int32 n = 0; n < 3; ++n)
	{
		Left[n] = About(Loose, Rooms[n], 90.0).Num();
	}
	// (So that is not the one that gives way. And a tenth of all there may be goes besides, so that no puddle is woken again for the next few drops.)
	Finds(AllRest >= 0.0 && InAll <= Allowed && InAll >= Allowed - Loose->MostParticles / 10 && Left[0] == Were[0] && FMath::Min(Left[1] - NewB - Were[1], Left[2] - Were[2]) < 0,
		FString::Printf(TEXT("for %d more there is no room beside both: what has rested longest makes it (%d are left in all, %d and %d and %d by the puddles, where %d and %d and %d were)"), NewB, InAll, Left[0], Left[1], Left[2], Were[0], Were[1], Were[2]));
	Go(On.World, 0.5);
	const double AfterThat = Until(On.World, 25.0, RestsAll);
	Finds(AfterThat >= 0.0 && Loose->GetNumParticles() == InAll, FString::Printf(TEXT("and all of it comes to rest again, %.1f s later (%d particles)"), AfterThat, Loose->GetNumParticles()));

	// 11. One budget for all of a level's liquid (USomaFluidBudgetComponent) goes by what is worked out. What wakes doesn't count for a while, and then what is farthest from the player goes, as much as is too much.
	Loose->Clear();
	Loose->MostParticles = 24000;
	Loose->MostAtRest = 0;
	APlayerController* Player = On.World->SpawnActor<APlayerController>(Rooms[0] + FVector(0.0, 0.0, 160.0), FRotator::ZeroRotator);
	const auto BoxOf = [&Rooms](int32 n) { return FBox(Rooms[n] - FVector(60.0), Rooms[n] + FVector(60.0)); };
	for (const int32 n : { 0, 2 })
	{
		Loose->Pour(Water, Rooms[n] + FVector(0.0, 0.0, 6.0), FVector::ZeroVector, 200.f);
	}
	const int32 InBoth = Loose->GetNumParticles();
	const double BothRest = Until(On.World, 25.0, RestsAll);
	USomaFluidBudgetComponent* Budget = USomaFluidBudgetComponent::Of(On.World);
	Budget->MostInSight = 1000;
	Budget->DriesAfter = 0.f;
	Budget->DriesOver = 0.5f;
	int32 InLevel = 0, InSight = 0, HaveDried = 0;
	Go(On.World, 2.0);
	Budget->GetCounts(InLevel, InSight, HaveDried);
	Finds(BothRest >= 0.0 && RestsAll() && InLevel == InBoth && InSight == 0 && HaveDried == 0, FString::Printf(TEXT("a budget for the level counts %d of the %d particles in two puddles at rest, and %d as worked out, and lets them lie"), InLevel, InBoth, InSight));
	const auto SomebodyFor = [&](double Seconds)
	{
		for (double At = 0.0; At < Seconds; At += 0.5)
		{
			Loose->Wake(BoxOf(0));
			Loose->Wake(BoxOf(2));
			Go(On.World, 0.5);
		}
	};
	SomebodyFor(4.5);
	Budget->GetCounts(InLevel, InSight, HaveDried);
	Finds(Loose->GetNumAway() == 0 && Loose->GetNumParticles() == InBoth && InSight == 0 && HaveDried == 0, FString::Printf(TEXT("with somebody at both of them all is worked out, and nothing goes because of that for a while (after 4.5 s %d count, and %d have begun to dry)"), InSight, HaveDried));
	SomebodyFor(3.0);
	Budget->GetCounts(InLevel, InSight, HaveDried);
	const int32 LeftNear = About(Loose, Rooms[0], 100.0).Num(), LeftFar = About(Loose, Rooms[2], 100.0).Num();
	Finds(LeftNear == InBoth / 2 && LeftNear + LeftFar == Budget->MostInSight, FString::Printf(TEXT("three seconds later there are as many as may be worked out, and what went is of the farther one (%d particles are left near the player, and %d far off)"), LeftNear, LeftFar));
	const double LessRests = Until(On.World, 25.0, RestsAll);
	Budget->MostInLevel = 800;
	Go(On.World, 0.5);
	const int32 Sinking = Loose->GetNumParticles();
	Go(On.World, 1.0);
	const int32 Fewer = Loose->GetNumParticles();
	const double FewerRest = Until(On.World, 25.0, RestsAll);
	Finds(LessRests >= 0.0 && Sinking > Fewer && Fewer == Budget->MostInLevel - Budget->MostInLevel / 10 && FewerRest >= 0.0 && Loose->GetNumParticles() == Fewer,
		FString::Printf(TEXT("where there is more than the level may have at rest, some of it wakes, sinks away (%d particles after half a second, %d after one and a half), and the rest lies still again (%.1f s later, %d particles)"), Sinking, Fewer, FewerRest, Loose->GetNumParticles()));
	Budget->GetOwner()->Destroy();
	Player->Destroy();

	return On.Ends(TEXT("rests test"));
}
