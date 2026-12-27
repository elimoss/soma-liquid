#include "SomaMeltTestCommandlet.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "ProceduralMeshComponent.h"
#include "SomaCold.h"
#include "SomaFluidComponent.h"
#include "SomaFluidFooting.h"
#include "SomaFluidFootingComponent.h"
#include "SomaLiquidStage.h"
#include "SomaLiquids.h"
#include "SomaMeltComponent.h"
#include "SomaMeltShape.h"
#include "SomaMeltStands.h"
#include "SomaMeltTone.h"

namespace SomaMeltTest
{
	/** A box's twelve triangles, all of them facing out. */
	void AddBox(const FBox3f& Is, TArray<FVector3f>& Corners, TArray<uint32>& Triangles)
	{
		const uint32 First = uint32(Corners.Num());
		for (int32 n = 0; n < 8; ++n)
		{
			Corners.Emplace(n & 1 ? Is.Max.X : Is.Min.X, n & 2 ? Is.Max.Y : Is.Min.Y, n & 4 ? Is.Max.Z : Is.Min.Z);
		}
		static constexpr uint32 Sides[6][4] = { { 0, 4, 6, 2 }, { 1, 3, 7, 5 }, { 0, 1, 5, 4 }, { 2, 6, 7, 3 }, { 0, 2, 3, 1 }, { 4, 5, 7, 6 } };
		for (const uint32(&Four)[4] : Sides)
		{
			Triangles.Append({ First + Four[0], First + Four[1], First + Four[2], First + Four[0], First + Four[2], First + Four[3] });
		}
	}

	/** What a thing made of boxes is filled with: so many particles that they are as much as the thing is, all of them in it, and as evenly to one side as to the other. */
	void Fills(FSomaLiquidStage& On, const TCHAR* What, TConstArrayView<FBox3f> Boxes, double Volume, float Grain, int32 Most)
	{
		TArray<FVector3f> Corners;
		TArray<uint32> Triangles;
		FBox3f All(ForceInit);
		for (const FBox3f& Each : Boxes)
		{
			AddBox(Each, Corners, Triangles);
			All += Each;
		}
		FSomaMeltShape Is;
		Is.FillsMesh(Corners, Triangles, Grain, Most);
		int32 Out = 0;
		FVector3f Reaches[2] = { All.Max, All.Min };
		for (const FVector3f& Each : Is.At)
		{
			Out += Boxes.ContainsByPredicate([&Each](const FBox3f& One) { return One.ExpandBy(0.1f).IsInside(Each); }) ? 0 : 1;
			Reaches[0] = Reaches[0].ComponentMin(Each);
			Reaches[1] = Reaches[1].ComponentMax(Each);
		}
		const double Holds = double(Is.At.Num()) * FMath::Cube(double(Is.Spacing));
		const float Short = FMath::Max((Reaches[0] - All.Min).GetMax(), (All.Max - Reaches[1]).GetMax());
		On.Finds(Is.At.Num() <= Most && FMath::Abs(Holds / Volume - 1.0) < 0.05 && Out == 0 && Short < Is.Spacing,
			FString::Printf(TEXT("%s: %d particles, %.2f cm apart, are %.2f litres of its %.2f; %d of them lie outside of it, and from its furthest faces the nearest are %.1f cm at the most"), What, Is.At.Num(), Is.Spacing, 0.001 * Holds, 0.001 * Volume, Out, Short));
	}

	void Shapes(FSomaLiquidStage& On)
	{
		Fills(On, TEXT("a block"), { FBox3f(FVector3f(-20.f, -15.f, -10.f), FVector3f(20.f, 15.f, 10.f)) }, 24000.0, 2.5f, 10000);
		Fills(On, TEXT("two blocks that stand in one another"), { FBox3f(FVector3f(-15.f, -15.f, -15.f), FVector3f(15.f, 15.f, 15.f)), FBox3f(FVector3f(0.f, -15.f, -15.f), FVector3f(30.f, 15.f, 15.f)) }, 40500.0, 2.5f, 10000);
		// (a seat, four legs that go up to it, and a back that stands on it: boards as thin as one particle and a half)
		TArray<FBox3f> Chair = { FBox3f(FVector3f(-20.f, -20.f, 44.f), FVector3f(20.f, 20.f, 47.f)), FBox3f(FVector3f(-20.f, -20.f, 47.f), FVector3f(-17.f, 20.f, 95.f)) };
		for (const FVector2f& Leg : { FVector2f(-20.f, -20.f), FVector2f(-20.f, 17.f), FVector2f(17.f, -20.f), FVector2f(17.f, 17.f) })
		{
			Chair.Add(FBox3f(FVector3f(Leg.X, Leg.Y, 0.f), FVector3f(Leg.X + 3.f, Leg.Y + 3.f, 44.f)));
		}
		Fills(On, TEXT("a chair of thin boards"), Chair, 4800.0 + 5760.0 + 4.0 * 396.0, 2.f, 10000);
		Fills(On, TEXT("the same of no more than 400"), Chair, 4800.0 + 5760.0 + 4.0 * 396.0, 2.f, 400);

		FSomaMeltShape Sheet, Slab;
		Sheet.FillsMesh({ FVector3f(-50.f, -50.f, 0.f), FVector3f(50.f, -50.f, 0.f), FVector3f(50.f, 50.f, 0.f), FVector3f(-50.f, 50.f, 0.f) }, { 0, 1, 2, 0, 2, 3 }, 2.5f, 10000);
		On.Finds(Sheet.At.Num() == 0, FString::Printf(TEXT("a sheet encloses nothing (%d particles)"), Sheet.At.Num()));
		const FBox3f Room(FVector3f(-70.f, -100.f, -12.f), FVector3f(70.f, 100.f, -3.f));
		Slab.FillsBox(Room, 3.f, 10000);
		const double Holds = double(Slab.At.Num()) * FMath::Cube(double(Slab.Spacing));
		const bool bIn = !Slab.At.ContainsByPredicate([&Room](const FVector3f& Each) { return !Room.IsInside(Each); });
		On.Finds(bIn && FMath::Abs(Holds / 252000.0 - 1.0) < 0.01 && Slab.At.Num() <= 10000, FString::Printf(TEXT("a slab of a floor: %d particles, %.2f cm apart, are %.1f litres of its 252"), Slab.At.Num(), Slab.Spacing, 0.001 * Holds));

		// (a square of 12 m by 12, 20 cm thick: far more than so many particles are, as large as a liquid may have them. And a sheet of it, thinner than they are)
		constexpr int32 Many = 3000;
		constexpr float Largest = 6.f;
		const FBox3f Field(FVector3f(-600.f, -600.f, -10.f), FVector3f(600.f, 600.f, 10.f)), Thin(FVector3f(-600.f, -600.f, -0.5f), FVector3f(600.f, 600.f, 0.5f));
		TArray<FVector3f> Corners;
		TArray<uint32> Triangles;
		AddBox(Field, Corners, Triangles);
		FSomaMeltShape Filled, Boxed, Spread;
		Filled.FillsMesh(Corners, Triangles, 3.f, Many);
		Boxed.FillsBox(Field, 3.f, Many);
		Spread.FillsBox(Thin, 3.f, Many);
		const auto IsRight = [](const FSomaMeltShape& Of, double Volume)
		{
			return Of.At.Num() > Many / 2 && Of.At.Num() <= Many && Of.Spacing <= Largest && FMath::IsNearlyEqual(double(Of.At.Num()) * FMath::Cube(double(Of.Spacing)) / Volume, double(Of.Share), 0.005);
		};
		On.Finds(IsRight(Filled, 2.88e7) && IsRight(Boxed, 2.88e7) && IsRight(Spread, 1.44e6),
			FString::Printf(TEXT("a square of 12 m by 12 takes no more than the %d particles that it may have, none of them larger than a liquid's may be, and says how little of it they are: %d of %.1f cm by its triangles (%.2f %% of it), %d of %.1f cm as a box (%.2f %%), and 1 cm thick %d of %.1f (%.1f %%)"),
				Many, Filled.At.Num(), Filled.Spacing, 100.f * Filled.Share, Boxed.At.Num(), Boxed.Spacing, 100.f * Boxed.Share, Spread.At.Num(), Spread.Spacing, 100.f * Spread.Share));
	}

