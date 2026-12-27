#include "SomaBlobTestCommandlet.h"

#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "SomaBlobComponent.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidStage.h"
#include "SomaLiquids.h"
#include "UObject/UObjectIterator.h"

void USomaBlobTestCommandlet::Hears(USomaBlobComponent* Blob, AActor* By, FVector At)
{
	++Heard;
	Last = Blob;
	LastAt = At;
}

/** What there is of the loose liquid that lies about a place, by which liquid it is: the plain one of a name, or one that is told apart. */
struct FSomaBlobTestCount
{
	int32 Plain = 0;
	int32 Apart = 0;
	double Lowest = 1.e9;
	double Highest = -1.e9;
	double Fastest = 0.0;

	FSomaBlobTestCount(const USomaFluidComponent* Loose, FName Name, const FVector& About, double Within)
	{
		TArray<FVector> At;
		TArray<uint8> Of;
		Loose->GetParticles(At, Of);
		const int32 Known = Loose->FindLiquid(Name);
		for (int32 i = 0; i < At.Num(); ++i)
		{
			if (FVector::Dist(At[i], About) < Within)
			{
				++(int32(Of[i]) == Known ? Plain : Apart);
				Lowest = FMath::Min(Lowest, At[i].Z);
				Highest = FMath::Max(Highest, At[i].Z);
			}
		}
	}
};

/** Whether what a blob draws of itself is to be seen. */
static bool SomaBlobTestShown(const USomaBlobComponent* Blob)
{
	for (const USceneComponent* Each : Blob->GetAttachChildren())
	{
		if (Each && Each->GetClass()->GetName() == TEXT("SomaFluidSurfaceComponent") && Each->IsVisible() && Each->Bounds.SphereRadius > 1.0)
		{
			return true;
		}
	}
	return false;
}

int32 USomaBlobTestCommandlet::Main(const FString& Params)
{
	FString Sizes = TEXT("0.63,0.8"), Frames = TEXT("60,30");
	float Litres = 0.5f;
	FParse::Value(*Params, TEXT("Sizes="), Sizes, false);
	FParse::Value(*Params, TEXT("Frames="), Frames, false);
	FParse::Value(*Params, TEXT("Litres="), Litres);
	FSomaLiquidStage::Sets(Params);
	TArray<FString> EachSize, EachFrames;
	Sizes.ParseIntoArray(EachSize, TEXT(","));
	Frames.ParseIntoArray(EachFrames, TEXT(","));
	int32 Right = 0, Wrong = 0;
	for (const FString& Size : EachSize)
	{
		for (const FString& Rate : EachFrames)
		{
			UE_LOG(LogSomaLiquidTest, Display, TEXT("particles of %s cm, %s frames a second"), *Size, *Rate);
			FSomaLiquidStage On(*FString::Printf(TEXT("SomaBlobTest_%d_%s"), FMath::RoundToInt32(100.f * FCString::Atof(*Size)), *Rate));
			Plays(On, FCString::Atof(*Size), FCString::Atod(*Rate), Litres);
			Right += On.Right;
			Wrong += On.Wrong;
		}
	}
	UE_LOG(LogSomaLiquidTest, Display, TEXT("blob test: %d of %d right"), Right, Right + Wrong);
	return Wrong > 0 || Right == 0 ? 1 : 0;
}