	/** Bricks of 20 cm by 10, each of a grey of its own, with dark joints. */
	FVector3f Bricks(float X, float Y)
	{
		const int32 Row = FMath::FloorToInt32(Y / 10.f);
		const float Along = X + (Row & 1 ? 10.f : 0.f);
		const int32 Brick = FMath::FloorToInt32(Along / 20.f);
		if (Along - 20.f * float(Brick) < 1.f || Y - 10.f * float(Row) < 1.f)
		{
			return FVector3f(0.02f);
		}
		const float Grey = 0.12f + 0.2f * FRandomStream(Brick * 7919 + Row * 104729).GetFraction();
		return FVector3f(Grey, Grey, 1.1f * Grey);
	}

	void Photographs(FSomaLiquidStage& On)
	{
		constexpr int32 Points = 192;
		constexpr float Half = 60.f, Off = 100.f;
		for (const bool bPlain : { false, true })
		{
			for (const float High : { 0.f, 4.f, -2.5f })
			{
				TArray<FVector3f> Straight, Aslant;
				TArray<float> Far;
				for (int32 n = 0; n < Points * Points; ++n)
				{
					const float Right = (2.f * (float(n % Points) + 0.5f) / float(Points) - 1.f) * Half, Up = (1.f - 2.f * (float(n / Points) + 0.5f) / float(Points)) * Half;
					// (from aslant a point of the picture sees the wall so far along, and its pattern as if that stood out of it by so much)
					const float Along = UE_SQRT_2 * Up;
					Straight.Add(bPlain ? FVector3f(0.3f) : Bricks(Right, Up));
					Aslant.Add(bPlain ? FVector3f(0.3f) : Bricks(Right, Along + High));
					Far.Add(Off - UE_INV_SQRT_2 * Along);
				}
				const float Found = FSomaMeltStands::Works(Straight, Aslant, Far, Points, Half, Off, 10.f), Wanted = bPlain ? 0.f : High;
				On.Finds(FMath::Abs(Found - Wanted) < 0.25f, FString::Printf(TEXT("%s whose pattern is seen %.1f cm higher than it lies: %.2f is found%s"), bPlain ? TEXT("a plain wall") : TEXT("a wall of bricks"), High, Found, bPlain ? TEXT(", for nothing on it tells") : TEXT("")));
			}
		}
		FVector3f Tone;
		const FVector3f Red(0.6f, 0.2f, 0.1f), Grey(0.2f), Black(0.f);
		const bool bHalf = FSomaMeltTone::Works({ Red, 0.5f * Grey, Black, Black }, { 1.f, 0.5f, 0.f, 0.f }, Tone);
		On.Finds(bHalf && Tone.Equals((Red + 0.5f * Grey) / 1.5f, 1.e-4f), FString::Printf(TEXT("the colour of a thing all over leaves out what is beside it in its photograph: %.3f %.3f %.3f"), Tone.X, Tone.Y, Tone.Z));
		On.Finds(!FSomaMeltTone::Works({ Black, Black }, { 0.f, 0.f }, Tone), TEXT("where nothing was photographed it has none"));
	}

	/** Layers of particles that have set, 3 cm apart, a metre square, their upper side as high as said. */
	TArray<FVector3f> Set(int32 Layers, TFunctionRef<float(float X, float Y)> High)
	{
		TArray<FVector3f> At;
		for (int32 x = 0; x < 33; ++x)
		{
			for (int32 y = 0; y < 33; ++y)
			{
				const float X = 3.f * float(x) - 48.f, Y = 3.f * float(y) - 48.f;
				for (int32 z = 0; z < Layers; ++z)
				{
					At.Emplace(X, Y, High(X, Y) - 1.5f - 3.f * float(z));
				}
			}
		}
		return At;
	}

	double Area(const FSomaFluidFooting& Of)
	{
		double Sum = 0.0;
		for (const FBox3f& Each : Of.Boxes)
		{
			Sum += double(Each.GetSize().X) * double(Each.GetSize().Y);
		}
		return Sum;
	}

	void Footing(FSomaLiquidStage& On)
	{
		const auto Level = [](float, float) { return 0.f; };
		const auto Of = [](TArray<FVector3f>&& At)
		{
			FSomaFluidFooting Is;
			Is.At = MoveTemp(At);
			Is.Spacing = 3.f;
			return Is;
		};
		FSomaFluidFooting Flat = Of(Set(3, Level));
		Flat.Finds();
		const FBox3f First = Flat.Boxes.Num() > 0 ? Flat.Boxes[0] : FBox3f(ForceInitToZero);
		On.Finds(Flat.Boxes.Num() == 1 && FMath::IsNearlyEqual(Area(Flat), 10000.0, 1.0) && FMath::Abs(First.Max.Z) < 0.01f && FMath::Abs(First.Min.Z + 9.f) < 0.01f,
			FString::Printf(TEXT("a square metre that has set 9 cm thick and level bears on one box: %d, %.0f cm2, from %.1f to %.1f"), Flat.Boxes.Num(), Area(Flat), First.Min.Z, First.Max.Z));

		FSomaFluidFooting Holds = Of(Set(3, Level));
		Holds.In.Add(FBox3f(FVector3f(-15.f, -15.f, -60.f), FVector3f(15.f, 15.f, 120.f)));
		Holds.Finds();
		const bool bFree = !Holds.Boxes.ContainsByPredicate([&Holds](const FBox3f& Each) { return Each.Intersect(Holds.In[0].ExpandBy(-0.1f)); });
		On.Finds(bFree && FMath::IsNearlyEqual(Area(Holds), 8400.0, 1.0) && Holds.Boxes.Num() <= 5, FString::Printf(TEXT("round somebody who is in it to the knees there is none of it: %.0f cm2 in %d boxes"), Area(Holds), Holds.Boxes.Num()));

		FSomaFluidFooting Stands = Of(Set(3, Level));
		Stands.In.Add(FBox3f(FVector3f(-15.f, -15.f, -3.f), FVector3f(15.f, 15.f, 170.f)));
		Stands.Finds();
		On.Finds(FMath::IsNearlyEqual(Area(Stands), 10000.0, 1.0), FString::Printf(TEXT("under somebody who only stands on it there is all of it: %.0f cm2"), Area(Stands)));

		FSomaFluidFooting Thin = Of(Set(1, Level));
		Thin.Finds();
		On.Finds(Thin.Boxes.Num() == 0, FString::Printf(TEXT("3 cm of it bear nobody (%d boxes)"), Thin.Boxes.Num()));

		// (a heap, 12 cm high in the middle; and one all of humps, for which there is to be an end to how many boxes it takes)
		const auto Heap = [](float X, float Y) { return 12.f * FMath::Exp(-(X * X + Y * Y) / 900.f); };
		const auto Humps = [](float X, float Y) { return 9.f * FMath::Sin(0.37f * X) * FMath::Sin(0.41f * Y); };
		FSomaFluidFooting Rises = Of(Set(4, Heap));
		Rises.Finds();
		float Worst = 0.f;
		for (const FBox3f& Each : Rises.Boxes)
		{
			for (float X = Each.Min.X + 5.f; X < Each.Max.X; X += 10.f)
			{
				for (float Y = Each.Min.Y + 5.f; Y < Each.Max.Y; Y += 10.f)
				{
					Worst = FMath::Max(Worst, FMath::Abs(Each.Max.Z - Heap(X, Y)));
				}
			}
		}
		On.Finds(FMath::IsNearlyEqual(Area(Rises), 10000.0, 1.0) && Worst < 2.f && Rises.Boxes.Num() < 100, FString::Printf(TEXT("a heap bears as high as it is, to %.1f cm, in %d boxes"), Worst, Rises.Boxes.Num()));
		FSomaFluidFooting Rough = Of(Set(8, Humps));
		Rough.Block = 5.f;
		Rough.Most = 120;
		Rough.Finds();
		On.Finds(Rough.Boxes.Num() <= Rough.Most && Area(Rough) > 9000.0, FString::Printf(TEXT("humps all over take no more than the most: %d boxes of %d, %.0f cm2"), Rough.Boxes.Num(), Rough.Most, Area(Rough)));
	}

	TArray<FVector> Where(const USomaFluidComponent* Loose)
	{
		TArray<FVector> At;
		TArray<uint8> Of;
		if (Loose)
		{
			Loose->GetParticles(At, Of);
		}
		return At;
	}

	double High(const TArray<FVector>& At)
	{
		double Sum = 0.0;
		for (const FVector& Each : At)
		{
			Sum += Each.Z / double(FMath::Max(At.Num(), 1));
		}
		return Sum;
	}

	double Moved(const TArray<FVector>& From, const TArray<FVector>& To)
	{
		double Most = From.Num() == To.Num() ? 0.0 : 1.e9;
		for (int32 n = 0; n < From.Num() && From.Num() == To.Num(); ++n)
		{
			Most = FMath::Max(Most, FVector::Dist(From[n], To[n]));
		}
		return Most;
	}