void USomaBlobTestCommandlet::Plays(FSomaLiquidStage& On, float Size, double Frames, float Litres)
{
	const auto Finds = [&On](bool bRight, const FString& What) { On.Finds(bRight, What); };
	const auto Go = [&On, Frames](double Seconds) { On.Go(Seconds, Frames); };
	const double Dt = 1.0 / Frames;
	const FSomaLiquid Glue = USomaLiquids::Preset(ESomaLiquidPreset::Glue), Oil = USomaLiquids::Preset(ESomaLiquidPreset::Oil);
	Heard = 0;
	On.Block(FVector(0.0, 0.0, -25.0), FVector(2000.0, 2000.0, 50.0), true);
	AStaticMeshActor* Holder = On.Block(FVector(0.0, 900.0, 50.0), FVector(10.0, 10.0, 10.0), false);
	USomaFluidComponent* Loose = USomaFluidComponent::Of(On.World, true);
	Loose->ParticleSize = Size;
	Loose->MostParticles = 30000;
	const float Drop = Loose->GetParticleVolume();
	const int32 Drops = FMath::RoundToInt32(1000.f * Litres / Drop);

	// 1. It lies there, and nobody is near.
	const FVector Here(0.0, 0.0, 0.0);
	USomaBlobComponent* Blob = USomaBlobComponent::Put(Holder, Here, Glue, Litres);
	Blob->OnBurst.AddDynamic(this, &USomaBlobTestCommandlet::Hears);
	const double Radius = double(Blob->GetRadius());
	double Took = 0.0;
	while (Took < 5.0 && !SomaBlobTestShown(Blob))
	{
		FPlatformProcess::Sleep(0.005f);
		Go(Dt);
		Took += Dt;
	}
	Go(0.5);
	const FVector Rests = Blob->GetMiddle();
	Finds(SomaBlobTestShown(Blob) && Blob->IsWhole() && !Blob->IsAwake() && Loose->GetNumParticles() == 0 && Loose->GetNumPulls() == 0,
		FString::Printf(TEXT("a blob of %.2f litres lies there and is only a picture (%d particles in the world); its middle is %.2f of its radius of %.1f cm up"), Litres, Loose->GetNumParticles(), Rests.Z / Radius, Radius));
	Finds(Rests.Z > 0.45 * Radius && Rests.Z < 0.65 * Radius, FString::Printf(TEXT("it has sunk in as far as it should: its middle is %.2f of its radius up (0.57 by reckoning)"), Rests.Z / Radius));

	// 2. Something moves near it: it is liquid, in the same place and shape, and none of that counts as glue.
	AStaticMeshActor* Thing = On.Block(FVector(120.0, 0.0, 6.0), FVector(10.0, 10.0, 10.0), true);
	Go(0.5);
	const bool bStillLies = !Blob->IsAwake() || Loose->GetNumParticles() == Drops;
	double Woke = -1.0;
	for (double At = 0.0; At < 1.0 && Woke < 0.0; At += Dt)
	{
		Thing->SetActorLocation(FVector(120.0 - 60.0 * At, 0.0, 6.0));
		Go(Dt);
		Woke = Blob->IsAwake() && Loose->GetNumParticles() > 0 ? 120.0 - 60.0 * At - 5.0 - Radius : -1.0;
	}
	const FSomaBlobTestCount First(Loose, Glue.Name, Rests, 3.0 * Radius);
	Finds(bStillLies && Woke > 60.0 && Woke < 105.0 && First.Apart == Drops && First.Plain == 0 && !SomaBlobTestShown(Blob),
		FString::Printf(TEXT("a thing that comes near wakes it when it is %.0f cm from its side: %d particles then (%d wanted), %d of them plain glue, and the picture is %s"), Woke, First.Apart, Drops, First.Plain, SomaBlobTestShown(Blob) ? TEXT("still there") : TEXT("gone")));
	double Stirs = 0.0, Speeds = 0.0;
	for (double At = 0.0; At < 0.5; At += Dt)
	{
		Go(Dt);
		Stirs = FMath::Max(Stirs, FVector::Dist(Blob->GetMiddle(), Rests));
		Speeds = FMath::Max(Speeds, Blob->GetGoing().Size());
	}
	const FSomaBlobTestCount Second(Loose, Glue.Name, Rests, 3.0 * Radius);
	Finds(Blob->IsWhole() && Stirs < 0.08 * Radius && Speeds < 6.0 && FMath::Abs(Second.Highest - First.Highest) < 0.6 * double(Size),
		FString::Printf(TEXT("it does not stir as it wakes: its middle goes %.2f cm at the most, at up to %.1f cm/s, and its top from %.1f to %.1f"), Stirs, Speeds, First.Highest, Second.Highest));
	Finds(Loose->GetNumPulls() == 1, FString::Printf(TEXT("%d pull holds it"), Loose->GetNumPulls()));
	const int32 Known = Loose->GetNumLiquids();

	// 3. It is left alone: a picture again, where it is.
	double Slept = -1.0;
	for (double At = 0.0; At < 6.0 && Slept < 0.0; At += Dt)
	{
		Go(Dt);
		Slept = !Blob->IsAwake() ? At : -1.0;
	}
	Finds(Slept > 0.0 && Blob->IsWhole() && SomaBlobTestShown(Blob) && Loose->GetNumParticles() == 0 && Loose->GetNumPulls() == 0 && FVector::Dist(Blob->GetMiddle(), Rests) < 0.08 * Radius,
		FString::Printf(TEXT("left alone it is a picture again after %.1f s, %.2f cm from where it was; %d particles and %d pulls are left"), Slept, FVector::Dist(Blob->GetMiddle(), Rests), Loose->GetNumParticles(), Loose->GetNumPulls()));

	// 4. Pushed aside, slowly: it goes along, whole, and comes to rest where that is.
	for (double At = 0.0; At < 2.0; At += Dt)
	{
		Thing->SetActorLocation(FVector(60.0 - FMath::Min(40.0 * At, 60.0), 0.0, 6.0));
		Go(Dt);
	}
	Thing->SetActorLocation(FVector(300.0, 0.0, 6.0));
	const FVector Pushed = Blob->GetMiddle();
	const bool bWhole = Blob->IsWhole();
	Slept = -1.0;
	for (double At = 0.0; At < 8.0 && Slept < 0.0; At += Dt)
	{
		Go(Dt);
		Slept = !Blob->IsAwake() ? At : -1.0;
	}
	Finds(bWhole && Heard == 0 && Pushed.X < Rests.X - 0.5 * Radius, FString::Printf(TEXT("pushed at 40 cm/s it goes aside, whole: its middle is %.1f cm from where it was"), FVector::Dist(Pushed, Rests)));
	Finds(Slept > 0.0 && Blob->IsWhole() && SomaBlobTestShown(Blob) && FMath::Abs(Blob->GetComponentLocation().Z) < 0.3 && FVector::Dist(Blob->GetComponentLocation(), Here) > 0.5 * Radius && Loose->GetNumParticles() == 0,
		FString::Printf(TEXT("%.1f s later it is a picture there, %.1f cm from where it was put, on the floor (%.2f)"), Slept, FVector::Dist2D(Blob->GetComponentLocation(), Here), Blob->GetComponentLocation().Z));
	Blob->PutBack();
	Finds(FVector::Dist(Blob->GetComponentLocation(), Here) < 0.01 && Blob->IsWhole() && !Blob->IsAwake(), TEXT("put back, it lies where it was put at first"));

	// 5. Trodden on: a sole comes down on it as fast as a foot does in a walk.
	AStaticMeshActor* Foot = On.Block(FVector(0.0, 0.0, 60.0), FVector(26.0, 10.0, 3.0), true);
	Go(0.5);
	double BurstAtHeight = -1.0;
	const int32 HeardBefore = Heard;
	for (double At = 0.0; At < 1.5; At += Dt)
	{
		const double Under = FMath::Max(58.5 - 110.0 * At, 0.4);
		Foot->SetActorLocation(FVector(0.0, 0.0, Under + 1.5));
		Go(Dt);
		if (BurstAtHeight < 0.0 && !Blob->IsWhole())
		{
			BurstAtHeight = Under;
		}
	}
	const FSomaBlobTestCount Trodden(Loose, Glue.Name, Here, 100.0);
	Finds(!Blob->IsWhole() && Heard == HeardBefore + 1 && Last.Get() == Blob && FVector::Dist(LastAt, Here) < 2.0 * Radius,
		FString::Printf(TEXT("trodden on, it bursts, and says so once: with the sole %.2f of its radius up"), BurstAtHeight / Radius));
	Finds(BurstAtHeight > 0.0 && BurstAtHeight < 1.0 * Radius, TEXT("and not before the sole is well into it"));
	Finds(Trodden.Plain > 95 * Drops / 100 && Trodden.Apart == 0 && Loose->GetNumPulls() == 0 && !SomaBlobTestShown(Blob),
		FString::Printf(TEXT("what was in it is plain glue now: %d particles of %d, and %d of another liquid"), Trodden.Plain, Drops, Trodden.Apart));
	Finds(Trodden.Highest < 1.6 * Radius, FString::Printf(TEXT("and lies there, up to %.1f cm high"), Trodden.Highest));
	Foot->SetActorLocation(FVector(0.0, 0.0, 300.0));

	// 6. A new one is put there, and burst by the game, as it lies there.
	Loose->Clear();
	Go(0.5);
	Blob->PutBack();
	const bool bNew = Blob->IsWhole() && SomaBlobTestShown(Blob);
	Blob->Burst();
	Finds(bNew && !Blob->IsWhole() && Heard == HeardBefore + 2, TEXT("a new one lies there, and a game can burst it, which is told at once"));
	Go(2.0 * Dt);
	const FSomaBlobTestCount Told(Loose, Glue.Name, Here, 100.0);
	Finds(Told.Plain > 95 * Drops / 100 && Told.Apart == 0, FString::Printf(TEXT("%d particles of plain glue lie there then"), Told.Plain));
	Loose->Clear();
	Go(2.0 * Dt);

	// 7. Thrown at a wall, with oil in it.
	AStaticMeshActor* Wall = On.Block(FVector(205.0, 0.0, 100.0), FVector(10.0, 200.0, 200.0), true);
	USomaBlobComponent* Flies = USomaBlobComponent::Put(Holder, FVector(0.0, 0.0, 0.0), Oil, Litres);
	Flies->OnBurst.AddDynamic(this, &USomaBlobTestCommandlet::Hears);
	const int32 HeardThen = Heard;
	const FVector From(0.0, 0.0, 120.0), Goes(900.0, 0.0, 60.0);
	const bool bThrown = Flies->Throw(From, Goes, FVector(0.0, 12.0, 0.0));
	// (when its side is at the wall)
	const double Strikes = (200.0 - Radius) / Goes.X;
	double OffPath = 0.0, BurstAfter = -1.0;
	int32 Looked = 0;
	for (double At = Dt; At < 1.0; At += Dt)
	{
		Go(Dt);
		// (it is told where the steps of the frame before left it)
		const double Flew = At - Dt;
		if (Flies->IsAwake() && Flew > 0.5 * Dt && Flew < Strikes)
		{
			++Looked;
			OffPath = FMath::Max(OffPath, FVector::Dist(Flies->GetMiddle(), From + Goes * Flew + FVector(0.0, 0.0, -0.5 * 980.0 * Flew * Flew)));
		}
		if (!Flies->IsWhole() && BurstAfter < 0.0)
		{
			BurstAfter = At - Strikes;
		}
	}
	Finds(bThrown && Looked >= 5 && OffPath < 0.6 * Radius, FString::Printf(TEXT("thrown at 9 m/s it flies whole, as a stone does: %.1f cm beside that path at the most, in %d frames"), OffPath, Looked));
	Finds(BurstAfter >= 0.0 && BurstAfter < 0.1 && Heard == HeardThen + 1 && Last.Get() == Flies && FMath::Abs(LastAt.X - 200.0) < 2.0,
		FString::Printf(TEXT("and bursts on the wall %.3f s after it is there, at %.0f %.0f %.0f"), BurstAfter, LastAt.X, LastAt.Y, LastAt.Z));
	const FSomaBlobTestCount Splashed(Loose, Oil.Name, FVector(200.0, 0.0, 100.0), 400.0);
	Finds(Splashed.Plain > 90 * Drops / 100 && Splashed.Apart == 0, FString::Printf(TEXT("%d particles of plain oil are about then, and %d of another liquid"), Splashed.Plain, Splashed.Apart));
	Flies->DestroyComponent();
	Wall->SetActorLocation(FVector(5000.0, 0.0, 100.0));
	Loose->Clear();
	Go(2.0 * Dt);

	// 8. Set down from a hand's breadth: it stays whole. From a metre and a half it bursts.
	USomaBlobComponent* Falls = USomaBlobComponent::Put(Holder, FVector(300.0, 300.0, 0.0), Glue, Litres);
	Falls->Throw(FVector(300.0, 300.0, Radius + 5.0), FVector::ZeroVector);
	Go(1.0);
	const bool bBears = Falls->IsWhole();
	Falls->Throw(FVector(300.0, 300.0, Radius + 150.0), FVector::ZeroVector);
	Go(1.0);
	Finds(bBears && !Falls->IsWhole(), FString::Printf(TEXT("let fall by 5 cm it %s, by 150 cm it %s"), bBears ? TEXT("stays whole") : TEXT("bursts"), Falls->IsWhole() ? TEXT("stays whole") : TEXT("bursts")));
	Falls->DestroyComponent();
	Loose->Clear();
	Go(2.0 * Dt);

	// 9. Two side by side, pushed into one another: two still, each with what was in it.
	USomaBlobComponent* One = USomaBlobComponent::Put(Holder, FVector(-300.0, 0.0, 0.0), Glue, Litres);
	USomaBlobComponent* Other = USomaBlobComponent::Put(Holder, FVector(-300.0, 2.4 * Radius, 0.0), Oil, Litres);
	Thing->SetActorLocation(FVector(-300.0, -30.0, 6.0));
	Go(0.3);
	for (double At = 0.0; At < 1.0; At += Dt)
	{
		Thing->SetActorLocation(FVector(-300.0, -30.0 + 35.0 * At, 6.0));
		Go(Dt);
	}
	const double Beside = FVector::Dist(One->GetMiddle(), Other->GetMiddle());
	Finds(One->IsAwake() && Other->IsAwake() && One->IsWhole() && Other->IsWhole() && Beside > 1.1 * Radius && Loose->GetNumPulls() == 2,
		FString::Printf(TEXT("two side by side, the one pushed into the other, are two still: their middles %.2f of a radius apart"), Beside / Radius));
	// One of them is taken out of the world: what is in it goes with it, and the other stays.
	One->DestroyComponent();
	Go(2.0 * Dt);
	const int32 Left = Loose->GetNumParticles();
	Finds(Left == Drops && Loose->GetNumPulls() == 1 && Other->IsWhole(), FString::Printf(TEXT("the one is taken out of the world: %d particles are left, those of the other, and %d pull"), Left, Loose->GetNumPulls()));
	// The game takes all liquid out of the world: it is gone, and says no more.
	const int32 HeardNow = Heard;
	Loose->Clear();
	Go(3.0 * Dt);
	Finds(!Other->IsWhole() && !Other->IsAwake() && Heard == HeardNow && Loose->GetNumPulls() == 0, TEXT("all liquid is taken out of the world: the other is gone with it, and has not burst"));
	Other->PutBack();
	Go(0.5);
	Finds(Other->IsWhole(), TEXT("and can be put back"));
	Other->DestroyComponent();

	// 10. No room: it stays a picture, and says why; and is liquid as soon as there is room.
	Loose->MostParticles = Drops / 2;
	Blob->PutBack();
	Thing->SetActorLocation(FVector(60.0, 0.0, 6.0));
	for (double At = 0.0; At < 1.0; At += Dt)
	{
		Thing->SetActorLocation(FVector(60.0 - 5.0 * At, 0.0, 6.0));
		Go(Dt);
	}
	const bool bSays = !Blob->IsAwake() && Blob->IsWhole() && SomaBlobTestShown(Blob) && !Blob->GetWhyNot().IsEmpty();
	const FString Why = Blob->GetWhyNot();
	Loose->MostParticles = 30000;
	for (double At = 0.0; At < 1.0; At += Dt)
	{
		Thing->SetActorLocation(FVector(55.0 - 5.0 * At, 0.0, 6.0));
		Go(Dt);
	}
	Finds(bSays && Blob->IsAwake() && Blob->GetWhyNot().IsEmpty(), FString::Printf(TEXT("without room it stays a picture (\"%s\"), and is liquid once there is some"), *Why));

	// 11. One of a size that there was none of yet, put where somebody is about: it is liquid there at once, though how it lies at rest is still being worked out, and whole; and left alone it lies there as any other.
	const FVector There(-500.0, 0.0, 0.0);
	USomaBlobComponent* Early = USomaBlobComponent::Put(Holder, There, Glue, Litres * (1.f + 0.0015f * float(Frames)));
	double Comes = 0.0, Strays = 0.0;
	for (; Comes < 1.0 && !Early->IsAwake(); Comes += Dt)
	{
		Thing->SetActorLocation(There + FVector(60.0 - 20.0 * Comes, 0.0, 6.0));
		Go(Dt);
	}
	const FVector Began = Early->GetMiddle();
	for (double At = 0.0; At < 0.5; At += Dt)
	{
		Go(Dt);
		Strays = FMath::Max(Strays, FVector::Dist(Early->GetMiddle(), Began));
	}
	const bool bHolds = Early->IsAwake() && Early->IsWhole();
	Thing->SetActorLocation(FVector(0.0, 700.0, 6.0));
	for (double At = 0.0; At < 4.0 && Early->IsAwake(); At += Dt)
	{
		FPlatformProcess::Sleep(0.002f);
		Go(Dt);
	}
	Finds(Comes < 0.35 && bHolds && Strays < 0.06 * double(Early->GetRadius()) && Early->IsWhole() && !Early->IsAwake() && SomaBlobTestShown(Early),
		FString::Printf(TEXT("one that is put down where somebody is about is liquid after %.2f s, and whole; its middle has gone %.2f cm since, and left alone it is %s"), Comes, Strays, Early->IsAwake() ? TEXT("still liquid") : TEXT("a picture")));
	Early->DestroyComponent();

	// 12. Its numbers are used again: however many came and went, the liquid knows no more liquids than there were at once.
	Finds(Loose->GetNumLiquids() <= Known + 2, FString::Printf(TEXT("%d liquids are known after all that: glue, oil, and as many told apart as there were blobs awake at once (%d after the first)"), Loose->GetNumLiquids(), Known));
	Blob->DestroyComponent();
	Go(2.0 * Dt);
	Finds(Loose->GetNumParticles() == 0 && Loose->GetNumPulls() == 0, FString::Printf(TEXT("%d particles and %d pulls are left at the end"), Loose->GetNumParticles(), Loose->GetNumPulls()));
}