	void Cone(FSomaLiquidStage& On)
	{
		AStaticMeshActor* Is = On.Block(FVector(0.0, 0.0, 25.0), FVector(50.0, 50.0, 50.0));
		UStaticMeshComponent* Its = Is->GetStaticMeshComponent();
		Its->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone")));
		USomaMeltComponent* Melt = USomaMeltComponent::PutOn(Its);
		Melt->Grain = 2.f;
		Melt->SoftensIn = 0.3f;
		Melt->Prepare();
		On.Go(0.5);
		On.Finds(Its->IsVisible() && Its->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics && !Melt->GetFluid() && !Melt->IsMolten() && !Melt->IsComponentTickEnabled(), TEXT("until it is told to melt a thing is what it was, and nothing is done for it"));

		const bool bDoes = Melt->Melt();
		On.Go(0.1);
		const TArray<FVector> Fresh = Where(Melt->GetFluid());
		// (a third of the cylinder round it)
		const double Volume = UE_DOUBLE_PI * 25.0 * 25.0 * 50.0 / 3.0, Holds = double(Fresh.Num()) * (Melt->GetFluid() ? FMath::Cube(double(Melt->GetFluid()->GetSpacing())) : 0.0);
		On.Finds(bDoes && Melt->IsMolten() && !Its->IsVisible() && Its->GetCollisionEnabled() == ECollisionEnabled::NoCollision && FMath::Abs(Holds / Volume - 1.0) < 0.06,
			FString::Printf(TEXT("a cone of %.1f litres melts: it is gone, and %d particles are %.1f litres"), 0.001 * Volume, Fresh.Num(), 0.001 * Holds));
		On.Go(5.0);
		const TArray<FVector> Ran = Where(Melt->GetFluid());
		On.Finds(Ran.Num() == Fresh.Num() && High(Ran) < 0.6 * High(Fresh) && !Ran.ContainsByPredicate([](const FVector& Each) { return Each.Z < -0.5; }), FString::Printf(TEXT("five seconds later it has run flat, none of it lost: %.1f cm high on the whole, %.1f before"), High(Ran), High(Fresh)));

		// (nobody sees it for a while: it is put away, and is to set as well)
		FSomaLiquidStage::SetTo(TEXT("soma.FluidAway"), TEXT("2"));
		for (int32 n = 0; n < 40 && Melt->GetFluid()->GetNumAway() == 0; ++n)
		{
			On.Go(0.25);
		}
		const int32 Away = Melt->GetFluid()->GetNumAway();
		Melt->Harden(0.3f);
		On.Go(0.6);
		const TArray<FVector> Hard = Where(Melt->GetFluid());
		TArray<FVector> Set;
		Melt->GetFluid()->GetSet(Set);
		FSomaLiquidStage::SetTo(TEXT("soma.FluidAway"), TEXT("1"));
		On.Finds(Away > 0 && Set.Num() == Fresh.Num(), FString::Printf(TEXT("all of it sets as it hardens, what has been put away too: %d of %d particles, %d of which were away"), Set.Num(), Fresh.Num(), Away));
		On.Go(1.0);
		On.Finds(Melt->IsHard() && Moved(Hard, Where(Melt->GetFluid())) < 1.e-3 && !Melt->GetFluid()->IsComponentTickEnabled(), TEXT("told to, it is hard within half a second, goes nowhere any more, and costs nothing"));

		// (a block let fall on it, and water poured over it, once with what bears and once without)
		USomaFluidFootingComponent* Firm = NewObject<USomaFluidFootingComponent>(Is);
		Firm->Fluid = Melt->GetFluid();
		Firm->Thin = 2.f;
		Firm->RegisterComponent();
		Firm->LookNow();
		float Top = 0.f;
		const bool bBears = Firm->GetFooting(FVector(0.0, 0.0, 10.0), 30.f, Top);
		FHitResult Hit;
		const bool bHits = On.World->LineTraceSingleByChannel(Hit, FVector(0.0, 0.0, 60.0), FVector(0.0, 0.0, -10.0), ECC_Pawn);
		double Highest = 0.0;
		for (const FVector& Each : Hard)
		{
			Highest = Each.Size2D() < 6.0 ? FMath::Max(Highest, Each.Z) : Highest;
		}
		On.Finds(bBears && bHits && Hit.GetComponent() == Firm && FMath::Abs(Hit.ImpactPoint.Z - double(Top)) < 0.1 && FMath::Abs(double(Top) - Highest) < 2.5,
			FString::Printf(TEXT("then it bears: %.0f cm2 in %d boxes, %.1f cm high in the middle, where its highest particle is at %.1f"), Firm->GetArea(), Firm->GetNumBoxes(), Top, Highest));
		// (told not to it only knows where it would, and it does again once it is told to)
		float Known = 0.f;
		Firm->bBears = false;
		Firm->LookNow();
		const bool bKnows = Firm->GetFooting(FVector(0.0, 0.0, 10.0), 30.f, Known), bThrough = !On.World->LineTraceSingleByChannel(Hit, FVector(0.0, 0.0, 60.0), FVector(0.0, 0.0, 0.1), ECC_Pawn);
		Firm->bBears = true;
		Firm->LookNow();
		const bool bOnceMore = On.World->LineTraceSingleByChannel(Hit, FVector(0.0, 0.0, 60.0), FVector(0.0, 0.0, 0.1), ECC_Pawn) && Hit.GetComponent() == Firm;
		On.Finds(bKnows && Known == Top && bThrough && bOnceMore, FString::Printf(TEXT("switched off it lets everybody through (%s) and says all the same where it would bear (%.1f cm), and switched on it bears as before (%s)"), bThrough ? TEXT("yes") : TEXT("no"), Known, bOnceMore ? TEXT("yes") : TEXT("no")));
		// (and only as far as it is told to: round a place beside its middle)
		const float All = Firm->GetArea();
		USceneComponent* Beside = NewObject<USceneComponent>(Is);
		Beside->SetWorldLocationAndRotation(FVector(8.0, 0.0, 0.0), FRotator(0.0, 90.0, 0.0));
		Beside->RegisterComponent();
		Firm->AttachToComponent(Beside, FAttachmentTransformRules::KeepWorldTransform);
		Firm->Only = FVector2D(20.0, 6.0);
		Firm->LookNow();
		const float Some = Firm->GetArea();
		float There = 0.f;
		const bool bThere = Firm->GetFooting(FVector(8.0, 0.0, 10.0), 30.f, There), bElse = Firm->GetFooting(FVector(-8.0, 0.0, 10.0), 30.f, There);
		On.Finds(bThere && !bElse && Some > 50.f && Some <= 20.f * 50.f && Some < 0.8f * All, FString::Printf(TEXT("told to bear only so far round a place it does: %.0f cm2 of the %.0f, 12 to 20 cm along one axis of that"), Some, All));
		// (and only what is no higher than it is told: no ground where it is higher, though what is under that is there)
		Firm->Only = FVector2D::ZeroVector;
		Firm->OnlyUnder = float(0.5 * Highest);
		Firm->LookNow();
		float Lower = 0.f;
		const bool bUnder = Firm->GetFooting(FVector(0.0, 0.0, 0.25 * Highest), float(Highest), Lower);
		On.Finds(bUnder && Lower < 0.5 * Highest + Melt->GetFluid()->GetSpacing() && Lower < Top - 1.f, FString::Printf(TEXT("told to bear only what is no higher than %.1f cm it does: %.1f cm high in the middle"), 0.5 * Highest, Lower));
		Firm->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		Firm->OnlyUnder = 0.f;
		Beside->DestroyComponent();
		Firm->LookNow();
		USomaFluidComponent* Loose = USomaFluidComponent::Of(On.World);
		const int32 Water = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water));
		Loose->Pour(Water, FVector(0.0, 0.0, double(Top) + 8.0), FVector::ZeroVector, 60.f);
		On.Go(0.4);
		int32 Over = 0, Within = 0;
		for (const FVector& Each : Where(Loose))
		{
			Over += Each.Size2D() < 8.0 && Each.Z > double(Top) - 0.5 ? 1 : 0;
			Within += Each.Size2D() < 8.0 && Each.Z < double(Top) - 1.5 ? 1 : 0;
		}
		On.Finds(Over > 20 && Within == 0, FString::Printf(TEXT("water that is poured on it lies on it (%d particles over its middle) and not in it (%d)"), Over, Within));

		// (what of it stands too high goes, as what had run up somebody does once they are gone)
		const double Cut = 0.6 * Highest;
		const int32 Went = Melt->ClearWhere([Cut](const FVector& At) { return At.Z > Cut; });
		const bool bLooksAgain = Melt->IsComponentTickEnabled() && Melt->GetFluid()->IsComponentTickEnabled();
		On.Go(1.0);
		TArray<FVector> Left = Hard;
		Left.RemoveAll([Cut](const FVector& Each) { return Each.Z > Cut; });
		const TArray<FVector> Lies = Where(Melt->GetFluid());
		On.Finds(Went > 0 && Left.Num() == Hard.Num() - Went && Lies.Num() == Left.Num() && !Lies.ContainsByPredicate([Cut](const FVector& Each) { return Each.Z > Cut; }) && bLooksAgain && Melt->IsHard() && !Melt->IsComponentTickEnabled() && !Melt->GetFluid()->IsComponentTickEnabled(),
			FString::Printf(TEXT("what of it stands higher than %.1f cm is taken away, %d of %d particles, and nothing else; it is drawn anew, and costs nothing after that"), Cut, Went, Hard.Num()));

		// (what of it is told to is liquid for a while yet, runs off, and sets where it has come to)
		const auto Tallest = [](const TArray<FVector>& Of) { double Most = -MAX_dbl; for (const FVector& Each : Of) { Most = FMath::Max(Most, Each.Z); } return Most; };
		const double Upper = 0.5 * Tallest(Lies);
		Melt->LeaveLiquid([Upper](const FVector& At) { return At.Z > Upper; }, 1.5f);
		TArray<FVector> Sets, Ends;
		Melt->GetFluid()->GetSet(Sets);
		On.Go(1.0);
		const TArray<FVector> Runs = Where(Melt->GetFluid());
		const bool bRuns = Melt->IsComponentTickEnabled() && Melt->GetFluid()->IsComponentTickEnabled();
		On.Go(1.5);
		Melt->GetFluid()->GetSet(Ends);
		const int32 Were = Lies.Num() - Sets.Num();
		On.Finds(Were > 0 && Sets.Num() > 0 && Runs.Num() == Lies.Num() && Moved(Lies, Runs) > 0.01 && bRuns && Melt->IsHard() && Ends.Num() == Where(Melt->GetFluid()).Num() && Ends.Num() >= Sets.Num() && Tallest(Ends) <= Upper && !Melt->IsComponentTickEnabled() && !Melt->GetFluid()->IsComponentTickEnabled(),
			FString::Printf(TEXT("told to, some of it is liquid yet when the rest has set: %d of %d particles, which run off; 1.5 s later %d of those have set as well, the others are gone, and it costs nothing any more"), Were, Lies.Num(), Ends.Num() - Sets.Num()));

		Melt->SoftensIn = 0.2f;
		const bool bAgain = Melt->Melt();
		On.Go(1.0);
		On.Finds(bAgain && Melt->IsMolten() && Firm->GetNumBoxes() == 0 && Melt->GetFluid()->HasSet() == false, FString::Printf(TEXT("told to melt again it is liquid once more where it lies, and bears nobody (%d boxes)"), Firm->GetNumBoxes()));
		Melt->PutBack();
		On.Go(0.5);
		On.Finds(Its->IsVisible() && Its->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics && !Melt->GetFluid() && !Melt->IsMolten(), TEXT("put back it is the cone again, solid and seen, and its liquid is gone"));
		Is->Destroy();
		On.Go(0.1);
	}

	void Door(FSomaLiquidStage& On)
	{
		// (as tall as one, touched at the height of a chest)
		const FVector Foot(-500.0, 0.0, 0.0), Touch = Foot + FVector(-40.0, 10.0, 125.0);
		AStaticMeshActor* Is = On.Block(Foot + FVector(0.0, 0.0, 100.0), FVector(16.0, 100.0, 200.0));
		UStaticMeshComponent* Its = Is->GetStaticMeshComponent();
		USomaMeltComponent* Melt = USomaMeltComponent::PutOn(Its);
		Melt->Grain = 4.f;
		Melt->Spreads = 80.f;
		Melt->Prepare();
		On.Go(0.5);
		const bool bDoes = Melt->MeltFrom(Touch);
		const TArray<FVector> Fresh = Where(Melt->GetFluid());
		const bool bAllSet = Melt->GetFluid() && Melt->GetFluid()->HasSet();
		On.Go(0.5);
		// (what is farther from there than it can have come to by now stands where it stood)
		TArray<FVector> Set;
		Melt->GetFluid()->GetSet(Set);
		const float Half = Melt->GetMelted();
		const int32 Far = Fresh.FilterByPredicate([&Touch](const FVector& Each) { return FVector::Dist(Each, Touch) > 95.0; }).Num();
		const int32 Kept = Set.FilterByPredicate([&Touch](const FVector& Each) { return FVector::Dist(Each, Touch) > 95.0; }).Num();
		const int32 Near = Set.FilterByPredicate([&Touch](const FVector& Each) { return FVector::Dist(Each, Touch) < 45.0; }).Num();
		On.Finds(bDoes && bAllSet && Half > 0.05f && Half < 0.6f && Far > 200 && Kept == Far && Near == 0 && Its->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics,
			FString::Printf(TEXT("a door of %d particles that melts on from where it is touched: half a second later %.0f%% of it has melted, none of that is left where the hand was (%d), all %d particles further off stand as they stood (%d), and it still stops whoever comes"),
				Fresh.Num(), 100.0 * double(Half), Near, Far, Kept));
		double Opens = 0.0, All = 0.0;
		for (double Went = 0.5; Went < 5.0 && All <= 0.0; Went += 0.05)
		{
			On.Go(0.05);
			Opens = Opens <= 0.0 && Its->GetCollisionEnabled() == ECollisionEnabled::NoCollision ? Went : Opens;
			All = Melt->GetMelted() >= 1.f ? Went : All;
		}
		On.Go(3.0);
		const TArray<FVector> Ran = Where(Melt->GetFluid());
		On.Finds(Opens > 0.5 && All > Opens && !Melt->GetFluid()->HasSet() && Ran.Num() == Fresh.Num() && High(Ran) < 0.25 * High(Fresh),
			FString::Printf(TEXT("it lets whoever comes through after %.2f s, all of it has melted after %.2f, and three seconds later it lies there %.0f cm high on the whole (%.0f before)"), Opens, All, High(Ran), High(Fresh)));
		Is->Destroy();
		On.Go(0.1);
	}

	/** Whole things that are made ready beforehand: they are to stand there as they did until they are told to melt, and nothing of them is to jump then. */
	void Waits(FSomaLiquidStage& On)
	{
		// (a board that stands free and is let wait for as long as it takes)
		const FVector Foot(-900.0, 0.0, 0.0);
		AStaticMeshActor* Is = On.Block(Foot + FVector(0.0, 0.0, 100.0), FVector(16.0, 100.0, 200.0));
		USomaMeltComponent* Melt = USomaMeltComponent::PutOn(Is->GetStaticMeshComponent());
		Melt->Grain = 5.f;
		Melt->SoftensIn = 0.f;
		const bool bDoes = Melt->StandBy();
		// (What it is filled with is worked out beside the game, by the clock on the wall, and frames of an empty world take next to none of that.)
		for (int32 n = 0; n < 600 && !Melt->GetFluid(); ++n)
		{
			On.Go(1.0 / 60.0);
			FPlatformProcess::Sleep(0.005f);
		}
		const TArray<FVector> Put = Where(Melt->GetFluid());
		On.Go(1.0);
		const bool bMelts = Melt->Melt();
		const double Sank = Moved(Put, Where(Melt->GetFluid()));
		On.Go(2.0);
		const TArray<FVector> Ran = Where(Melt->GetFluid());
		On.Finds(bDoes && bMelts && Put.Num() > 1000 && Sank < 0.01 && Ran.Num() == Put.Num() && High(Ran) < 0.3 * High(Put),
			FString::Printf(TEXT("a board of 2 m that stands free and waits for its moment has sunk by %.3f cm at the most when it comes, and then runs down (%d particles, %.0f cm high on the average, and %.0f)"), Sank, Put.Num(), High(Put), High(Ran)));
		Is->Destroy();
		On.Go(0.1);

		// (one block that stands in another by half: what of it is in there was not seen, and is left out)
		AStaticMeshActor* Stays = On.Block(Foot + FVector(0.0, 0.0, 20.0), FVector(40.0, 40.0, 40.0));
		Is = On.Block(Foot + FVector(20.0, 0.0, 20.0), FVector(40.0, 30.0, 30.0));
		Melt = USomaMeltComponent::PutOn(Is->GetStaticMeshComponent());
		Melt->Grain = 3.f;
		Melt->SoftensIn = 0.f;
		const bool bGoes = Melt->Melt();
		const TArray<FVector> Whole = Where(Melt->GetFluid());
		On.Go(1.0 / 60.0);
		const TArray<FVector> Now = Where(Melt->GetFluid());
		int32 In = 0;
		double Jumps = 0.0;
		for (const FVector& Each : Now)
		{
			double Least = MAX_dbl;
			for (const FVector& One : Whole)
			{
				Least = FMath::Min(Least, FVector::Dist(One, Each));
			}
			Jumps = FMath::Max(Jumps, Least);
			In += Each.X < Foot.X + 18.0 ? 1 : 0;
		}
		On.Finds(bGoes && Whole.Num() > 1000 && Now.Num() > int32(0.45 * Whole.Num()) && Now.Num() < int32(0.6 * Whole.Num()) && In == 0 && Jumps < 1.5,
			FString::Printf(TEXT("of a block that stands in another by half, that half is left out as it melts (%d of %d particles are there, %d in the other one), and the rest is where it was, to %.2f cm"), Now.Num(), Whole.Num(), In, Jumps));
		Is->Destroy();
		Stays->Destroy();
		On.Go(0.1);
	}

	/** A tub that is drawn, a metre square, 9 cm deep under a place, and with a rim 3 cm over it: a bottom and four walls that face inward, solid to loose liquid and to nothing else. */
	AActor* Tub(FSomaLiquidStage& On, const FVector& At)
	{
		TArray<FVector> Corners, Faces;
		TArray<int32> Triangles;
		const auto Lays = [&Corners, &Faces, &Triangles](const FVector& From, const FVector& Along, const FVector& Up, int32 Squares)
		{
			const int32 First = Corners.Num(), Row = Squares + 1;
			for (int32 n = 0; n < 21 * Row; ++n)
			{
				Corners.Add(From + Along * (double(n / Row) / 20.0) + Up * (double(n % Row) / double(Squares)));
				Faces.Add((Along ^ Up).GetSafeNormal());
				if (n / Row < 20 && n % Row < Squares)
				{
					Triangles.Append({ First + n, First + n + 1, First + n + Row + 1, First + n, First + n + Row + 1, First + n + Row });
				}
			}
		};
		Lays(FVector(-50.0, -50.0, -9.0), FVector(100.0, 0.0, 0.0), FVector(0.0, 100.0, 0.0), 20);
		Lays(FVector(-50.0, -50.0, -9.0), FVector(0.0, 100.0, 0.0), FVector(0.0, 0.0, 12.0), 3);
		Lays(FVector(50.0, 50.0, -9.0), FVector(0.0, -100.0, 0.0), FVector(0.0, 0.0, 12.0), 3);
		Lays(FVector(50.0, -50.0, -9.0), FVector(-100.0, 0.0, 0.0), FVector(0.0, 0.0, 12.0), 3);
		Lays(FVector(-50.0, 50.0, -9.0), FVector(100.0, 0.0, 0.0), FVector(0.0, 0.0, 12.0), 3);
		AActor* Is = On.World->SpawnActor<AActor>();
		UProceduralMeshComponent* Drawn = NewObject<UProceduralMeshComponent>(Is);
		Is->SetRootComponent(Drawn);
		Drawn->SetWorldLocation(At);
		Drawn->ComponentTags.Add(USomaFluidComponent::LiesOnTag);
		Drawn->RegisterComponent();
		Drawn->CreateMeshSection(0, Corners, Triangles, Faces, TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>(), false);
		return Is;
	}

	/** Half a second of cold on what lies round a place. */
	void Chills(FSomaLiquidStage& On, const FVector& At)
	{
		FSomaCold Cold;
		Cold.From = Cold.To = At;
		Cold.Wide = Cold.WideAtEnd = 40.f;
		Cold.Much = 0.2f;
		Cold.StaysFor = 1.f;
		Cold.ThawsIn = 0.5f;
		for (int32 n = 0; n < 30; ++n)
		{
			USomaColds::Chill(On.World, Cold);
			On.Go(1.0 / 60.0);
		}
	}

	/** A slab of a metre by a metre, 9 cm thick, that fills a tub: one made of blocks, whose rim is the floor; or one that is drawn. */
	void Slab(FSomaLiquidStage& On, const FVector& Middle, bool bDrawn)
	{
		AActor* Holds = bDrawn ? Tub(On, Middle) : On.Block(Middle + FVector(0.0, 0.0, -14.0), FVector(200.0, 200.0, 10.0));
		for (const FVector& Way : { FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), FVector(0.0, -1.0, 0.0) })
		{
			if (!bDrawn)
			{
				On.Block(Middle + 70.0 * Way + FVector(0.0, 0.0, -5.0), Way.X != 0.0 ? FVector(40.0, 200.0, 10.0) : FVector(200.0, 40.0, 10.0));
			}
		}
		AStaticMeshActor* Is = On.Block(Middle + FVector(0.0, 0.0, -4.5), FVector(100.0, 100.0, 9.0));
		UStaticMeshComponent* Its = Is->GetStaticMeshComponent();
		USomaMeltComponent* Melt = NewObject<USomaMeltComponent>(Is);
		Melt->SetupAttachment(Its);
		Melt->Shape = ESomaMeltShape::Box;
		Melt->Thick = 9.f;
		Melt->Grain = 3.f;
		Melt->SoftensIn = 0.f;
		Melt->Settles = 0.6f;
		Melt->RegisterComponent();
		On.Go(0.2);
		const bool bDoes = Melt->StandBy();
		On.Go(2.5);
		On.Finds(bDoes && Melt->IsStandingBy() && Its->IsVisible() && Its->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics && Melt->GetFluid() && !Melt->GetFluid()->IsComponentTickEnabled() && !Melt->IsComponentTickEnabled(),
			TEXT("a slab that was told to stand by is a slab as before, and its liquid waits beside it and costs nothing"));
		const TArray<FVector> Waits = Where(Melt->GetFluid());
		const bool bMelts = Melt->Melt();
		On.Finds(bMelts && Melt->IsMolten() && Its->GetCollisionEnabled() == ECollisionEnabled::NoCollision && Where(Melt->GetFluid()).Num() == Waits.Num(), TEXT("told to melt it is liquid in that very frame"));
		On.Go(1.0);
		float Most = 0.f;
		const float Gone = Melt->GetGone(Most);
		// (what is drawn is solid by its corners, which lie 5 cm apart: along its edges a drop finds its place a little later)
		const float Stirs = bDrawn ? 2.5f : 1.5f;
		On.Finds(Gone < 0.3f && Most < Stirs && Moved(Waits, Where(Melt->GetFluid())) < double(Stirs), FString::Printf(TEXT("and nothing in it stirs: a second later it is %.2f cm from where it was, on the average, and %.2f at the most"), Gone, Most));

		// Cold on its middle sets it there, for a while.
		Chills(On, Middle);
		TArray<FVector> Frozen;
		Melt->GetFluid()->GetSet(Frozen);
		const int32 Far = Frozen.FilterByPredicate([&Middle](const FVector& Each) { return FVector::Dist2D(Each, Middle) > 45.0; }).Num();
		On.Go(4.0);
		On.Finds(Frozen.Num() > 200 && Far == 0 && !Melt->GetFluid()->HasSet(), FString::Printf(TEXT("cold on its middle sets it there (%d of %d particles, %d of them out of its reach), and it thaws"), Frozen.Num(), Waits.Num(), Far));
		if (bDrawn)
		{
			// (set for good, with nothing under it any more, as a door hangs: cold comes to it and goes again, and it stays where it is)
			USomaFluidComponent* Fluid = Melt->GetFluid();
			Fluid->SetAll(Melt->GetNumber(), -1.f);
			Holds->Destroy();
			const TArray<FVector> Stood = Where(Fluid);
			Chills(On, Middle);
			float Set = 0.f;
			const float Then = Fluid->GetFrozen(Middle, 15.f, Set);
			On.Go(3.0);
			const float Now = Fluid->GetFrozen(Middle, 15.f, Set);
			TArray<FVector> Still;
			Fluid->GetSet(Still);
			On.Finds(Then > 0.5f && Now == 0.f && !Fluid->HasCold() && Still.Num() == Stood.Num() && Moved(Stood, Where(Fluid)) < 1.e-3,
				FString::Printf(TEXT("set for good it hangs where nothing holds it, and cold comes to it and goes again (%.2f, and %.2f 3 s later) and frees nothing of it (%d of %d are set)"), Then, Now, Still.Num(), Stood.Num()));
			// (and hard by its own way, cold as it sets: it costs nothing once that has thawed)
			Chills(On, Middle);
			Melt->Harden(0.1f);
			On.Go(0.3);
			const bool bHardCold = Melt->IsHard() && Fluid->HasCold() && Fluid->IsComponentTickEnabled();
			On.Go(2.0);
			On.Finds(bHardCold && !Fluid->HasCold() && !Fluid->IsComponentTickEnabled() && !Melt->IsComponentTickEnabled(), TEXT("hardened while it is cold it thaws on, and costs nothing after that"));
		}
		Is->Destroy();
		On.Go(0.1);
	}
}

void USomaMeltTestCommandlet::Changed(UPrimitiveComponent* What)
{
	++Told;
	if (USomaMeltComponent* Its = Melts.Get())
	{
		Its->PutBack();
	}
}

void USomaMeltTestCommandlet::Between(FSomaLiquidStage& On)
{
	AStaticMeshActor* Is = On.Block(FVector(0.0, -500.0, 15.0), FVector(30.0, 30.0, 30.0));
	UStaticMeshComponent* Its = Is->GetStaticMeshComponent();
	USomaMeltComponent* Melt = USomaMeltComponent::PutOn(Its);
	Melt->Grain = 4.f;
	Melt->SoftensIn = 0.f;
	Melt->Prepare();
	Melt->Melt();
	On.Go(0.2);
	Melt->Harden(0.05f);
	On.Go(0.2);
	const bool bHard = Melt->IsHard(), bAgain = Melt->Melt();
	// (its own tick may come before its liquid's in the frame in which both are switched on)
	Melt->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr);
	const bool bMolten = Melt->IsMolten();
	On.Go(0.5);
	On.Finds(bHard && bAgain && bMolten && Melt->IsMolten() && !Melt->GetFluid()->HasSet(), FString::Printf(TEXT("told to melt as soon as it has set it does, and stays so: %s then, %s half a second later"), bMolten ? TEXT("liquid") : TEXT("hard"), Melt->IsMolten() ? TEXT("liquid") : TEXT("hard")));
	Melt->PutBack();

	// (the thing is the game's for as long as it hasn't melted)
	const bool bStands = Melt->StandBy();
	Its->SetVisibility(false);
	Its->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	On.Go(0.1);
	Melt->PutBack();
	const bool bHidden = !Its->GetVisibleFlag(), bAsTold = Its->GetCollisionEnabled() == ECollisionEnabled::QueryOnly;
	Its->SetVisibility(true);
	Its->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	On.Finds(bStands && bHidden && bAsTold, FString::Printf(TEXT("a thing that the game has hidden and made less solid while its liquid waited is as the game left it once that is given up (%s, %s)"), bHidden ? TEXT("hidden") : TEXT("seen"), bAsTold ? TEXT("as solid as told") : TEXT("as solid as before")));

	// (whoever is told that it no longer bears them may put it back there and then: as it melts all at once, and as most of it has)
	Melts = Melt;
	Its->OnComponentCollisionSettingsChangedEvent.AddDynamic(this, &USomaMeltTestCommandlet::Changed);
	const bool bMelted = Melt->Melt();
	const int32 AtOnce = Told;
	const bool bWhole = !bMelted && !Melt->IsMolten() && !Melt->GetFluid() && Its->IsVisible() && Its->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics;
	Melt->Spreads = 60.f;
	const bool bMeltsOn = Melt->Melt();
	On.Go(2.0);
	Its->OnComponentCollisionSettingsChangedEvent.RemoveDynamic(this, &USomaMeltTestCommandlet::Changed);
	const bool bWholeThen = bMeltsOn && !Melt->IsMolten() && !Melt->GetFluid() && Its->IsVisible() && Its->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics;
	On.Finds(AtOnce > 0 && Told > AtOnce && bWhole && bWholeThen, FString::Printf(TEXT("put back by whoever hears that it gives way, it is the thing again: as it melts all at once (%s), and as one that melts on has opened (%s)"), bWhole ? TEXT("yes") : TEXT("no"), bWholeThen ? TEXT("yes") : TEXT("no")));
	Is->Destroy();
	On.Go(0.1);
}

int32 USomaMeltTestCommandlet::Main(const FString& Params)
{
	using namespace SomaMeltTest;
	FSomaLiquidStage::Sets(Params);
	FSomaLiquidStage On(TEXT("SomaMeltTestWorld"));
	On.Block(FVector(0.0, 0.0, -25.0), FVector(3000.0, 3000.0, 50.0));
	FString Only;
	FParse::Value(*Params, TEXT("Only="), Only);
	const auto Asks = [&Only](const TCHAR* Which) { return Only.IsEmpty() || Only == Which; };
	if (Asks(TEXT("Shapes")))
	{
		Shapes(On);
	}
	if (Asks(TEXT("Photographs")))
	{
		Photographs(On);
	}
	if (Asks(TEXT("Footing")))
	{
		Footing(On);
	}
	if (Asks(TEXT("Cone")))
	{
		Cone(On);
	}
	if (Asks(TEXT("Door")))
	{
		Door(On);
	}
	if (Asks(TEXT("Waits")))
	{
		Waits(On);
	}
	if (Asks(TEXT("Slab")))
	{
		Slab(On, FVector(500.0, 0.0, 100.0), false);
		Slab(On, FVector(900.0, 0.0, 100.0), true);
	}
	if (Asks(TEXT("Between")))
	{
		Between(On);
	}
	return On.Ends(TEXT("MeltTest"));
}
