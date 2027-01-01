#include "SomaLiquidTryCommandlet.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/CapsuleComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "HAL/IConsoleManager.h"
#include "Landscape.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "MaterialCachedData.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ProceduralMeshComponent.h"
#include "SomaFluidComponent.h"
#include "SomaFluidPull.h"
#include "SomaFluidPushes.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquidHall.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquidOutlineComponent.h"
#include "SomaLiquidStage.h"
#include "SomaLiquids.h"
#include "SomaOwnMesh.h"
#include "SomaPoolIceComponent.h"
#include "SomaSplashComponent.h"
#include "SomaSpoutComponent.h"
#include "SomaThickCoatLay.h"
#include "SomaUprightPoolComponent.h"
#include "SomaWetMapGpu.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#include <limits>

namespace SomaLiquidTry
{
	/** How far the particles of a liquid lie from a place on the whole, across the floor, and how many of them lie on it (less than so high). */
	double Spread(const USomaFluidComponent* Loose, int32 Liquid, const FVector& From, double Below, int32& OutLow, int32& OutAll)
	{
		TArray<FVector> At;
		TArray<uint8> Of;
		Loose->GetParticles(At, Of);
		double Sum = 0.0;
		OutLow = OutAll = 0;
		for (int32 i = 0; i < At.Num(); ++i)
		{
			if (int32(Of[i]) == Liquid)
			{
				Sum += FVector::DistXY(At[i], From);
				++OutAll;
				OutLow += At[i].Z < From.Z + Below && At[i].Z > From.Z - 1.0;
			}
		}
		return Sum / double(FMath::Max(OutAll, 1));
	}

	/** A fifth of a litre of water, let fall on a floor in a world of its own: how many skins are drawn over it a second later, and where its particles are then. (Two pours in one world never go quite the same way.) */
	int32 SkinsOver(bool bAsksForSkin, TArray<FVector>& OutAt)
	{
		IConsoleVariable* Unseen = IConsoleManager::Get().FindConsoleVariable(TEXT("soma.FluidSkinUnseen"));
		const FString Was = Unseen->GetString();
		Unseen->Set(bAsksForSkin ? TEXT("1") : TEXT("0"));
		FSomaLiquidStage In(bAsksForSkin ? TEXT("SomaLiquidSeen") : TEXT("SomaLiquidUnseen"));
		In.Block(FVector(0.0, 0.0, -25.0), FVector(1000.0, 1000.0, 50.0));
		USomaFluidComponent* Loose = USomaFluidComponent::Of(In.World);
		Loose->Pour(Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water)), FVector(0.0, 0.0, 40.0), FVector::ZeroVector, 200.f);
		In.Go(1.0);
		TArray<uint8> Of;
		Loose->GetParticles(OutAt, Of);
		int32 Skins = 0;
		Loose->GetOwner()->ForEachComponent<UMeshComponent>(false, [&Skins](const UMeshComponent* Each) { Skins += Each->IsRegistered() && Each->Bounds.SphereRadius > 1.0 ? 1 : 0; });
		Unseen->Set(*Was);
		return Skins;
	}

	/** How much of the liquid that an actor's components draw is drawn in one of the plugin's own materials (how many meshes), and how much in anything else. */
	int32 DrawnIn(const AActor* Whose, ESomaLiquidSurface Surface, int32& Out)
	{
		const UMaterialInterface* Base = USomaLiquidMaterials::BaseMaterial(Surface);
		int32 In = 0;
		Out = 0;
		Whose->ForEachComponent<UMeshComponent>(false, [Base, &In, &Out](const UMeshComponent* Each)
		{
			if (Each->IsA<UStaticMeshComponent>() || !Each->IsRegistered())
			{
				return;
			}
			const UMaterialInstanceDynamic* Is = Cast<UMaterialInstanceDynamic>(Each->GetMaterial(0));
			(Base && Is && Is->Parent == Base ? In : Out)++;
		});
		return In;
	}

	/** Whether all of it is, and there is any. */
	bool IsDrawnIn(const AActor* Whose, ESomaLiquidSurface Surface)
	{
		int32 Out = 0;
		return DrawnIn(Whose, Surface, Out) > 0 && Out == 0;
	}

	/** Whether a component has made itself an instance of one of the plugin's own materials: for what has no mesh of its own where there is no picture. */
	bool HasMadeOf(const UObject* Whose, ESomaLiquidSurface Surface)
	{
		const UMaterialInterface* Base = USomaLiquidMaterials::BaseMaterial(Surface);
		TArray<UObject*> All;
		GetObjectsWithOuter(Whose, All);
		return Base && All.ContainsByPredicate([Base](const UObject* Each) { const UMaterialInstanceDynamic* Is = Cast<UMaterialInstanceDynamic>(Each); return Is && Is->Parent == Base; });
	}

	/** A character's physics in one part, about a bone in its midst: whatever strikes it anywhere sets all of it going. */
	UPhysicsAsset* InOnePart(FName Bone)
	{
		UPhysicsAsset* Is = NewObject<UPhysicsAsset>();
		USkeletalBodySetup* Part = NewObject<USkeletalBodySetup>(Is);
		Part->BoneName = Bone;
		Part->AggGeom.SphereElems.Add(FKSphereElem(25.f));
		Part->CreatePhysicsMeshes();
		Is->SkeletalBodySetups.Add(Part);
		Is->UpdateBodySetupIndexMap();
		Is->UpdateBoundsBodiesArray();
		return Is;
	}

	/** Where the lines lie that an actor's pool or spout shows of itself. No box: it shows none. */
	FBox Shown(const AActor* Whose)
	{
		FBox Is(ForceInit);
		Whose->ForEachComponent<USomaLiquidOutlineComponent>(false, [&](const USomaLiquidOutlineComponent* Its)
		{
			for (const USomaLiquidOutlineComponent::FLines::FLine& Line : Its->Drawn().Each)
			{
				Is += Line.From;
				Is += Line.To;
			}
		});
		return Is;
	}

	/** An actor with nothing but a component of this kind, at a place; Sets says what is to be set before it is registered. */
	template <class Kind>
	Kind* Alone(UWorld* World, const FVector& At, TFunctionRef<void(Kind& Is)> Sets)
	{
		AActor* Has = World->SpawnActor<AActor>();
		Kind* Is = NewObject<Kind>(Has);
		Sets(*Is);
		Has->SetRootComponent(Is);
		Is->SetWorldLocation(At);
		Is->RegisterComponent();
		return Is;
	}

	/** How high the ground of the landscape below stands (cm), so far from its middle: a bowl. */
	double Bowl(const FVector2D& From) { return 0.0004 * From.SizeSquared() - 100.0; }

	/** A landscape of 63 m, a metre between its heights, in the shape of a bowl about a place. */
	ALandscape* Ground(UWorld* World, const FVector& Middle)
	{
		constexpr int32 Across = 63;
		constexpr double Metre = 100.0;
		TArray<uint16> Heights;
		for (int32 y = 0; y <= Across; ++y)
		{
			for (int32 x = 0; x <= Across; ++x)
			{
				// (128 of a landscape's own steps are a centimetre times its scale)
				Heights.Add(uint16(FMath::Clamp(32768 + FMath::RoundToInt32(1.28 * Bowl((FVector2D(x, y) - 0.5 * Across) * Metre)), 0, 65535)));
			}
		}
		// (a landscape has a scale of its own before it is given one)
		ALandscape* Land = World->SpawnActor<ALandscape>(Middle - FVector(0.5 * Across * Metre, 0.5 * Across * Metre, 0.0), FRotator::ZeroRotator);
		Land->SetActorScale3D(FVector(Metre));
		TMap<FGuid, TArray<uint16>> High;
		High.Add(FGuid(), MoveTemp(Heights));
		TMap<FGuid, TArray<FLandscapeImportLayerInfo>> Painted;
		Painted.Add(FGuid());
		Land->Import(FGuid::NewGuid(), 0, 0, Across, Across, 1, Across, High, nullptr, Painted, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
		Land->RegisterAllComponents();
		return Land;
	}

	/** A mesh of flat sheets of skin, 40 cm across, a metre and a half from each other. Each lies on the same square of the texture (or Off from it), as it is or mirrored. */
	struct FSheets
	{
		FSomaWetMapMesh Is;

		void Add(int32 Slot, bool bMirrored, double Across = 40.0, const FVector2f& Off = FVector2f::ZeroVector, double Of = 0.9)
		{
			constexpr int32 Num = 9;
			const int32 First = Is.Rest.Num();
			const float Up = 150.f * float(First / (Num * Num));
			for (int32 i = 0; i < Num * Num; ++i)
			{
				const FVector2f In(float(i % Num) / float(Num - 1), float(i / Num) / float(Num - 1));
				Is.Rest.Emplace(In.X * float(Across), In.Y * float(Across), Up);
				Is.Faces.Add(FVector3f::UpVector);
				Is.UV.Add(FVector2f(0.05f, 0.05f) + Off + FVector2f(bMirrored ? 1.f - In.X : In.X, In.Y) * float(Of));
				Is.Mirrored.Add(bMirrored);
				Is.Places.Add({ Slot, bMirrored, Is.UV.Last(), Is.Rest.Last() });
			}
			for (int32 i = 0; i < (Num - 1) * (Num - 1); ++i)
			{
				const uint32 A = uint32(First + i / (Num - 1) * Num + i % (Num - 1));
				Is.Triangles.Append({ A, A + 1, A + uint32(Num), A + 1, A + uint32(Num) + 1, A + uint32(Num) });
				Is.SlotOf.Append({ Slot, Slot });
			}
		}

		/**
		 * Goes over the places of its sheets, and looks up in the map laid out from it what is painted at the texel that a pixel of the sheet there reads. How many are not
		 * that place, of those on materials that show the map (OutShown: how many these are).
		 */
		int32 Wrong(const FSomaWetMapGpu& Map, int32& OutShown) const
		{
			TMap<FIntPoint, FVector3f> Painted;
			for (int32 i = 0; i + 2 < Map.Lies().Num(); i += 3)
			{
				const uint32 Where = Map.Lies()[i], First = Map.Lies()[i + 1], Share = Map.Lies()[i + 2];
				const FVector3f &A = Is.Rest[Is.Triangles[First]], &B = Is.Rest[Is.Triangles[First + 1]], &C = Is.Rest[Is.Triangles[First + 2]];
				Painted.Add(FIntPoint(int32(Where & 0xffffu), int32(Where >> 16)), A + (B - A) * (float(Share & 0xffffu) / 65535.f) + (C - A) * (float(Share >> 16) / 65535.f));
			}
			int32 Num = 0;
			OutShown = 0;
			for (int32 i = 0; i + 2 < Is.Triangles.Num(); i += 3)
			{
				const int32 Slot = Is.SlotOf[i / 3];
				if (!Map.Slots().Contains(Slot))
				{
					continue;
				}
				const int32 A = int32(Is.Triangles[i]), B = int32(Is.Triangles[i + 1]), C = int32(Is.Triangles[i + 2]);
				for (const FVector2f Share : { FVector2f(0.3f, 0.3f), FVector2f(0.7f, 0.1f), FVector2f(0.01f, 0.01f) })
				{
					const auto Between = [&Share, A, B, C](const auto& Has) { return Has[A] + (Has[B] - Has[A]) * Share.X + (Has[C] - Has[A]) * Share.Y; };
					const FVector2f Reads = FSomaWetMapGpu::PlaceOn(Map.PageOf(Slot, Is.Mirrored[A]), Map.Size(), Between(Is.UV));
					const FVector3f* There = Painted.Find(FIntPoint(FMath::FloorToInt32(Reads.X * float(Map.Size().X)), FMath::FloorToInt32(Reads.Y * float(Map.Size().Y))));
					Num += There && FVector3f::Dist(*There, Between(Is.Rest)) < Map.TexelWide() ? 0 : 1;
					++OutShown;
				}
			}
			return Num;
		}
	};

	/** The map of the film on a mesh whose materials, and whose left and right, have the same places in the texture: a page for each. */
	void Pages(FSomaLiquidStage& On)
	{
		constexpr float Texel = 0.18f;
		int32 Shown = 0;
		// (as Epic's mannequins are made)
		FSheets Shares;
		for (const int32 Slot : { 0, 1 })
		{
			Shares.Add(Slot, false);
			Shares.Add(Slot, true);
		}
		FSomaWetMapGpu Four;
		const bool bFour = Four.Lay(Shares.Is, Texel);
		const int32 Wrong = Shares.Wrong(Four, Shown);
		On.Finds(bFour && Four.NumPages() == 4 && Four.Slots() == TArray<int32>({ 0, 1 }) && Four.Doubled() == 0.f && Wrong == 0 && Shown == 4 * 128 * 3 && !FSomaWetMapGpu().Lay(Shares.Is, Texel, false),
			FString::Printf(TEXT("two materials, each on a left and a right, all with one place in the texture: a map of %d pages, %d by %d, in which %d of %d places read another's film"), Four.NumPages(), Four.Size().X, Four.Size().Y, Wrong, Shown));
		// (four pages of the widest are more than a map may have)
		FSomaWetMapGpu Fine;
		const bool bFine = Fine.Lay(Shares.Is, 0.02f);
		const int32 Off4 = Shares.Wrong(Fine, Shown);
		On.Finds(bFine && Fine.NumPages() == 4 && Fine.Size() == FIntPoint(4096, 1024) && Off4 == 0 && Shown == 4 * 128 * 3,
			FString::Printf(TEXT("asked for finer than there is room for, all its pages are made coarser: %d of them, %d by %d, with %d of %d places wrong"), Fine.NumPages(), Fine.Size().X, Fine.Size().Y, Off4, Shown));
		// (a head's teeth, and an arm that has a place of its own beside the rest)
		FSheets Head;
		Head.Add(3, false, 40.0, FVector2f::ZeroVector, 0.45);
		Head.Add(1, false, 8.0, FVector2f::ZeroVector, 0.45);
		Head.Add(2, true, 20.0, FVector2f(0.5f, 0.5f), 0.4);
		FSomaWetMapGpu One;
		const bool bOne = One.Lay(Head.Is, Texel);
		const int32 Off = Head.Wrong(One, Shown);
		On.Finds(bOne && One.NumPages() == 1 && One.Slots() == TArray<int32>({ 2, 3 }) && One.PageOf(3, true) == FVector4f(0.f, 0.f, 1.f, 1.f) && Off == 0 && Shown == 2 * 128 * 3,
			FString::Printf(TEXT("what has a place of its own shares a page, and something small whose place is taken gets none: %d page, %d by %d, for %d of 3 materials, with %d of %d places wrong"), One.NumPages(), One.Size().X, One.Size().Y, One.Slots().Num(),
				Off, Shown));
	}

	/** A mesh of flat sides, each with corners of its own that face the way that it does, as a mesh with hard edges is made. */
	struct FSides
	{
		FSomaWetMapMesh Is;
		/** For each corner: how much of it the second of two bones moves. */
		TArray<float> OfSecond;
		int32 Num = 0;

		/** A side from one of its corners along two ways, as long as these are, in steps of 1.5 cm. One bone moves it up to 20 cm, a second one from 28 cm on, and between these both do; or the first one all of it. */
		void Add(const FVector3f& From, const FVector3f& Along, const FVector3f& Up, const FVector3f& Faces, bool bByFirst = false)
		{
			const int32 Across = FMath::RoundToInt32(Along.Size() / 1.5f), High = FMath::RoundToInt32(Up.Size() / 1.5f);
			const uint32 First = uint32(Is.Rest.Num());
			// (each has a place of its own in the texture: one of twelve)
			const FVector2f Own(0.02f + 0.25f * float(Num % 4), 0.02f + 0.33f * float(Num / 4));
			++Num;
			for (int32 i = 0; i < (Across + 1) * (High + 1); ++i)
			{
				const FVector2f In(float(i % (Across + 1)) / float(Across), float(i / (Across + 1)) / float(High));
				Is.Rest.Add(From + Along * In.X + Up * In.Y);
				Is.Faces.Add(Faces);
				Is.UV.Add(Own + In * FVector2f(0.21f, 0.29f));
				Is.Mirrored.Add(false);
				Is.Places.Add({ 0, false, Is.UV.Last(), Is.Rest.Last() });
				OfSecond.Add(bByFirst ? 0.f : FMath::Clamp((Is.Rest.Last().Z - 20.f) / 8.f, 0.f, 1.f));
			}
			for (int32 i = 0; i < Across * High; ++i)
			{
				const uint32 A = First + uint32(i / Across * (Across + 1) + i % Across), B = A + 1, C = A + uint32(Across) + 1, D = C + 1;
				// (Their corners go round so that they are seen from the side that they face.)
				if (((Up ^ Along) | Faces) > 0.f)
				{
					Is.Triangles.Append({ A, B, C, B, D, C });
				}
				else
				{
					Is.Triangles.Append({ A, C, B, B, C, D });
				}
				Is.SlotOf.Append({ 0, 0 });
			}
		}

		/** A beam with six of them, 12 cm wide and 48 high. Out: 1, or -1 for the inside of one. */
		void AddBeam(float Out) { AddBox(Out, FVector3f(-6.f, -6.f, 0.f), FVector3f(12.f, 12.f, 48.f), false); }

		void AddBox(float Out, const FVector3f& Corner, const FVector3f& Size, bool bByFirst)
		{
			const FVector3f X(Size.X, 0.f, 0.f), Y(0.f, Size.Y, 0.f), Z(0.f, 0.f, Size.Z);
			Add(Corner, Y, Z, FVector3f(-Out, 0.f, 0.f), bByFirst);
			Add(Corner + X, Y, Z, FVector3f(Out, 0.f, 0.f), bByFirst);
			Add(Corner, X, Z, FVector3f(0.f, -Out, 0.f), bByFirst);
			Add(Corner + Y, X, Z, FVector3f(0.f, Out, 0.f), bByFirst);
			Add(Corner, X, Y, FVector3f(0.f, 0.f, -Out), bByFirst);
			Add(Corner + Z, X, Y, FVector3f(0.f, 0.f, Out), bByFirst);
		}

		/** The thick coat on it. */
		TSharedPtr<const FSomaThickCoatLay, ESPMode::ThreadSafe> Coat() const
		{
			FSomaThickCoatMesh Of;
			Of.Is = MakeShared<const FSomaWetMapMesh, ESPMode::ThreadSafe>(Is);
			Of.Along.Init(FVector3f::DownVector, 2);
			for (const float Second : OfSecond)
			{
				Of.Moves.Add({ uint16(Second > 0.5f ? 1 : 0), uint16(Second > 0.5f ? 0 : 1), FMath::Max(Second, 1.f - Second) });
			}
			Of.Drawn.Add({ Is.Rest, Is.Faces, Is.Triangles, Of.Moves });
			FSomaWetMapGpu Film;
			return Film.Lay(Is, 0.2f) ? FSomaThickCoatLay::Make(Of, Film, 0.7f, 0.6f) : nullptr;
		}

		/**
		 * How far a coat 1 cm thick parts where corners of several sides lie in one place, at the most, with the second bone turned (Bent). OutOwn: how far it would if each corner went the way that it faces; OutLeast: how far it stands out over each of the sides that meet there, at the least.
		 */
		float Parts(const FSomaThickCoatLay& Lay, const FQuat4f& Bent, float& OutOwn, float& OutLeast) const
		{
			TArray<FMatrix44f> Turns;
			for (const int32 Bone : Lay.Bones)
			{
				Turns.Add(Bone == 1 ? FMatrix44f(Bent.ToMatrix()) : FMatrix44f::Identity);
			}
			TArray<FVector3f> Faces, Goes;
			for (int32 v = 0; v < Is.Rest.Num(); ++v)
			{
				Faces.Add(FMath::Lerp(Is.Faces[v], Bent.RotateVector(Is.Faces[v]), OfSecond[v]).GetSafeNormal());
				const FVector4f Way = Lay.Creased(Is.Rest[v], Is.Faces[v], Is.UV[v], Turns);
				Goes.Add(Way.W > 0.f ? FVector3f(Way) * Way.W : Faces[v]);
			}
			float Most = 0.f;
			OutOwn = 0.f;
			OutLeast = 1.f;
			for (int32 v = 0; v < Is.Rest.Num(); ++v)
			{
				for (int32 w = v + 1; w < Is.Rest.Num(); ++w)
				{
					if (Is.Rest[v].Equals(Is.Rest[w], 0.001f))
					{
						Most = FMath::Max(Most, FVector3f::Dist(Goes[v], Goes[w]));
						OutOwn = FMath::Max(OutOwn, FVector3f::Dist(Faces[v], Faces[w]));
						OutLeast = FMath::Min3(OutLeast, Goes[v] | Faces[v], Goes[w] | Faces[w]);
					}
				}
			}
			return Most;
		}
	};

	/**
	 * A strip of cloth as a garment has it once its triangles have been made fewer: two layers 5 mm apart, 9 cm wide and 36 long, that have their rim in common, a place every 1.5 cm. Each layer has its own part of the texture. At the rim the ways that its vertices face are of three kinds, one after the
	 * other: out from the cloth; that of the one layer for both, so that the other layer's vertices face into their own triangles; and that of each layer, so that they face away from each other.
	 */
	struct FStrip
	{
		FSomaWetMapMesh Is;
		TArray<FVector4f> Tangents;
		static constexpr int32 Across = 7, Long = 25;

		static bool IsRim(int32 i) { return i % Across == 0 || i % Across == Across - 1 || i / Across == 0 || i / Across == Long - 1; }

		/**
		 * bUnfolded: the layers lie in the texture as if they had been folded apart at one of their long sides. Every vertex is right on a step of 1/4096 of the texture there, which is how finely FSomaThickCoatLay::CreaseTold tells where it is, and at that side the two of each place are one such step apart.
		 */
		explicit FStrip(bool bUnfolded = false)
		{
			for (const float Side : { 1.f, -1.f })
			{
				const uint32 First = uint32(Is.Rest.Num());
				for (int32 i = 0; i < Across * Long; ++i)
				{
					const FVector2f In(float(i % Across) / float(Across - 1), float(i / Across) / float(Long - 1));
					const FVector3f Out = FVector3f(i % Across == 0 ? -1.f : i % Across == Across - 1 ? 1.f : 0.f, i / Across == 0 ? -1.f : i / Across == Long - 1 ? 1.f : 0.f, 0.f).GetSafeNormal();
					const int32 Kind = IsRim(i) ? (i / Across + i % Across) % 3 : -1;
					Is.Rest.Emplace(9.f * In.X, 36.f * In.Y, IsRim(i) ? 0.f : 0.25f * Side);
					Is.Faces.Add(Kind == 0 ? Out : Kind == 1 ? FVector3f::UpVector : FVector3f(0.f, 0.f, Side));
					Is.UV.Add(bUnfolded ? FVector2f(float(Side > 0.f ? 100 + 300 * (i % Across) : 3701 - 300 * (i % Across)), float(100 + 160 * (i / Across))) / 4096.f
						: FVector2f(Side > 0.f ? 0.02f : 0.52f, 0.02f) + FVector2f(In.X, In.Y) * FVector2f(0.44f, 0.96f));
					Is.Mirrored.Add(Side < 0.f);
					Is.Places.Add({ 0, Side < 0.f, Is.UV.Last(), Is.Rest.Last() });
					// (as the engine makes them: along the texture's first axis, square to the way that the vertex faces)
					FVector3f X, Y;
					Is.Faces.Last().FindBestAxisVectors(X, Y);
					Tangents.Emplace(FMath::Abs(Is.Faces.Last().X) < 0.9f ? (FVector3f::ForwardVector - Is.Faces.Last() * Is.Faces.Last().X).GetSafeNormal() : Y, Side);
				}
				for (int32 i = 0; i < (Across - 1) * (Long - 1); ++i)
				{
					const uint32 A = First + uint32(i / (Across - 1) * Across + i % (Across - 1)), B = A + 1, C = A + uint32(Across), D = C + 1;
					if (Side > 0.f)
					{
						Is.Triangles.Append({ A, C, B, B, C, D });
					}
					else
					{
						Is.Triangles.Append({ A, B, C, B, D, C });
					}
					Is.SlotOf.Append({ 0, 0 });
				}
			}
		}

		TSharedPtr<const FSomaThickCoatLay, ESPMode::ThreadSafe> Coat() const
		{
			FSomaThickCoatMesh Of;
			Of.Is = MakeShared<const FSomaWetMapMesh, ESPMode::ThreadSafe>(Is);
			Of.Drawn.Add({ Is.Rest, Is.Faces, Is.Triangles, {}, Tangents, Is.UV });
			FSomaWetMapGpu Film;
			return Film.Lay(Is, 0.2f) ? FSomaThickCoatLay::Make(Of, Film, 0.7f, 0.6f) : nullptr;
		}

		/**
		 * How far a coat 1 cm thick parts at the most as the cloth hangs twisted and bent, each place of it turned in another way. OutLeast: how far it stands out over the triangle that it stands out over least; OutRim: how far it reaches past the rim at the least. Lay: null for what comes of the ways that
		 * the vertices face.
		 */
		float Parts(const FSomaThickCoatLay* Lay, float& OutLeast, float& OutRim) const
		{
			TArray<FVector3f> Goes, Made;
			for (int32 v = 0; v < Is.Rest.Num(); ++v)
			{
				const FQuat4f Turned = FQuat4f(FVector3f(1.f, 0.f, 0.f), 0.05f * Is.Rest[v].Y) * FQuat4f(FVector3f(0.f, 1.f, 0.f), 0.03f * Is.Rest[v].Y + 0.1f * Is.Rest[v].X);
				const FVector3f N = Turned.RotateVector(Is.Faces[v]), X = Turned.RotateVector(FVector3f(Tangents[v])), Y = (N ^ X) * Tangents[v].W;
				const FVector4f Way = Lay ? Lay->Creased(Is.Rest[v], Is.Faces[v], Is.UV[v], {}) : FVector4f(0.f, 0.f, 0.f, 0.f);
				Goes.Add(Way.W < 0.f ? (X * Way.X + Y * Way.Y + N * Way.Z) * -Way.W : N);
				Made.Add(Turned.UnrotateVector(Goes.Last()));
			}
			OutLeast = OutRim = 1.f;
			for (int32 i = 0; i + 2 < Is.Triangles.Num(); i += 3)
			{
				const FVector3f &A = Is.Rest[Is.Triangles[i]], &B = Is.Rest[Is.Triangles[i + 1]], &C = Is.Rest[Is.Triangles[i + 2]], Side = ((C - A) ^ (B - A)).GetSafeNormal();
				for (int32 k = 0; k < 3; ++k)
				{
					OutLeast = FMath::Min(OutLeast, Made[Is.Triangles[i + k]] | Side);
				}
			}
			float Most = 0.f;
			for (int32 v = 0; v < Across * Long; ++v)
			{
				const FVector3f Out = (Is.Rest[v] - FVector3f(FMath::Clamp(Is.Rest[v].X, 1.5f, 7.5f), FMath::Clamp(Is.Rest[v].Y, 1.5f, 34.5f), 0.f)).GetSafeNormal();
				if (IsRim(v))
				{
					Most = FMath::Max(Most, FVector3f::Dist(Goes[v], Goes[v + Across * Long]));
					OutRim = FMath::Min3(OutRim, Made[v] | Out, Made[v + Across * Long] | Out);
				}
			}
			return Most;
		}
	};

	/** The thick coat where a mesh has hard edges, bent as a limb is, and on a cloth: it doesn't part there. */
	void Creases(FSomaLiquidStage& On)
	{
		const FQuat4f Bent(FVector3f::RightVector, FMath::DegreesToRadians(70.f));
		FSides Beam, Inside, Round, Sheet, Two;
		Beam.AddBeam(1.f);
		Inside.AddBeam(-1.f);
		Round.AddBeam(1.f);
		for (int32 v = 0; v < Round.Is.Rest.Num(); ++v)
		{
			// (the corners that lie in one place all face the same way)
			const FVector3f& P = Round.Is.Rest[v];
			const auto Side = [](float At, float Low, float High) { return At <= Low ? -1.f : At >= High ? 1.f : 0.f; };
			Round.Is.Faces[v] = FVector3f(Side(P.X, -6.f, 6.f), Side(P.Y, -6.f, 6.f), Side(P.Z, 0.f, 48.f)).GetSafeNormal();
		}
		Sheet.Add(FVector3f::ZeroVector, FVector3f(0.f, 12.f, 0.f), FVector3f(0.f, 0.f, 48.f), FVector3f::ForwardVector);
		Sheet.Add(FVector3f::ZeroVector, FVector3f(0.f, 12.f, 0.f), FVector3f(0.f, 0.f, 48.f), FVector3f::BackwardVector);
		// (a second piece a millimetre off the beam's sides, where the second bone moves the beam and the first one this)
		Two.AddBeam(1.f);
		Two.AddBox(1.f, FVector3f(-6.1f, -6.1f, 30.f), FVector3f(12.2f, 12.2f, 12.f), true);
		const FStrip Strip, Unfolded(true);
		const TSharedPtr<const FSomaThickCoatLay, ESPMode::ThreadSafe> OnBeam = Beam.Coat(), In = Inside.Coat(), OnRound = Round.Coat(), OnSheet = Sheet.Coat(), OnTwo = Two.Coat(), OnStrip = Strip.Coat(), OnUnfolded = Unfolded.Coat();
		if (!OnBeam || !In || !OnRound || !OnSheet || !OnTwo || !OnStrip || !OnUnfolded)
		{
			On.Finds(false, TEXT("a beam, a sheet and a strip of cloth can have a thick coat"));
			return;
		}
		// (four edges of 48 cm and eight of 12, with a corner every 1.5 cm; and at either end three of them have each of their four last ones between them)
		constexpr int32 Places = 4 * 33 + 8 * 9 - 2 * 8;
		constexpr int32 PlacesOfTwo = Places + 4 * 9 + 8 * 9 - 2 * 8;
		float Own = 0.f, Thin = 0.f, InOwn = 0.f, InThin = 0.f, TwoOwn = 0.f, TwoThin = 0.f;
		const float Parts = Beam.Parts(*OnBeam, Bent, Own, Thin), InParts = Inside.Parts(*In, Bent, InOwn, InThin), TwoParts = Two.Parts(*OnTwo, Bent, TwoOwn, TwoThin);
		On.Finds(OnBeam->NumCreases == Places && Parts < 0.001f && Own > 1.4f && Thin > 0.5f, FString::Printf(TEXT("a beam with hard edges, bent by 70 degrees, has a thick coat that parts nowhere: at the %d places where its sides meet by %.4f cm for each cm of thickness at the most (each corner in the way that it faces: %.2f), and it stands out by %.2f there at the least"),
			OnBeam->NumCreases, Parts, Own, Thin));
		On.Finds(In->NumCreases == Places && InParts < 0.001f && InThin > 0.8f, FString::Printf(TEXT("where the sides meet in a hollow the coat has no dent: turned inside out the same beam has it stand out by %.2f there at the least, and it parts by %.4f"), InThin, InParts));
		On.Finds(OnTwo->NumCreases == PlacesOfTwo && TwoParts < 0.001f && TwoThin > 0.5f, FString::Printf(TEXT("a crease turns with the bones of its own piece of the mesh and not with those of a piece beside it: at %d places of a beam and of a second one close round it, which only one of the two bones moves, the coat parts by %.4f and stands out by %.2f at the least"),
			OnTwo->NumCreases, TwoParts, TwoThin));
		On.Finds(OnRound->NumCreases == 0, FString::Printf(TEXT("a beam whose corners face the same way in each place has no creases (%d)"), OnRound->NumCreases));
		// (A sheet without a thickness has two sides that lie in one place. Its coat goes round its edge, and elsewhere each side has its own.)
		constexpr int32 PlacesRound = 2 * (9 + 33) - 4;
		int32 Ways = 0, Outward = 0;
		for (int32 v = 0; v < Sheet.Is.Rest.Num(); ++v)
		{
			const FVector3f& P = Sheet.Is.Rest[v];
			const FVector4f Way = OnSheet->Creased(P, Sheet.Is.Faces[v], Sheet.Is.UV[v], TArray<FMatrix44f>({ FMatrix44f::Identity, FMatrix44f::Identity }));
			const FVector3f Out = FVector3f(0.f, P.Y - FMath::Clamp(P.Y, 1.5f, 10.5f), P.Z - FMath::Clamp(P.Z, 1.5f, 46.5f)).GetSafeNormal();
			Ways += Way.W != 0.f ? 1 : 0;
			Outward += Way.W > 0.95f && (FVector3f(Way) | Out) > 0.95f ? 1 : 0;
		}
		On.Finds(OnSheet->NumCreases == PlacesRound && Ways == 2 * PlacesRound && Outward == Ways, FString::Printf(TEXT("the coat on a sheet without a thickness goes round its edge: at %d places of %d there both sides' corners go outward (%d of %d), and between them each side has a coat of its own"), OnSheet->NumCreases, PlacesRound, Outward, Ways));
		float Least = 0.f, Past = 0.f, OwnLeast = 0.f, OwnPast = 0.f;
		const float Opens = Strip.Parts(OnStrip.Get(), Least, Past), OwnOpens = Strip.Parts(nullptr, OwnLeast, OwnPast);
		On.Finds(!OnStrip->bCreasesByBones && Opens < 0.001f && OwnOpens > 1.9f && Least > -0.05f && OwnLeast < -0.9f && Past > 0.8f, FString::Printf(TEXT("a strip of cloth whose layers face any way at its rim, hanging twisted, has a coat that parts nowhere and lies on both: at %d places of the rim by %.4f cm for each cm of thickness at the most (each corner in the way that it faces: %.2f), %.2f ")
			TEXT("over the triangle that it stands out over least (%.2f), and it reaches past the rim by %.2f at the least"), OnStrip->NumCreases, Opens, OwnOpens, Least, OwnLeast, Past));
		const float Seam = Unfolded.Parts(OnUnfolded.Get(), Least, Past);
		On.Finds(!OnUnfolded->bCreasesByBones && Seam < 0.001f && Least > -0.05f && Past > 0.8f, FString::Printf(TEXT("the same strip with its layers beside each other in the texture: where two vertices of a place are only 1/4096 of it apart, each has its own way and not the other one's (the coat parts by %.4f cm for each cm, lies over the triangle that it stands out over least by %.2f, and reaches past the rim by %.2f)"),
			Seam, Least, Past));
	}

	/** What liquids there are, that each has its materials, and that those read the numbers that they are to, which ones that an older -run=SomaLiquidLooks made may not. */
	void Materials(FSomaLiquidStage& On)
	{
		int32 Named = 0, Dressed = 0, Presets = 0;
		const UEnum* All = StaticEnum<ESomaLiquidPreset>();
		for (int32 i = 0; i < All->NumEnums() - 1; ++i)
		{
			const ESomaLiquidPreset Which = ESomaLiquidPreset(All->GetValueByIndex(i));
			if (Which == ESomaLiquidPreset::ByThickness || Which == ESomaLiquidPreset::Custom)
			{
				continue;
			}
			++Presets;
			const FSomaLiquid Is = USomaLiquids::Preset(Which);
			FSomaLiquid Same;
			Named += USomaLiquids::PresetByName(All->GetNameStringByIndex(i), Same) && Same.Name == Is.Name && !Is.Name.IsNone();
			Dressed += USomaLiquidMaterials::MakeMaterial(GetTransientPackage(), ESomaLiquidSurface::Loose, Is.Look) && USomaLiquidMaterials::MakeMaterial(GetTransientPackage(), ESomaLiquidSurface::Pool, Is.Look);
		}
		On.Finds(Presets >= 11 && Named == Presets && Dressed == Presets, FString::Printf(TEXT("%d liquids of the plugin's own: %d found by their names, %d with materials"), Presets, Named, Dressed));

		// The metals can mirror the plugin's dark hall. (Each reads its numbers, as that collection of them is now. One that was made before there was a hall, and has come back with somebody's branch, looks right wherever the engine has mirrors.)
		FString Blind;
		const UMaterialParameterCollection* const Hall = USomaLiquidHall::Collection();
		for (const TPair<const TCHAR*, ESomaLiquidSurface>& Each : { TPair<const TCHAR*, ESomaLiquidSurface>(TEXT("Metal"), ESomaLiquidSurface::Metal), TPair<const TCHAR*, ESomaLiquidSurface>(TEXT("MetalPool"), ESomaLiquidSurface::MetalPool),
			TPair<const TCHAR*, ESomaLiquidSurface>(TEXT("WornMetal"), ESomaLiquidSurface::WornMetal) })
		{
			const UMaterialInterface* const Base = USomaLiquidMaterials::BaseMaterial(Each.Value);
			if (!Hall || !Base || !Base->GetCachedExpressionData().ParameterCollectionInfos.ContainsByPredicate([Hall](const FMaterialParameterCollectionInfo& Reads) { return Reads.ParameterCollection == Hall && Reads.StateId == Hall->StateId; }))
			{
				Blind += FString::Printf(TEXT(" %s"), Each.Key);
			}
		}
		On.Finds(Blind.IsEmpty(), Hall ? FString::Printf(TEXT("the metals can mirror a dark hall where the engine has no mirrors%s%s"), Blind.IsEmpty() ? TEXT("") : TEXT("; these can't, make them again (-run=SomaLiquidLooks -Only=...):"), *Blind)
			: FString(TEXT("the numbers of the metals' dark hall are there (MPC_SomaLiquidHall)")));

		// Several liquids drawn as one (Mixed, and TwinMixed in mirrors): their materials read each look out of a table, in which a number's place goes by its turn among the properties of FSomaLiquidLook. A new property moves all that come after it there, and a material
		// that was made before reads others in their place and says nothing. (From 2026-12-26 to 2026-12-28 mirrors drew the sheen of such liquids by Gleam in place of SheenOwn.)
		int32 Reads = 0;
		FString Astray;
		for (const ESomaLiquidSurface Each : { ESomaLiquidSurface::Mixed, ESomaLiquidSurface::TwinMixed })
		{
			TArray<const UMaterialExpressionCustom*> Nodes;
			if (const UMaterialInterface* const Base = USomaLiquidMaterials::BaseMaterial(Each))
			{
				Base->GetMaterial()->GetAllExpressionsOfType(Nodes);
			}
			Astray += Nodes.IsEmpty() ? TEXT(" all of one that isn't there") : TEXT("");
			for (const UMaterialExpressionCustom* const Node : Nodes)
			{
				for (const FCustomInput& Number : Node->Inputs)
				{
					// (a texel of the table is read by a node of its own, and a mask takes the number or the colour out of that)
					const UMaterialExpressionComponentMask* const Mask = Cast<UMaterialExpressionComponentMask>(Number.Input.Expression);
					const UMaterialExpressionCustom* const Loads = Mask ? Cast<UMaterialExpressionCustom>(Mask->Input.Expression) : nullptr;
					if (int32 Texel = 0, Part = 0; Loads && USomaLiquidMaterials::PlaceOf(Number.InputName, Texel, Part))
					{
						const bool Takes[] = { bool(Mask->R), bool(Mask->G), bool(Mask->B), bool(Mask->A) };
						++Reads;
						Astray += Takes[Part] && Loads->Code.Contains(FString::Printf(TEXT("int3(%d,"), Texel)) ? FString() : FString::Printf(TEXT(" %s in %s"), *Number.InputName.ToString(), *Node->Material->GetName());
					}
				}
			}
		}
		On.Finds(Reads > 0 && Astray.IsEmpty(), FString::Printf(TEXT("the materials of several liquids drawn as one read %d numbers of a look at their places in the table%s%s"), Reads, Astray.IsEmpty() ? TEXT("") : TEXT("; all but these, make them again (-run=SomaLiquidLooks):"), *Astray));

		// A column that takes on a second look reads each number of a look twice, once for each (ColumnTwoLooks). Of one that was made before a number was added to FSomaLiquidLook, or that isn't there, some have no second.
		const auto Named2 = [](const ESomaLiquidSurface Of)
		{
			TSet<FName> Out;
			TArray<FMaterialParameterInfo> Numbers, Colours;
			TArray<FGuid> Not;
			if (const UMaterialInterface* const Base = USomaLiquidMaterials::BaseMaterial(Of))
			{
				Base->GetAllScalarParameterInfo(Numbers, Not);
				Base->GetAllVectorParameterInfo(Colours, Not);
			}
			for (const FMaterialParameterInfo& Each : Numbers)
			{
				Out.Add(Each.Name);
			}
			for (const FMaterialParameterInfo& Each : Colours)
			{
				Out.Add(Each.Name);
			}
			return Out;
		};
		const TSet<FName> InBoth = Named2(ESomaLiquidSurface::ColumnTwoLooks);
		int32 Twice = 0;
		FString Once;
		for (const FName Each : Named2(ESomaLiquidSurface::Column))
		{
			if (FSomaLiquidLook::StaticStruct()->FindPropertyByName(Each))
			{
				const bool bHas = InBoth.Contains(FName(*(TEXT("Second") + Each.ToString())));
				Twice += bHas ? 1 : 0;
				Once += bHas ? FString() : TEXT(" ") + Each.ToString();
			}
		}
		On.Finds(Twice > 0 && Once.IsEmpty(), FString::Printf(TEXT("a column with a second look reads %d numbers of a look for both%s%s"), Twice, Once.IsEmpty() ? TEXT("") : TEXT("; all but these, make its material again (-run=SomaLiquidLooks -Only=ColumnTwoLooks):"), *Once));
	}

	/** A thin film of a dark liquid: it is seen into further, the thinner it is to look, and the patches of its sheen cover as much as they are told to, however thin it is. */
	void Films(FSomaLiquidStage& On)
	{
		const FSomaLiquidLook Oil = USomaLiquids::PresetAsItComes(ESomaLiquidPreset::Oil).Look;
		const FSomaFilmSheen Shimmers(0.7f);
		const FSomaLiquidLook Same = USomaLiquids::LookOfFilm(Oil, 0.5f, 0.f, FSomaFilmSheen()), Thin = USomaLiquids::LookOfFilm(Oil, 0.5f, 0.1f, FSomaFilmSheen()), Both = USomaLiquids::LookOfFilm(Oil, 0.5f, 0.1f, Shimmers);
		On.Finds(Same.PoolSeenIntoShallow == Oil.PoolSeenIntoShallow && Same.PoolCoversShallow == Oil.PoolCoversShallow && FMath::IsNearlyEqual(Thin.PoolSeenIntoShallow, 5.f * Oil.PoolSeenIntoShallow, 0.01f) && Thin.PoolCoversShallow < 0.3f * Oil.PoolCoversShallow,
			FString::Printf(TEXT("5 mm of oil that are to look like 1 mm are seen into %.1f cm in place of %.1f, and hide %.3f of the floor in place of %.3f"), Thin.PoolSeenIntoShallow, Same.PoolSeenIntoShallow, Thin.PoolCoversShallow, Same.PoolCoversShallow));
		On.Finds(Both.PoolSeenIntoShallow == Thin.PoolSeenIntoShallow && Both.PoolCoversShallow == Shimmers.Covers && Both.PoolColour == Shimmers.Shade && Both.PoolRimColour == Shimmers.OtherShade && Both.CoatColour == Oil.CoatColour,
			TEXT("with a sheen its patches cover as much as they were told to, in the two shades, however thin the film looks, and the coat on skin is the oil's own"));

		// A film on a floor is drawn so, and drawn anew when its sheen changes: its patches are in its texture coordinates.
		AStaticMeshActor* const Floor = On.Block(FVector(600.0, -800.0, 15.0), FVector(200.0, 200.0, 10.0), false);
		USomaLiquidComponent* const Film = USomaLiquidComponent::Spill(Floor, FVector(600.0, -800.0, 20.0), FRotator::ZeroRotator, FVector2D(60.0, 60.0), ESomaLiquidPreset::Oil);
		const auto Reads = [Film](float& OutCovers, double& OutApart)
		{
			UProceduralMeshComponent* const Drawn = Film ? Film->GetDrawnSurface() : nullptr;
			const UMaterialInstanceDynamic* const In = Drawn ? Cast<UMaterialInstanceDynamic>(Drawn->GetMaterial(0)) : nullptr;
			const FProcMeshSection* const Section = Drawn ? Drawn->GetProcMeshSection(0) : nullptr;
			OutCovers = -1.f;
			OutApart = Section && Section->ProcVertexBuffer.Num() > 1 ? Section->ProcVertexBuffer[1].UV0.X - Section->ProcVertexBuffer[0].UV0.X : -1.0;
			return In && In->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("PoolCovers")), OutCovers);
		};
		float Clear = -1.f, Patched = -1.f, Again = -1.f;
		double Apart = -1.0, Finer = -1.0, As = -1.0;
		if (Film)
		{
			Film->LooksThick = 0.08f;
			On.Go(0.2);
			Reads(Clear, Apart);
			Film->Sheen = Shimmers;
			On.Go(0.2);
			Reads(Patched, Finer);
			Film->Sheen = FSomaFilmSheen();
			On.Go(0.2);
			Reads(Again, As);
		}
		On.Finds(Clear >= 0.f && Clear < 0.05f && FMath::IsNearlyEqual(Patched, 0.7f, 0.001f) && Again == Clear && Apart > 0.0 && FMath::IsNearlyEqual(Finer, 2.5 * Apart, 0.01 * Apart) && FMath::IsNearlyEqual(As, Apart, 0.01 * Apart),
			FString::Printf(TEXT("a film on a floor hides %.3f of it, %.3f once it is to shimmer, with its pattern %.2f times as fine, and %.3f as before without that"), Clear, Patched, Apart > 0.0 ? Finer / Apart : 0.0, Again));
		if (Film)
		{
			Film->DestroyComponent();
		}
		Floor->Destroy();
	}

	/** Drops that no liquid can have, each put to a little water that lies on a floor: none of them is taken in, and the water goes on as before. */
	void Wild(FSomaLiquidStage& On)
	{
		FSomaLiquidStage In(TEXT("SomaLiquidWild"));
		In.Block(FVector(0.0, 0.0, -25.0), FVector(3000.0, 3000.0, 50.0));
		USomaFluidComponent* Loose = USomaFluidComponent::Of(In.World);
		const int32 Water = Loose ? Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water)) : INDEX_NONE;
		if (Water == INDEX_NONE)
		{
			On.Finds(false, TEXT("there is no loose liquid to put wild drops to"));
			return;
		}
		Loose->Pour(Water, FVector(0.0, 0.0, 30.0), FVector::ZeroVector, 100.f);
		In.Go(0.5);
		const int32 Had = Loose->GetNumParticles();
		const double None = std::numeric_limits<double>::quiet_NaN(), Endless = std::numeric_limits<double>::infinity();
		const struct
		{
			const TCHAR* What;
			FVector At, Goes;
		} Each[] =
		{
			{ TEXT("a place that is no number"), FVector(None, 0.0, 50.0), FVector::ZeroVector },
			{ TEXT("a place without an end"), FVector(0.0, Endless, 50.0), FVector::ZeroVector },
			{ TEXT("a place ten million kilometres off"), FVector(1.e12, 0.0, 50.0), FVector::ZeroVector },
			{ TEXT("a speed that is no number"), FVector(0.0, 0.0, 50.0), FVector(0.0, None, 0.0) },
			{ TEXT("a speed without an end"), FVector(0.0, 0.0, 50.0), FVector(0.0, 0.0, Endless) },
			{ TEXT("a speed of ten million kilometres a second"), FVector(0.0, 0.0, 50.0), FVector(1.e12, 1.e12, 1.e12) },
		};
		for (const auto& One : Each)
		{
			const double Began = FPlatformTime::Seconds();
			const bool bTaken = Loose->AddParticle(Water, One.At, One.Goes);
			In.Go(0.5);
			const double Took = FPlatformTime::Seconds() - Began;
			On.Finds(!bTaken && Loose->GetNumParticles() == Had && Took < 5.0, FString::Printf(TEXT("a drop with %s is %s: %d particles before it, and %d half a second after (which took %.2f s)"), One.What, bTaken ? TEXT("taken in") : TEXT("not taken in"), Had, Loose->GetNumParticles(), Took));
		}
	}

	/** How fast waves go over pools whose speed nobody has set: as real ones do in water so deep. And a thick liquid, in which none run, closes a dent slowly, but closes it. */
	void Waves(FSomaLiquidStage& On)
	{
		FSomaLiquidStage In(TEXT("SomaLiquidWaves"));
		struct FTried
		{
			USomaLiquidComponent* Pool = nullptr;
			FVector At;
			// (when the ring stood highest, and how high, at each of two places: 60 and 160 cm from where it began)
			double When[2] = { 0.0, 0.0 }, High[2] = { 0.0, 0.0 }, Dent = 0.0;
			double GetPace() const { return 100.0 / FMath::Max(When[1] - When[0], 0.001); }
		};
		TArray<FTried> All;
		const auto Pools = [&](ESomaLiquidPreset Of, float Deep, float Told)
		{
			FTried& Its = All.AddDefaulted_GetRef();
			Its.At = FVector(0.0, 600.0 * double(All.Num()), 200.0);
			Its.Pool = USomaLiquidComponent::Pour(In.Block(Its.At - FVector(0.0, 0.0, 60.0), FVector(1.0), false), Its.At, 0.f, FVector2D(240.0, 240.0), Deep);
			Its.Pool->Preset = Of;
			if (Told > 0.f)
			{
				Its.Pool->WaveSpeed = Told;
			}
		};
		Pools(ESomaLiquidPreset::Water, 60.f, 0.f);
		Pools(ESomaLiquidPreset::Water, 5.f, 0.f);
		Pools(ESomaLiquidPreset::Water, 60.f, 200.f);
		Pools(ESomaLiquidPreset::Honey, 130.f, 0.f);
		In.Go(0.5);
		for (const FTried& Its : All)
		{
			Its.Pool->Disturb(Its.At, -4.f, 20.f);
		}
		for (int32 i = 1; i <= 150; ++i)
		{
			In.Go(1.0 / 60.0);
			for (FTried& Its : All)
			{
				const auto Stands = [&Its](double Far) { return double(Its.Pool->GetSurfaceHeight(Its.At + FVector(Far, 0.0, 0.0))) - Its.At.Z; };
				for (int32 n = 0; n < 2; ++n)
				{
					if (const double High = FMath::Abs(Stands(n == 0 ? 60.0 : 160.0)); High > Its.High[n])
					{
						Its.High[n] = High;
						Its.When[n] = double(i) / 60.0;
					}
				}
				Its.Dent = i == 60 ? -Stands(0.0) : Its.Dent;
			}
		}
		const double Deep = All[0].GetPace(), Shallow = All[1].GetPace(), Told = All[2].GetPace();
		On.Finds(Deep > 88.0 && Deep < 104.0 && Shallow > 58.0 && Shallow < 74.0 && Told > 180.0 && Told < 215.0,
			FString::Printf(TEXT("a ring runs at %.0f cm/s over water 60 cm deep and at %.0f where that is 5 cm deep, as real ones do (97 and 67), and at %.0f where a pool is told 200"), Deep, Shallow, Told));
		On.Finds(All[3].Dent > 1.0 && All[3].Dent < 2.6 && All[3].High[1] < 0.01, FString::Printf(TEXT("a dent of 4 cm in honey 130 cm deep is %.2f cm deep a second later, and no ring comes of it (%.4f cm 160 cm from there)"), All[3].Dent, All[3].High[1]));
	}

	/** Water that a pull draws round a place in the air (FSomaFluidPull): held by it, and drawn by it but loose (bHolds). And whether a few quick drops ask for more steps (USomaFluidComponent::MayBeQuick). */
	void Pulls(FSomaLiquidStage& On)
	{
		// (in a world of its own, for what lies about in the other)
		FSomaLiquidStage In(TEXT("SomaLiquidPulls"));
		In.Block(FVector(0.0, 0.0, -25.0), FVector(600.0, 600.0, 50.0));
		USomaFluidComponent* Loose = USomaFluidComponent::Of(In.World);
		Loose->ParticleSize = 0.8f;
		const int32 Water = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water));
		constexpr float Wide = 6.f;
		const FVector Up(0.0, 0.0, 100.0);
		const FBox About(Up - FVector(20.0), Up + FVector(20.0));
		FSomaFluidPull Pull;
		FSomaFluidPull::FRod& Rod = Pull.Rods.AddDefaulted_GetRef();
		Rod.A = Rod.B = FVector3f(Up);
		Rod.WideA = Rod.WideB = Wide;
		const int32 Number = Loose->AddPull(Pull);
		Loose->Pour(Water, Up, FVector::ZeroVector, 4.f / 3.f * UE_PI * Wide * Wide * Wide);
		const int32 Had = Loose->GetNumParticles();
		const auto Everything = [](const FVector&) { return true; };
		// How much of it is about the place still, and how far off that is on the whole.
		const auto Stays = [&](double& OutOff)
		{
			FVector Sum(0.0);
			int32 Num = 0;
			Loose->ForEachIn(About, [&](const FVector& At, uint8) { Sum += At; ++Num; });
			OutOff = FVector::Dist(Sum / FMath::Max(Num, 1), Up);
			return Num;
		};

		// 1. Held: it stays, whatever would take loose liquid away.
		In.Go(0.5);
		const int32 Drain = Loose->AddDrain(Up, FVector(15.0));
		Loose->DriesIn = 0.2f;
		In.Go(0.5);
		const int32 Cleared = Loose->ClearWhere(Water, Everything);
		double Off = 0.0;
		const int32 Held = Stays(Off);
		const float Has = Loose->GetPulled(Number), All = Had * Loose->GetParticleVolume();
		On.Finds(Held == Had && Loose->GetDrained() == 0 && Cleared == 0 && FMath::IsNearlyEqual(Has, All, 0.01f * All) && Off < 1.0,
			FString::Printf(TEXT("what a pull holds in the air stays, in a drain, while all else dries up, and told to go (%d of %d particles, %d down the drain, %d cleared; it says %.0f cm3 of %.0f), %.1f cm off the place"),
				Held, Had, Loose->GetDrained(), Cleared, Has, All, Off));

		// 2. Drawn as hard by a pull that holds nothing: it stays there too, but the pull has none of it, and gives none.
		Loose->RemoveDrain(Drain);
		Loose->DriesIn = 0.f;
		Pull.bHolds = false;
		const bool bSet = Loose->SetPull(Number, Pull);
		In.Go(0.5);
		Loose->TakePulled(Number, 0.5f * All);
		In.Go(0.5);
		const int32 Drawn = Stays(Off);
		FVector Middle(0.0);
		On.Finds(bSet && Drawn == Had && Off < 1.0 && Loose->GetPulled(Number, &Middle) == 0.f, FString::Printf(TEXT("a pull that holds nothing draws it as hard (%d of %d particles, %.1f cm off the place), and says that it has %.0f cm3"), Drawn, Had, Off, Loose->GetPulled(Number)));

		// 3. And it is loose liquid: cleared, dried up and taken by a drain as such.
		const int32 Upper = Loose->ClearWhere(Water, [&Up](const FVector& At) { return At.Z > Up.Z; }), Left = Loose->GetNumParticles();
		Loose->AddDrain(Up - FVector(0.0, 0.0, 5.0), FVector(20.0, 20.0, 5.0));
		In.Go(0.5);
		On.Finds(Upper > Had / 4 && Left == Had - Upper && Loose->GetDrained() > Left * 9 / 10 && Loose->GetNumParticles() + Loose->GetDrained() == Left,
			FString::Printf(TEXT("and it is loose liquid: %d of %d particles are cleared out of its upper half, and a drain under the place takes %d of the other %d"), Upper, Had, Loose->GetDrained(), Left));

		// Water that lies on a floor, and quick drops that come to it: a few of them don't have all of it go in shorter steps, which shows in how much of a long frame it goes on for.
		Loose->RemovePull(Number);
		Loose->Clear();
		Loose->Pour(Water, FVector(200.0, 0.0, 8.0), FVector::ZeroVector, 1500.f);
		const float Drop = Loose->GetParticleVolume();
		const auto Goes = [&](float MayBe, int32 Quick)
		{
			Loose->MayBeQuick = MayBe;
			In.Go(2.0);
			Loose->Pour(Water, FVector(200.0, 0.0, 60.0), FVector(0.0, 0.0, -400.0), Quick * Drop);
			// (three frames on, for a graphics chip has them among its particles only then. They are in the air still, and enough of them lie close to others to count.)
			In.Go(0.05);
			return Loose->GoesFor(0.1f);
		};
		const int32 Lies = Loose->GetNumParticles();
		const float Few = Goes(0.005f, 14), Many = Goes(0.005f, 60), None = Goes(0.f, 14), Slow = Goes(0.f, 0);
		On.Finds(FMath::IsNearlyEqual(Few, Slow, 1.e-4f) && Many < 0.9f * Slow && FMath::IsNearlyEqual(None, Many, 1.e-4f),
			FString::Printf(TEXT("of a frame of 100 ms, longer than the steps it may take, water that lies there goes on for %.1f ms (%d particles), with 14 quick ones that come to it for %.1f, with 60 for %.1f, and with 14 where none may be quicker for %.1f"), 1.e3f * Slow, Lies, 1.e3f * Few,
				1.e3f * Many, 1.e3f * None));
	}
}

void USomaLiquidTryCommandlet::Struck(const FSomaOrbStruck& What)
{
	Has.Add({ What.Body, What.Mesh, What.Share });
}

void USomaLiquidTryCommandlet::Splashed(USomaLiquidComponent* Pool, FVector At, float How, float Volume)
{
	Told += double(Volume);
}

void USomaLiquidTryCommandlet::Passed(USomaUprightPoolComponent* Pool, AActor* Who, FVector At, FVector Going)
{
	Through.Emplace(Who, Going.X);
}

void USomaLiquidTryCommandlet::Iced(USceneComponent* What, ESomaIce Does, FVector At, float Area)
{
	++Ices[FMath::Clamp(int32(Does), 0, 2)];
}

void USomaLiquidTryCommandlet::Takes(USceneComponent* What, ESomaIce Does, FVector At, float Area)
{
	++Taken;
	if (UActorComponent* Its = What ? What : Nameless.Get())
	{
		Its->DestroyComponent();
	}
}

void USomaLiquidTryCommandlet::Freezes(FSomaLiquidStage& On)
{
	// (in a world of its own, so that nothing else that is measured has ice beside it)
	FSomaLiquidStage In(TEXT("SomaLiquidCold"));
	USomaColds* Colds = USomaColds::Of(In.World);
	if (!Colds)
	{
		On.Finds(false, TEXT("a world has somebody who tells its liquid of cold"));
		return;
	}
	Colds->OnIce.AddDynamic(this, &USomaLiquidTryCommandlet::Iced);
	In.Block(FVector(0.0, 0.0, -25.0), FVector(3000.0, 3000.0, 50.0));

	// Cold comes down onto a place for so long, as a breath does: solid in its middle within 0.42 s, and once no more of it comes it lasts for 2 s and has thawed after one more.
	const auto Breathes = [&](const FVector& At, double For)
	{
		FSomaCold Cold;
		Cold.From = At + FVector(0.0, 0.0, 80.0);
		Cold.To = At - FVector(0.0, 0.0, 20.0);
		Cold.Wide = 40.f;
		Cold.WideAtEnd = 60.f;
		Cold.Much = float(1.0 / (60.0 * 0.42));
		Cold.StaysFor = 2.f;
		Cold.ThawsIn = 1.f;
		for (int32 i = 0; i < FMath::RoundToInt32(60.0 * For); ++i)
		{
			USomaColds::Chill(In.World, Cold);
			In.Go(1.0 / 60.0);
		}
	};
	// How high the ice stands there that a foot comes down on, over the pool's level (cm). -1000: there is none, and it goes through.
	const auto Bears = [&](const FVector& At)
	{
		FHitResult Hit;
		const bool bHit = In.World->LineTraceSingleByChannel(Hit, At + FVector(0.0, 0.0, 50.0), At - FVector(0.0, 0.0, 50.0), ECC_Pawn);
		return bHit && Hit.GetComponent() && Hit.GetComponent()->IsA<USomaPoolIceComponent>() ? Hit.ImpactPoint.Z - At.Z : -1000.0;
	};

	// Pools: water and glue set hard and bear, oil only gets thicker, and one that is said not to freeze stays as it is.
	struct FBasin
	{
		ESomaLiquidPreset Of;
		float Freezes;
		FVector At;
		USomaLiquidComponent* Its = nullptr;
		double Cold = 0.0, Aside = 0.0, Stands = 0.0, Later = 0.0, LaterStands = 0.0;
	};
	FBasin Basins[] = { { ESomaLiquidPreset::Water, 1.f, FVector(-900.0, 0.0, 100.0) }, { ESomaLiquidPreset::Glue, 1.f, FVector(-300.0, 0.0, 100.0) },
		{ ESomaLiquidPreset::Oil, 1.f, FVector(300.0, 0.0, 100.0) }, { ESomaLiquidPreset::Water, 0.f, FVector(900.0, 0.0, 100.0) } };
	for (FBasin& Each : Basins)
	{
		Each.Its = USomaLiquidComponent::Pour(In.Block(Each.At - FVector(0.0, 0.0, 60.0), FVector(1.0), false), Each.At, 0.f, FVector2D(120.0, 120.0), 60.f);
		Each.Its->Preset = Each.Of;
		Each.Its->Freezes = Each.Freezes;
	}
	In.Go(0.5);
	for (FBasin& Each : Basins)
	{
		Breathes(Each.At, 0.6);
		Each.Cold = double(Each.Its->GetFrozen(Each.At));
		Each.Aside = double(Each.Its->GetFrozen(Each.At + FVector(105.0, 0.0, 0.0)));
		Each.Stands = Bears(Each.At);
	}
	const int32 Sets = Ices[int32(ESomaIce::Sets)];
	In.Go(5.0);
	bool bGone = true;
	for (FBasin& Each : Basins)
	{
		Each.Later = double(Each.Its->GetFrozen(Each.At));
		Each.LaterStands = Bears(Each.At);
		bGone &= Each.Later < 0.01 && Each.LaterStands < -999.0;
	}
	const FBasin &Water = Basins[0], &Glue = Basins[1], &Oil = Basins[2], &Never = Basins[3];
	On.Finds(Water.Cold > 0.95 && Glue.Cold > 0.95 && FMath::Abs(Water.Stands) < 4.0 && FMath::Abs(Glue.Stands) < 4.0 && Water.Aside < 0.01 && Glue.Aside < 0.01,
		FString::Printf(TEXT("0.6 s of cold on a pool: water (%.2f) and glue (%.2f) are ice there that bears, %.1f and %.1f cm over their level, and liquid a metre from there (%.2f and %.2f)"),
			Water.Cold, Glue.Cold, Water.Stands, Glue.Stands, Water.Aside, Glue.Aside));
	On.Finds(Oil.Cold > 0.95 && Oil.Stands < -999.0 && Never.Cold == 0.0 && Never.Stands < -999.0, FString::Printf(TEXT("oil gets as cold (%.2f) and bears nobody, and a pool that isn't to freeze has none of it (%.2f)"), Oil.Cold, Never.Cold));
	On.Finds(bGone && Sets >= 2 && Ices[int32(ESomaIce::Gives)] >= 2, FString::Printf(TEXT("five seconds later all of it has thawed and bears nobody any more; a game was told %d times that ice sets, %d that it cracks and %d that it gives way"),
		Ices[int32(ESomaIce::Sets)], Ices[int32(ESomaIce::Cracks)], Ices[int32(ESomaIce::Gives)]));

	// Loose liquid: a litre and a half of water that is let fall in the cold sets as a heap, lies there, and runs out over the floor once it has thawed.
	const FVector Floor(0.0, 900.0, 0.0);
	USomaFluidComponent* Loose = USomaFluidComponent::Of(In.World);
	const int32 Of = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water));
	Loose->Pour(Of, Floor + FVector(0.0, 0.0, 12.0), FVector::ZeroVector, 1500.f);
	Breathes(Floor, 0.8);
	In.Go(0.4);
	int32 Low = 0, All = 0;
	float Set = 0.f, SetLater = 0.f;
	const double Cold = double(Loose->GetFrozen(Floor, 25.f, Set)), Lies = SomaLiquidTry::Spread(Loose, Of, Floor, 5.0, Low, All);
	In.Go(1.0);
	const double Still = SomaLiquidTry::Spread(Loose, Of, Floor, 5.0, Low, All);
	In.Go(4.0);
	const double Thawed = double(Loose->GetFrozen(Floor, 25.f, SetLater)), Runs = SomaLiquidTry::Spread(Loose, Of, Floor, 5.0, Low, All);
	On.Finds(Cold > 0.95 && Set > 0.9f && FMath::Abs(Still - Lies) < 0.5 && Thawed < 0.01 && SetLater < 0.01f && Runs > Still + 2.0,
		FString::Printf(TEXT("water that falls on a floor in the cold sets (%.2f cold, %.0f %% of it set), lies still (%.1f cm from its middle on the whole, and %.1f a second later) and runs out once it has thawed (%.1f; %.2f cold)"),
			Cold, 100.f * Set, Lies, Still, Runs, Thawed));

	// What no cold does anything to is set for a while all the same where the game says so, and then runs on.
	const FVector Aside(900.0, 900.0, 0.0);
	FSomaLiquid Runny = USomaLiquids::Preset(ESomaLiquidPreset::Water);
	Runny.Name = TEXT("WaterThatNeverSets");
	Runny.Behaviour.Hardens = 0.f;
	const int32 Which = Loose->AddLiquidOf(Runny);
	Loose->Pour(Which, Aside + FVector(0.0, 0.0, 6.0), FVector::ZeroVector, 500.f);
	Breathes(Aside, 0.2);
	float SetByCold = 0.f;
	const float ColdNow = Loose->GetFrozen(Aside, 60.f, SetByCold);
	Loose->SetAll(Which, 1.f);
	In.Go(0.1);
	const double Stood = SomaLiquidTry::Spread(Loose, Which, Aside, 5.0, Low, All);
	In.Go(0.6);
	TArray<FVector> Held;
	const int32 NumHeld = Loose->GetSet(Held);
	const double Stands = SomaLiquidTry::Spread(Loose, Which, Aside, 5.0, Low, All);
	In.Go(1.3);
	const double Left = SomaLiquidTry::Spread(Loose, Which, Aside, 5.0, Low, All);
	// (all but a few drops of it that were in the air, with nothing under them that would hold them)
	On.Finds(ColdNow == 0.f && NumHeld <= All && double(NumHeld) > 0.97 * double(All) && FMath::Abs(Stands - Stood) < 0.05 && !Loose->HasSet() && Left > Stands + 1.0,
		FString::Printf(TEXT("water that no cold sets (%.2f cold) is set for a second where it is told to be, %d particles of its %d, stands still (%.1f cm from its middle, and %.1f) and then runs on (%.1f)%s"),
			ColdNow, NumHeld, All, Stood, Stands, Left, Loose->HasSet() ? TEXT(", but some of it is set yet") : TEXT("")));

	// Whoever hears that something sets may take it out of the world there and then, a pool and loose liquid alike.
	const TWeakObjectPtr<USomaLiquidComponent> Pool = Basins[0].Its;
	Nameless = Loose;
	const FVector Elsewhere = Floor - FVector(0.0, 0.0, 500.0);
	const int32 Drain = Loose->AddDrain(Elsewhere, FVector(1.0));
	Loose->Pour(Of, Floor + FVector(0.0, 0.0, 6.0), FVector::ZeroVector, 500.f);
	Colds->OnIce.AddDynamic(this, &USomaLiquidTryCommandlet::Takes);
	Breathes(Basins[0].At, 0.8);
	const bool bPoolGone = !(Pool.IsValid() && Pool->IsRegistered());
	Breathes(Floor, 0.8);
	const bool bLooseGone = !(Nameless.IsValid() && Nameless->IsRegistered());
	Colds->OnIce.RemoveDynamic(this, &USomaLiquidTryCommandlet::Takes);
	In.Go(0.2);
	USomaFluidComponent* Next = USomaFluidComponent::Of(In.World);
	const int32 Again = Next->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water));
	Next->Pour(Again, Floor + FVector(0.0, 0.0, 6.0), FVector::ZeroVector, 300.f);
	In.Go(0.2);
	const int32 Pours = Next->GetNumParticles();
	On.Finds(Next->AddDrain(Elsewhere, FVector(1.0)) != Drain && !Next->SetDrain(Drain, Elsewhere, FVector(2.0)), TEXT("the number of a drain in a loose liquid that is gone is no other drain's in the next"));
	On.Finds(Taken == 2 && bPoolGone && bLooseGone && Next != Loose && Pours > 0,
		FString::Printf(TEXT("told that they set, a game takes a pool and the loose liquid out of the world in that moment (told %d times%s%s), and the next loose liquid is as good as the first (%d particles)"), Taken, bPoolGone ? TEXT("") : TEXT(", but the pool is there"),
			bLooseGone ? TEXT("") : TEXT(", but the loose liquid is there"), Pours));

	// Told to go all of it goes, with what has just been poured and was to come in with the next frame.
	Next->Pour(Again, Floor + FVector(0.0, 0.0, 20.0), FVector::ZeroVector, 300.f);
	Next->Clear();
	In.Go(0.1);
	On.Finds(Next->GetNumParticles() == 0, FString::Printf(TEXT("cleared, nothing of it is left, and nothing of what had only just been poured (%d particles)"), Next->GetNumParticles()));
}

void USomaLiquidTryCommandlet::Splashes(FSomaLiquidStage& On)
{
	// (in a world of its own: in the one where all else was tried every frame is a slow one, and this takes many)
	FSomaLiquidStage In(TEXT("SomaLiquidSplashes"));
	AStaticMeshActor* Floor = In.Block(FVector(900.0, 600.0, -25.0), FVector(3000.0, 4200.0, 50.0));
	const auto PoolAt = [&In](const FVector& At, ESomaLiquidPreset Of, float Deep)
	{
		USomaLiquidComponent* Pool = USomaLiquidComponent::Pour(In.Block(At - FVector(0.0, 0.0, 60.0), FVector(1.0), false), At, 0.f, FVector2D(120.0, 120.0), Deep);
		Pool->Preset = Of;
		return Pool;
	};
	const FVector WaterAt(900.0, 900.0, 130.0), HoneyAt(900.0, 1300.0, 130.0), LoneAt(900.0, 1700.0, 130.0), FlatAt(900.0, -900.0, 6.0);
	const USomaLiquidComponent* Basin = PoolAt(WaterAt, ESomaLiquidPreset::Water, 120.f);
	PoolAt(HoneyAt, ESomaLiquidPreset::Honey, 120.f);
	PoolAt(FlatAt, ESomaLiquidPreset::Water, 5.f);
	USomaSplashComponent* Splash = USomaSplashComponent::Of(In.World);
	if (!Splash || Splash != USomaSplashComponent::Of(In.World, false))
	{
		On.Finds(false, TEXT("there is one that makes pools splash, one and the same whoever asks"));
		return;
	}
	Splash->OnSplash.AddDynamic(this, &USomaLiquidTryCommandlet::Splashed);

	// So much is thrown up by a box of 30 cm that falls 2 m deep into it, and so high.
	double Highest = 0.0;
	const auto Looks = [&](const FVector& Over)
	{
		TArray<FVector> At;
		TArray<uint8> Of;
		if (const USomaFluidComponent* Its = Splash->GetDrops())
		{
			Its->GetParticles(At, Of);
		}
		for (const FVector& Each : At)
		{
			Highest = FMath::Max(Highest, FVector::DistXY(Each, Over) < 300.0 ? Each.Z - Over.Z : 0.0);
		}
	};
	const auto Falls = [&](const FVector& Into)
	{
		AStaticMeshActor* Box = In.Block(Into + FVector(0.0, 0.0, 215.0), FVector(30.0));
		Box->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("PhysicsActor"));
		Box->GetStaticMeshComponent()->SetSimulatePhysics(true);
		const float Before = Splash->GetThrown();
		Highest = 0.0;
		for (int32 i = 0; i < 90; ++i)
		{
			In.Go(1.0 / 60.0);
			Looks(Into);
		}
		Box->Destroy();
		return double(Splash->GetThrown() - Before);
	};
	In.Go(0.6);
	const double Water = Falls(WaterAt), WaterHigh = Highest;
	const int32 Drops = Splash->GetNumThrown();
	On.Finds(Water > 500.0 && Water < 20000.0 && WaterHigh > 30.0 && WaterHigh < 215.0, FString::Printf(TEXT("a box of 30 cm that falls 2 m deep into water strikes %.1f litres out of it (%d drops), up to %.0f cm high"), 0.001 * Water, Drops, WaterHigh));
	On.Finds(FMath::Abs(Told - Water) < 0.02 * Water, FString::Printf(TEXT("and the game is told of it (%.1f litres)"), 0.001 * Told));
	// (how many of the materials that the drops are drawn in are told that this pool is what is seen through them, and how many can be)
	int32 Can = 0;
	const auto SeenBefore = [&](const FVector& Over)
	{
		int32 Know = 0;
		Can = 0;
		TArray<UObject*> All;
		GetObjectsWithOuter(Splash->GetDrops(), All);
		for (const UObject* Each : All)
		{
			const UMaterialInstanceDynamic* Is = Cast<UMaterialInstanceDynamic>(Each);
			FLinearColor At, Along, Across;
			if (Is && Is->GetVectorParameterValue(TEXT("PoolAt"), At) && Is->GetVectorParameterValue(TEXT("PoolAlong"), Along) && Is->GetVectorParameterValue(TEXT("PoolAcross"), Across))
			{
				++Can;
				Know += FVector(At).Equals(Over, 1.0) && FVector(Along).Equals(FVector(1.0 / 120.0, 0.0, 0.0), 1e-4) && FVector(Across).Equals(FVector(0.0, 1.0 / 120.0, 0.0), 1e-4) ? 1 : 0;
			}
		}
		return Know;
	};
	const int32 Knew = SeenBefore(WaterAt), Could = Can;
	In.Go(3.0);
	const int32 Left = Splash->GetDrops() ? Splash->GetDrops()->GetNumParticles() : 0;
	On.Finds(Left < Drops / 2, FString::Printf(TEXT("most of it falls back in: %d of the %d drops lie beside the pool three seconds later"), Left, Drops));
	// (Without that floor from here on. What falls fast goes through a pool, which has no bottom here, would come back up from the floor and strike out as much again.)
	Floor->Destroy();
	const double Honey = Falls(HoneyAt);
	// (Of water there is more than there may be drops of, so that much honey isn't far behind it.)
	On.Finds(Honey > 100.0 && Honey < 0.75 * Water && Highest < 0.5 * WaterHigh, FString::Printf(TEXT("out of honey it is less, and not half as high: %.1f litres, up to %.0f cm"), 0.001 * Honey, Highest));
	const int32 Knows = SeenBefore(HoneyAt);
	On.Finds(Could > 0 && Knew == Could && Can > 0 && Knows == Can, FString::Printf(TEXT("the drops are drawn as seen before the pool that they come out of: %d of %d looks are told of the first pool, and %d of %d of the next"), Knew, Could, Knows, Can));
	const double Flat = Falls(FlatAt);
	On.Finds(Flat == 0.0, FString::Printf(TEXT("and out of a pool of 5 cm nothing (%.1f litres)"), 0.001 * Flat));

	// What is quick, and what is let go close by, is in it before anybody has looked round twice: a box of 20 cm that is shot into the water from so far over it, and told of or left to be found. The nearest is in it in its
	// very first frame. However it comes, it strikes out as much as one that is known from the start.
	double Swells = 0.0;
	const auto Shoots = [&](const USomaLiquidComponent& Into, double From, double Pace, double FramesASecond, bool bTold)
	{
		AStaticMeshActor* Shot = In.Block(Into.GetComponentLocation() + FVector(0.0, 0.0, 10.0 + From), FVector(20.0));
		UStaticMeshComponent* Its = Shot->GetStaticMeshComponent();
		Its->SetCollisionProfileName(TEXT("PhysicsActor"));
		Its->SetSimulatePhysics(true);
		const double Begins = FMath::Sqrt(FMath::Max(FMath::Square(Pace) - 2.0 * 981.0 * From, 0.0));
		Its->SetPhysicsLinearVelocity(FVector(0.0, 0.0, -Begins));
		if (bTold)
		{
			// (what it takes such a box for by itself; the box's own space is five times as large)
			Splash->AddThing(Its, FVector(-12.4, 0.0, 0.0), FVector(12.4, 0.0, 0.0), 11.3f);
		}
		const float Before = Splash->GetThrown();
		Swells = 0.0;
		// (as long after it has come to the surface, however long it falls: the jet out of the hole behind it comes later than the crown)
		for (int32 i = 0; i < FMath::RoundToInt32(((Pace - Begins) / 981.0 + 1.0) * FramesASecond); ++i)
		{
			In.Go(1.0 / FramesASecond, FramesASecond);
			Swells = FMath::Max(Swells, double(Into.GetSwell()));
		}
		Shot->Destroy();
		// (what lies about of it on the floor by now would only take time)
		if (USomaFluidComponent* Out = Splash->GetDrops())
		{
			Out->Clear();
		}
		return double(Splash->GetThrown() - Before);
	};
	// (so little of it that there are never more drops than there may be: what is left out then hangs on how the frames fall)
	const int32 May = Splash->MostDrops;
	Splash->MostDrops = 20000;
	Splash->Strikes = 0.3f;
	for (const double Pace : { 1200.0, 3000.0 })
	{
		for (const double FramesASecond : { 60.0, 24.0 })
		{
			In.Go(2.0);
			const double Known = Shoots(*Basin, 300.0, Pace, FramesASecond, true);
			FString Each;
			double Least = UE_BIG_NUMBER, Most = 0.0;
			for (const double From : { 300.0, 5.0, 150.0, 60.0 })
			{
				// (so long that each of them comes at another time since the last look round)
				In.Go(1.13);
				const double Its = Shoots(*Basin, From, Pace, FramesASecond, false);
				Least = FMath::Min(Least, Its);
				Most = FMath::Max(Most, Its);
				Each += FString::Printf(TEXT("%s%.2f"), Each.IsEmpty() ? TEXT("") : TEXT(", "), 0.001 * Its);
			}
			// (chance tears each of them otherwise)
			On.Finds(Known > 200.0 && Least > 0.4 * Known && Most < 2.5 * Known, FString::Printf(TEXT("a box that strikes the water at %.0f m/s, let go from 3 m to 5 cm over it, strikes as much out as one that it was told of (%.2f litres), at %.0f frames a second: %s"),
				0.01 * Pace, 0.001 * Known, FramesASecond, *Each));
		}
	}
	Splash->MostDrops = May;
	Splash->Strikes = 1.f;
	// (and a pool that lets nothing go, so that nobody but itself looks for what falls in, makes a ring for each of them)
	USomaLiquidComponent* Lone = PoolAt(LoneAt, ESomaLiquidPreset::Water, 120.f);
	Lone->bLoose = false;
	Lone->Calms = 5.f;
	for (const double FramesASecond : { 60.0, 24.0 })
	{
		FString Each;
		double Least = UE_BIG_NUMBER, Most = 0.0;
		for (const double From : { 300.0, 5.0, 150.0, 60.0 })
		{
			In.Go(1.13);
			Shoots(*Lone, From, 1200.0, FramesASecond, false);
			Least = FMath::Min(Least, Swells);
			Most = FMath::Max(Most, Swells);
			Each += FString::Printf(TEXT("%s%.1f"), Each.IsEmpty() ? TEXT("") : TEXT(", "), Swells);
		}
		On.Finds(Least > 1.0 && Least > 0.5 * Most, FString::Printf(TEXT("and each of those that strike it at 12 m/s makes a ring in a pool by itself, at %.0f frames a second as high as %s cm"), FramesASecond, *Each));
	}

	// An upright pool hears of each that goes through it and has drops struck out of it, too: boxes of 22 cm, let go so far before its opening or behind it, and so fast. (At rest it looks round no more than four times a second
	// where no player has it in view. The first of them is a slow one, and wakes it.)
	USomaUprightPoolComponent* Upright = SomaLiquidTry::Alone<USomaUprightPoolComponent>(In.World, FVector(900.0, 2100.0, 10.0), [](USomaUprightPoolComponent& Is) { Is.Preset = ESomaLiquidPreset::Water; Is.bKeepsDrops = true; });
	Upright->OnPassed.AddDynamic(this, &USomaLiquidTryCommandlet::Passed);
	Upright->Fill(true, true);
	In.Go(0.5);
	struct FThrown
	{
		double From, Goes;
	};
	int32 Heard = 0, All = 0, Fewest = MAX_int32;
	FString Strike;
	for (const FThrown& Is : { FThrown{ -150.0, 300.0 }, FThrown{ -16.0, 1200.0 }, FThrown{ 60.0, -1200.0 }, FThrown{ -110.0, 1200.0 }, FThrown{ -16.0, 3000.0 }, FThrown{ 140.0, -3000.0 } })
	{
		AStaticMeshActor* Box = In.Block(Upright->GetComponentLocation() + FVector(Is.From, 0.0, 110.0), FVector(22.0));
		Box->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("PhysicsActor"));
		Box->GetStaticMeshComponent()->SetSimulatePhysics(true);
		Box->GetStaticMeshComponent()->SetPhysicsLinearVelocity(FVector(Is.Goes, 0.0, 0.0));
		Through.Reset();
		const int32 Before = Upright->GetNumThrown();
		In.Go(0.7);
		const int32 Out = Upright->GetNumThrown() - Before;
		++All;
		Heard += Through.Num() == 1 && Through[0].Key == Box && Through[0].Value * Is.Goes > 0.0 ? 1 : 0;
		Fewest = FMath::Min(Fewest, Out);
		Strike += FString::Printf(TEXT("%s%d"), Strike.IsEmpty() ? TEXT("") : TEXT(", "), Out);
		Box->Destroy();
	}
	Upright->GetOwner()->Destroy();
	On.Finds(Heard == All && Fewest > 40, FString::Printf(TEXT("an upright pool tells of %d of %d boxes that are thrown through it at up to 30 m/s, let go from 1.5 m to 16 cm from it, and of the drops in it they strike %s"), Heard, All, *Strike));

	// What it has to be told of: an oar, swept through the water by hand at 2 m/s and then at 10 cm/s, and at 2 m/s again once it is no longer said to splash.
	AStaticMeshActor* Oar = In.Block(WaterAt + FVector(-100.0, 0.0, 0.0), FVector(10.0), false);
	const auto Sweeps = [&](double Pace)
	{
		const float Before = Splash->GetThrown();
		Oar->SetActorLocation(WaterAt + FVector(-0.5 * Pace, 0.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
		In.Go(0.5);
		for (int32 i = 1; i <= 60; ++i)
		{
			Oar->SetActorLocation(WaterAt + FVector(Pace * (double(i) / 60.0 - 0.5), 0.0, 0.0));
			In.Go(1.0 / 60.0);
		}
		return double(Splash->GetThrown() - Before);
	};
	Splash->AddThing(Oar->GetRootComponent(), FVector(0.0, 0.0, -300.0), FVector(0.0, 0.0, 300.0), 6.f);
	const double Quick = Sweeps(200.0), Slow = Sweeps(10.0);
	Splash->RemoveThing(Oar->GetRootComponent());
	const double Untold = Sweeps(200.0);
	On.Finds(Quick > 20.0 && Slow == 0.0 && Untold == 0.0, FString::Printf(TEXT("a pole swept through the water at 2 m/s throws %.2f litres, at 10 cm/s %.2f, and once it is taken off the list %.2f"), 0.001 * Quick, 0.001 * Slow, 0.001 * Untold));

	// What bursts out of it: a ball of 30 cm, by hand from 80 cm under the surface up through it, as fast as somebody leaps and then slowly; and slowly in again.
	AStaticMeshActor* Ball = In.Block(WaterAt - FVector(0.0, 0.0, 80.0), FVector(1.0), false);
	// (how far the surface rises and sinks meanwhile a hand's breadth from it, and how high the ring is that comes by 80 cm from there)
	double Rose = 0.0, Sank = 0.0, Ring = 0.0;
	const auto Goes = [&](double From, double Far, double Pace)
	{
		Ball->SetActorLocation(WaterAt + FVector(0.0, 0.0, From), false, nullptr, ETeleportType::TeleportPhysics);
		In.Go(0.6);
		const float Before = Splash->GetThrown();
		Highest = Rose = Sank = Ring = 0.0;
		const int32 Frames = FMath::CeilToInt32(60.0 * Far / FMath::Abs(Pace));
		for (int32 i = 1; i <= Frames; ++i)
		{
			Ball->SetActorLocation(WaterAt + FVector(0.0, 0.0, From + Pace * double(i) / 60.0));
			In.Go(1.0 / 60.0);
			Looks(WaterAt);
			const double Beside = double(Basin->GetSurfaceHeight(WaterAt + FVector(25.0, 0.0, 0.0))) - WaterAt.Z;
			Rose = FMath::Max(Rose, Beside);
			Sank = FMath::Max(Sank, -Beside);
			Ring = FMath::Max(Ring, FMath::Abs(double(Basin->GetSurfaceHeight(WaterAt + FVector(80.0, 0.0, 0.0))) - WaterAt.Z));
		}
		return double(Splash->GetThrown() - Before);
	};
	Splash->AddThing(Ball->GetRootComponent(), FVector::ZeroVector, FVector::ZeroVector, 15.f);
	const double Leaps = Goes(-80.0, 400.0, 450.0), LeapsHigh = Highest, Slips = Goes(-60.0, 120.0, 40.0) + Goes(60.0, 120.0, -40.0);
	// (with nothing thrown, for what falls back in moves the surface too)
	In.Go(4.0);
	Splash->Strikes = 0.f;
	Goes(-80.0, 400.0, 450.0);
	const double SinksBy = Sank, SinksRing = Ring;
	In.Go(4.0);
	Goes(320.0, 400.0, -450.0);
	const double RisesBy = Rose, RisesRing = Ring;
	In.Go(4.0);
	Goes(-60.0, 120.0, 40.0);
	const double SlipsBy = FMath::Max(Rose, Sank);
	Splash->Strikes = 1.f;
	// (and shot out at 12 m/s, as something that lives in there may be: once as high as that throws it, and once no higher than a game says)
	const auto Shot = [&](float UpTo)
	{
		In.Go(4.0);
		Splash->AddThing(Ball->GetRootComponent(), FVector::ZeroVector, FVector::ZeroVector, 15.f, UpTo);
		const double Much = Goes(-80.0, 400.0, 1200.0);
		for (int32 i = 0; i < 75; ++i)
		{
			In.Go(1.0 / 60.0);
			Looks(WaterAt);
		}
		return Much;
	};
	const double Free = Shot(0.f), FreeHigh = Highest, Kept = Shot(250.f), KeptHigh = Highest;
	Splash->RemoveThing(Ball->GetRootComponent());
	Ball->Destroy();
	In.Go(4.0);
	// (Thrown up as fast as that something rises 103 cm, and what the ball lifts leaves its top up to a sixth faster than it goes itself.)
	On.Finds(Leaps > 500.0 && Leaps < 14000.0 && LeapsHigh > 60.0 && LeapsHigh < 150.0 && Slips == 0.0,
		FString::Printf(TEXT("a ball of 30 cm that bursts out of the water at 4.5 m/s draws %.1f litres after it, up to %.0f cm high, and one that slips out and in at 40 cm/s nothing (%.2f litres)"), 0.001 * Leaps, LeapsHigh, 0.001 * Slips));
	On.Finds(Free > 500.0 && Kept > 0.4 * Free && FreeHigh > 400.0 && KeptHigh > 120.0 && KeptHigh < 325.0,
		FString::Printf(TEXT("shot out at 12 m/s it strikes %.1f litres up to %.0f cm high, and told to go no higher than some 250 cm %.1f litres up to %.0f"), 0.001 * Free, FreeHigh, 0.001 * Kept, KeptHigh));
	On.Finds(SinksBy > 3.0 && SinksBy < 14.0 && RisesBy > 3.0 && RisesBy < 14.0 && SinksRing > 0.3 && RisesRing > 0.3 && SlipsBy < 0.7 * FMath::Min(SinksBy, RisesBy),
		FString::Printf(TEXT("the surface sinks by %.1f cm beside it as it bursts out and heaps up by %.1f as it dives in, and rings of %.1f and %.1f cm run out to 80 cm from there; where it slips out it moves by %.1f"), SinksBy, RisesBy, SinksRing, RisesRing, SlipsBy));

	// Somebody, by the shapes that their physics asset has.
	if (USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP")))
	{
		ASkeletalMeshActor* Body = In.World->SpawnActor<ASkeletalMeshActor>(WaterAt + FVector(0.0, 0.0, 120.0), FRotator::ZeroRotator);
		USkeletalMeshComponent* Skin = Body->GetSkeletalMeshComponent();
		Skin->SetSkeletalMesh(Mesh);
		Skin->SetCollisionProfileName(TEXT("Ragdoll"));
		Skin->SetSimulatePhysics(true);
		const float Before = Splash->GetThrown();
		In.Go(1.5);
		const double Theirs = double(Splash->GetThrown() - Before);
		On.Finds(Theirs > 500.0, FString::Printf(TEXT("somebody who falls into it limp from 1.2 m up strikes out %.1f litres"), 0.001 * Theirs));
		Body->Destroy();

		// And somebody who comes up out of it as if they leapt, 2.2 m tall and drawn only when their head is a hand's breadth under the surface; and the same without being drawn at all.
		ASkeletalMeshActor* Diver = In.World->SpawnActor<ASkeletalMeshActor>(WaterAt - FVector(0.0, 0.0, 340.0), FRotator::ZeroRotator);
		USkeletalMeshComponent* Seen = Diver->GetSkeletalMeshComponent();
		Seen->SetSkeletalMesh(Mesh);
		const auto Comes = [&](bool bDrawn)
		{
			Seen->SetVisibility(false);
			Diver->SetActorLocation(WaterAt - FVector(0.0, 0.0, 340.0), false, nullptr, ETeleportType::TeleportPhysics);
			In.Go(0.6);
			const float Had = Splash->GetThrown();
			for (int32 i = 1; i <= 60; ++i)
			{
				const double Feet = 7.5 * double(i) - 340.0;
				Seen->SetVisibility(bDrawn && Feet > -240.0);
				Diver->SetActorLocation(WaterAt + FVector(0.0, 0.0, Feet));
				In.Go(1.0 / 60.0);
			}
			return double(Splash->GetThrown() - Had);
		};
		const double Unseen = Comes(false), Bursts = Comes(true);
		On.Finds(Bursts > 500.0 && Unseen == 0.0, FString::Printf(TEXT("somebody who bursts out of it at 4.5 m/s, drawn only a moment before, draws %.1f litres after them, and nothing if they aren't drawn (%.1f)"), 0.001 * Bursts, 0.001 * Unseen));
		Diver->Destroy();
	}

	// It goes, and with it what it has thrown.
	const TWeakObjectPtr<USomaFluidComponent> Its = Splash->GetDrops();
	Splash->DestroyComponent();
	In.Go(0.1);
	const double Then = Told;
	Falls(WaterAt);
	int32 Loose = 0;
	for (TObjectIterator<USomaFluidComponent> It; It; ++It)
	{
		Loose += IsValid(*It) && It->GetWorld() == In.World && It->IsRegistered() && It->bByItself;
	}
	On.Finds(!(Its.IsValid() && Its->IsRegistered()) && Loose == 0 && Told == Then, TEXT("taken away it leaves nothing behind, and a pool is as it was"));
}

int32 USomaLiquidTryCommandlet::Main(const FString& Params)
{
	using namespace SomaLiquidTry;
	FSomaLiquidStage::Sets(Params);
	// (If another plugin of the project puts a class of its own in the place of this one's, that is tried: all of this is to be true of it too.)
	FSomaLiquidStage On(TEXT("SomaLiquidTryWorld"));
	if (FString Only; FParse::Value(*Params, TEXT("Only="), Only) && (Only == TEXT("Cold") || Only == TEXT("Splashes") || Only == TEXT("Pulls") || Only == TEXT("Materials") || Only == TEXT("Creases") || Only == TEXT("Films") || Only == TEXT("Waves") || Only == TEXT("Wild")))
	{
		Only == TEXT("Cold") ? Freezes(On) : Only == TEXT("Pulls") ? Pulls(On) : Only == TEXT("Materials") ? Materials(On) : Only == TEXT("Creases") ? Creases(On) : Only == TEXT("Films") ? Films(On) : Only == TEXT("Waves") ? Waves(On) : Only == TEXT("Wild") ? Wild(On) : Splashes(On);
		return On.Ends(TEXT("LiquidTry"));
	}

	Materials(On);
	Films(On);
	Waves(On);
	Wild(On);

	// A litre of water and one of honey, poured on a floor.
	On.Block(FVector(0.0, 0.0, -25.0), FVector(3000.0, 3000.0, 50.0));
	USomaFluidComponent* Loose = USomaFluidComponent::Of(On.World);
	On.Finds(Loose && Loose == USomaFluidComponent::Of(On.World, false), TEXT("the world has its loose liquid, one and the same whoever asks"));
	if (!Loose)
	{
		return On.Ends(TEXT("LiquidTry"));
	}
	Loose->OnOrbStruck.AddDynamic(this, &USomaLiquidTryCommandlet::Struck);
	const int32 Water = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water)), Honey = Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Honey));
	const FVector WaterAt(-600.0, 0.0, 0.0), HoneyAt(-600.0, 500.0, 0.0);
	const float WaterIs = Loose->Pour(Water, WaterAt + FVector(0.0, 0.0, 40.0), FVector::ZeroVector, 500.f), HoneyIs = Loose->Pour(Honey, HoneyAt + FVector(0.0, 0.0, 40.0), FVector::ZeroVector, 500.f);
	const int32 Poured = Loose->GetNumParticles();
	On.Go(3.0);
	int32 WaterLow = 0, WaterAll = 0, HoneyLow = 0, HoneyAll = 0;
	const double WaterFar = Spread(Loose, Water, WaterAt, 3.0, WaterLow, WaterAll), HoneyFar = Spread(Loose, Honey, HoneyAt, 12.0, HoneyLow, HoneyAll);
	On.Finds(WaterIs > 480.f && HoneyIs > 480.f && WaterAll + HoneyAll == Poured && Loose->GetNumParticles() == Poured, FString::Printf(TEXT("half a litre of water and one of honey poured out: %d particles, and all of them there three seconds later (%d, %d)"), Poured, WaterAll, HoneyAll));
	On.Finds(WaterLow > WaterAll * 95 / 100 && HoneyLow > HoneyAll * 95 / 100, FString::Printf(TEXT("they lie on the floor (%d of %d, %d of %d)"), WaterLow, WaterAll, HoneyLow, HoneyAll));
	On.Finds(WaterFar > 1.5 * HoneyFar && HoneyFar > 1.0, FString::Printf(TEXT("the water has run further than the honey: %.1f cm on the whole, and %.1f"), WaterFar, HoneyFar));

	// Where nothing is ever drawn it has no skin, unless a test asks for one, and goes the same way without.
	if (!FApp::CanEverRender())
	{
		TArray<FVector> Went[2];
		const int32 Skins = SkinsOver(false, Went[0]), Asked = SkinsOver(true, Went[1]);
		double Apart = Went[0].Num() == Went[1].Num() && Went[0].Num() > 0 ? 0.0 : UE_BIG_NUMBER;
		for (int32 i = 0; i < FMath::Min(Went[0].Num(), Went[1].Num()); ++i)
		{
			Apart = FMath::Max(Apart, FVector::Dist(Went[0][i], Went[1][i]));
		}
		On.Finds(Skins == 0 && Asked == 1 && Apart < 0.001, FString::Printf(TEXT("where nobody ever sees it it has %d skins, and %d when a test asks for one, and goes the same way (%d particles, %.5f cm apart at the most)"), Skins, Asked, Went[0].Num(), Apart));
	}

	// An orb against a box that physics moves.
	AStaticMeshActor* Box = On.Block(FVector(300.0, 0.0, 25.0), FVector(50.0));
	UStaticMeshComponent* Its = Box->GetStaticMeshComponent();
	Its->SetSimulatePhysics(true);
	Its->SetMassOverrideInKg(NAME_None, 10.f);
	On.Go(0.5);
	const FVector BoxWas = Box->GetActorLocation();
	const int32 Orb = Loose->Throw(Honey, FVector(100.0, 0.0, 30.0), FVector(900.0, 0.0, 80.0), 1500.f);
	On.Go(1.5);
	const double Pushed = (Box->GetActorLocation() - BoxWas).X;
	On.Finds(Orb != 0 && Pushed > 5.0, FString::Printf(TEXT("a litre and a half thrown at a box of 10 kg moves it %.0f cm"), Pushed));
	On.Finds(Has.ContainsByPredicate([Its](const FStruck& Each) { return !Each.Body.IsValid() && Each.Mesh.Get() == Its; }), FString::Printf(TEXT("and says that it has struck, and which thing that was (%d times)"), Has.Num()));

	// A pool that liquid is poured into.
	AStaticMeshActor* Basin = On.Block(FVector(0.0, 800.0, 15.0), FVector(10.0), false);
	USomaLiquidComponent* Pool = USomaLiquidComponent::Pour(Basin, FVector(0.0, 800.0, 40.0), 0.f, FVector2D(80.0, 80.0), 30.f);
	Pool->Preset = ESomaLiquidPreset::Water;
	On.Go(0.5);
	const double Level = Pool->GetSurfaceHeight(FVector(20.0, 800.0, 40.0));
	int32 Before = 0, Made = 0, Took = 0;
	Loose->GetGone(Before, Made);
	Loose->Pour(Water, FVector(0.0, 800.0, 120.0), FVector::ZeroVector, 150.f);
	double Stirred = 0.0, Pit = 0.0;
	for (int32 i = 0; i < 60; ++i)
	{
		On.Go(1.0 / 60.0);
		Stirred = FMath::Max(Stirred, FMath::Abs(double(Pool->GetSurfaceHeight(FVector(20.0, 800.0, 40.0))) - Level));
		Pit = FMath::Max(Pit, Level - double(Pool->GetSurfaceHeight(FVector(0.0, 800.0, 40.0))));
	}
	Loose->GetGone(Took, Made);
	On.Go(8.0);
	const double Later = FMath::Abs(double(Pool->GetSurfaceHeight(FVector(20.0, 800.0, 40.0))) - Level);
	On.Finds(FMath::Abs(Level - 40.0) < 0.2 && Took > Before, FString::Printf(TEXT("a pool stands at %.1f cm, and has %d particles that were poured into it"), Level, Took - Before));
	On.Finds(Stirred > 0.05 && Later < 0.5 * Stirred, FString::Printf(TEXT("a ring went over it (%.2f cm), and it is smoother again eight seconds later (%.3f)"), Stirred, Later));
	On.Finds(Pit > 2.0 && Pit < 17.0, FString::Printf(TEXT("where that fell in, the water gave way by %.1f cm, and no further than a hand is long"), Pit));

	// Somebody who is drawn slowly out of a pool of glue, and then hangs a hand's breadth over it: the glue is drawn up after them, little by little, and then it levels. (It was drawn up on and on until it had reached them, and stayed there.)
	{
		const FVector VatAt(-1000.0, -1000.0, 60.0);
		AStaticMeshActor* Holds = On.Block(VatAt - FVector(0.0, 0.0, 55.0), FVector(10.0), false);
		USomaLiquidComponent* Vat = USomaLiquidComponent::Pour(Holds, VatAt, 0.f, FVector2D(80.0, 80.0), 50.f);
		Vat->Preset = ESomaLiquidPreset::Glue;
		FActorSpawnParameters How;
		How.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		constexpr double Under = 40.0, Over = 10.0;
		ACharacter* Who = On.World->SpawnActor<ACharacter>(VatAt + FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator, How);
		const double Tall = Who->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const auto Hangs = [&](double At) { Who->SetActorLocation(VatAt + FVector(0.0, 0.0, Tall + At)); };
		Hangs(-Under);
		On.Go(3.0);
		const auto Stands = [&]() { return double(Vat->GetSurfaceHeight(VatAt)) - VatAt.Z; };
		double Highest = 0.0, Jumps = 0.0, Was = Stands();
		for (int32 i = 1; i <= 60; ++i)
		{
			Hangs(FMath::Lerp(-Under, Over, double(i) / 60.0));
			On.Go(1.0 / 60.0);
			const double Now = Stands();
			Highest = FMath::Max(Highest, Now);
			Jumps = FMath::Max(Jumps, Now - Was);
			Was = Now;
		}
		On.Go(4.0);
		const double Left = Stands();
		On.Finds(Highest > 0.5 && Highest < 6.0 && Jumps < 2.0 && Left < Highest && Left < 3.0, FString::Printf(TEXT("glue is drawn up by %.1f cm after somebody who is lifted slowly out of it (%.2f cm in a frame at the most), and stands %.1f cm high four seconds later, with them %.0f cm over it"), Highest, Jumps, Left, Over));
		Who->Destroy();
		Holds->Destroy();
	}

	// Somebody's skin: a skeletal mesh with a physics asset, which is wetted, dried and thrown at.
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP"));
	if (Mesh)
	{
		const FVector Stands(600.0, -600.0, 0.0);
		ASkeletalMeshActor* Body = On.World->SpawnActor<ASkeletalMeshActor>(Stands, FRotator::ZeroRotator);
		USkeletalMeshComponent* Skin = Body->GetSkeletalMeshComponent();
		Skin->SetSkeletalMesh(Mesh);
		Skin->ComponentTags.Add(USomaFluidComponent::LiesOnTag);
		Skin->SetCollisionProfileName(TEXT("Ragdoll"));
		Skin->SetAllBodiesSimulatePhysics(false);
		On.Go(1.0);
		const FBox Round = Skin->Bounds.GetBox();
		for (int32 i = 0; i < 6; ++i)
		{
			Loose->Pour(Honey, FVector(Round.GetCenter().X, Round.GetCenter().Y, Round.Max.Z + 8.0), FVector::ZeroVector, 80.f);
			On.Go(0.4);
		}
		int32 OnBodies = 0, OnThings = 0, InAir = 0;
		Loose->GetWhere(OnBodies, OnThings, InAir);
		const float Wet = Loose->GetWetShare(Body);
		On.Finds(OnBodies > 50 && Wet > 0.01f, FString::Printf(TEXT("honey over the head of somebody %.0f cm tall lies on them (%d particles), and %.0f %% of their skin is wet"), Round.GetSize().Z, OnBodies, 100.f * Wet));
		Body->SetActorHiddenInGame(true);
		On.Go(0.6);
		int32 OnHidden = 0;
		Loose->GetWhere(OnHidden, OnThings, InAir);
		Body->SetActorHiddenInGame(false);
		On.Go(0.6);
		Loose->Pour(Honey, FVector(Round.GetCenter().X, Round.GetCenter().Y, Round.Max.Z + 8.0), FVector::ZeroVector, 80.f);
		On.Go(0.4);
		Loose->GetWhere(OnBodies, OnThings, InAir);
		On.Finds(OnHidden == 0 && OnBodies > 0, FString::Printf(TEXT("nothing lies on them while they are hidden (%d particles), and it does once they are seen again (%d)"), OnHidden, OnBodies));
		Loose->ClearLoose([](const FVector&) { return false; });
		Loose->Clear();
		Loose->DryOff(Body);
		Loose->GetWhere(OnBodies, OnThings, InAir);
		On.Finds(Loose->GetWetShare(Body) == 0.f && Loose->GetNumParticles() == 0 && OnBodies + OnThings + InAir == 0, FString::Printf(TEXT("dried off nothing of it is left (on bodies %d, on things %d, in the air %d)"), OnBodies, OnThings, InAir));

		// Lashes are cut out of cards by a mask, and nothing lies on them; but the skin of Epic's mannequins has a mask as well.
		UMaterial* Masked = NewObject<UMaterial>();
		Masked->BlendMode = BLEND_Masked;
		Skin->SetMaterial(0, Masked);
		const bool bLess = FSomaDrawnSolid(*Skin).Has(Masked);
		for (int32 Slot = 0; Slot < Skin->GetNumMaterials(); ++Slot)
		{
			Skin->SetMaterial(Slot, Masked);
		}
		const bool bAll = FSomaDrawnSolid(*Skin).Has(Masked);
		FSomaOwnMesh Reads;
		FString Why;
		const bool bReads = Reads.Read(*Skin, Why);
		On.Finds(bAll && bReads && (!bLess || Skin->GetNumMaterials() == 1), FString::Printf(TEXT("somebody whose %d materials are all masked is solid to liquid (%d triangles)%s"), Skin->GetNumMaterials(), Reads.Triangles.Num() / 3, *Why));
		Skin->EmptyOverrideMaterials();
		Body->Destroy();

		// Another whom physics moves, thrown at in the air, where nothing else touches them. In one part: this character's own throw themselves about without any liquid.
		const FVector There = Stands + FVector(0.0, 0.0, 200.0), Middle = Round.GetCenter() + FVector(0.0, 0.0, 200.0);
		Body = On.World->SpawnActor<ASkeletalMeshActor>(There, FRotator::ZeroRotator);
		Skin = Body->GetSkeletalMeshComponent();
		Skin->SetSkeletalMesh(Mesh);
		Skin->SetPhysicsAsset(InOnePart(TEXT("pelvis")), true);
		Skin->ComponentTags.Add(USomaFluidComponent::LiesOnTag);
		Skin->SetCollisionProfileName(TEXT("Ragdoll"));
		On.Go(0.1);
		Skin->SetSimulatePhysics(true);
		const int32 HasBefore = Has.Num();
		constexpr double Litres = 2.0, Comes = 1200.0;
		Loose->Throw(Honey, Middle + FVector(-150.0, 0.0, 30.0), FVector(Comes, 0.0, 60.0), float(1000.0 * Litres));
		double Fastest = 0.0;
		for (int32 i = 0; i < 24; ++i)
		{
			On.Go(1.0 / 60.0);
			Fastest = FMath::Max(Fastest, Skin->GetPhysicsLinearVelocity(TEXT("pelvis")).X);
		}
		// (as fast as they'd go if all of the liquid stayed on them, at the most; and a good part of that)
		const double Brings = Litres * double(USomaLiquids::Preset(ESomaLiquidPreset::Honey).Behaviour.Density), Whole = Comes * Brings / (Brings + double(Skin->GetMass()));
		const bool bToldOf = Has.FindLastByPredicate([Body, Skin](const FStruck& Each) { return Each.Body.Get() == Body && Each.Mesh.Get() == Skin; }) >= HasBefore;
		On.Finds(bToldOf && Fastest > 0.2 * Whole && Fastest < 1.1 * Whole, FString::Printf(TEXT("two litres thrown at somebody of %.0f kg set them going at %.0f cm/s (%.0f if all of it stayed on them)%s"), Skin->GetMass(), Fastest, Whole,
			bToldOf ? TEXT("") : TEXT(", and nobody is told whom it struck")));
		Body->Destroy();
	}
	else
	{
		On.Finds(false, TEXT("the engine has no skeletal mesh to try it on (TutorialTPP)"));
	}

	// A spout over a drain.
	Loose->Clear();
	const FVector Under(-600.0, -600.0, 0.0);
	const int32 Drain = Loose->AddDrain(Under + FVector(0.0, 0.0, 5.0), FVector(40.0, 40.0, 5.0));
	AStaticMeshActor* Holds = On.Block(Under + FVector(0.0, 0.0, 160.0), FVector(1.0), false);
	USomaSpoutComponent* Spout = USomaSpoutComponent::StandOf(Holds, Under + FVector(0.0, 0.0, 120.0), Under, 150.f, 60.f, USomaLiquids::Preset(ESomaLiquidPreset::Water));
	On.Go(3.0);
	const float Out = Spout->GetPoured();
	Spout->bPours = false;
	On.Go(2.0);
	On.Finds(FMath::Abs(Out - 450.f) < 45.f, FString::Printf(TEXT("a spout that pours 150 cm3 a second has poured %.0f in three"), Out));
	On.Finds(Loose->GetDrained() > 0 && float(Loose->GetNumParticles()) * Loose->GetParticleVolume() < 0.1f * Out, FString::Printf(TEXT("and the drain under it has taken it (%d particles, %d are left)"), Loose->GetDrained(), Loose->GetNumParticles()));
	Loose->RemoveDrain(Drain);

	// A pool and a spout on which nothing has been set are water to look at.
	Loose->Clear();
	AStaticMeshActor* Bare = On.Block(FVector(600.0, 800.0, 15.0), FVector(10.0), false);
	USomaLiquidComponent* Dish = USomaLiquidComponent::Pour(Bare, FVector(600.0, 800.0, 40.0), 0.f, FVector2D(40.0, 40.0), 30.f);
	USomaSpoutComponent* Plain = NewObject<USomaSpoutComponent>(Bare);
	Plain->SetupAttachment(Bare->GetRootComponent());
	Plain->RegisterComponent();
	Plain->SetWorldLocation(FVector(700.0, 800.0, 100.0));
	On.Go(1.0);
	On.Finds(IsDrawnIn(Bare, ESomaLiquidSurface::Pool) && IsDrawnIn(Loose->GetOwner(), ESomaLiquidSurface::Loose) && Plain->GetPoured() > 0.f,
		FString::Printf(TEXT("a pool and a spout with nothing set are drawn in the plugin's own materials (%s, %s; %.0f cm3 poured)"), IsDrawnIn(Bare, ESomaLiquidSurface::Pool) ? TEXT("the pool is") : TEXT("the pool isn't"),
		IsDrawnIn(Loose->GetOwner(), ESomaLiquidSurface::Loose) ? TEXT("the stream is") : TEXT("the stream isn't"), Plain->GetPoured()));

	// A metal is drawn solid wherever it is, in a pool, in an upright one and loose; and what is of another liquid from then on is seen into again.
	USomaUprightPoolComponent* Wall = Alone<USomaUprightPoolComponent>(On.World, FVector(900.0, 800.0, 10.0), [](USomaUprightPoolComponent& Is) { Is.Preset = ESomaLiquidPreset::Water; Is.HeavesFor = 0.f; });
	const auto BothAre = [&](ESomaLiquidPreset Which)
	{
		Dish->Preset = Wall->Preset = Which;
		Wall->Fill(true, true);
		On.Go(0.2);
	};
	BothAre(ESomaLiquidPreset::Quicksilver);
	Loose->Pour(Loose->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Quicksilver)), FVector(600.0, 1000.0, 60.0), FVector::ZeroVector, 100.f);
	On.Go(0.2);
	int32 Rest = 0;
	const bool bSolid = IsDrawnIn(Bare, ESomaLiquidSurface::MetalPool), bStands = HasMadeOf(Wall, ESomaLiquidSurface::MetalPool), bRuns = DrawnIn(Loose->GetOwner(), ESomaLiquidSurface::Metal, Rest) > 0;
	BothAre(ESomaLiquidPreset::Water);
	const bool bClear = IsDrawnIn(Bare, ESomaLiquidSurface::Pool);
	On.Finds(bSolid && bStands && bRuns && bClear, FString::Printf(TEXT("quicksilver is drawn as a solid metal (a pool: %s, an upright one: %s, loose: %s), and water after it in the same pool isn't (%s)"), bSolid ? TEXT("yes") : TEXT("no"),
		bStands ? TEXT("yes") : TEXT("no"), bRuns ? TEXT("yes") : TEXT("no"), bClear ? TEXT("right") : TEXT("it is")));

	// From a metal to a liquid that is none it goes by way of black glass, and not by a dull metal or by a white skin on something clear, whichever of the two comes first.
	{
		const FSomaLiquid Silver = USomaLiquids::PresetAsItComes(ESomaLiquidPreset::Quicksilver);
		// (what is seen of its own colour: all of it as long as it is a metal, and else as much as shows)
		const auto Pale = [](const FSomaLiquidLook& Is) { return Is.Colour.GetLuminance() * (Is.Metal > 0.5f ? 1.f : Is.Shows); };
		int32 Right = 0, Steps = 0;
		float Darkest = 1.f;
		bool bMixed = true;
		for (const ESomaLiquidPreset Each : { ESomaLiquidPreset::Water, ESomaLiquidPreset::Iridescent, ESomaLiquidPreset::Oil, ESomaLiquidPreset::Honey, ESomaLiquidPreset::Glue })
		{
			const FSomaLiquid Clear = USomaLiquids::PresetAsItComes(Each);
			const FSomaLiquidLook Half = USomaLiquids::MixLooks(Silver.Look, Clear.Look, 0.5f);
			bMixed &= FMath::IsNearlyEqual(Half.Metal, 0.5f, 0.001f) && Half.Colour.Equals(0.5f * (Silver.Look.Colour + Clear.Look.Colour), 0.001f);
			float Was = Pale(Silver.Look);
			for (int32 Step = 1; Step < 20; ++Step)
			{
				const float Part = float(Step) / 20.f;
				const FSomaLiquidLook Is = USomaLiquids::Between(Silver, Clear, Part).Look, Back = USomaLiquids::Between(Clear, Silver, 1.f - Part).Look;
				const float Now = Pale(Is);
				const bool bMetal = Is.Metal > 0.5f, bSame = FMath::Abs(Pale(Back) - Now) < 0.001f && (Back.Metal > 0.5f) == bMetal;
				Right += bMetal == (Step < 10) && bSame && (bMetal ? Is.Shows == 1.f && Now < Was : Now <= Pale(Clear.Look) + 0.001f && (Step == 10 || Now >= Was)) ? 1 : 0;
				Darkest = FMath::Min(Darkest, bMetal ? Now : Darkest);
				Was = Now;
				++Steps;
			}
		}
		On.Finds(Right == Steps && Steps > 0 && bMixed, FString::Printf(TEXT("from quicksilver to five liquids that are no metal, and back, %d of %d steps are a metal that gets darker (down to %.2f of the light) or a liquid that clears up and is never paler than it ends; mixed by their numbers alone they are half a metal half way: %s"),
			Right, Steps, Darkest, bMixed ? TEXT("yes") : TEXT("no")));
	}

	// Any other liquid looks as a polished metal if it is told to, by its name as well; a creature's skin of it is solid too, and moves as it did.
	{
		const FSomaLiquid Clear = USomaLiquids::Preset(ESomaLiquidPreset::Slime);
		FSomaLiquid Polished = Clear;
		const bool bTold = USomaLiquids::SetByName(Polished, TEXT("InMetal"), TEXT("0.1/0.3/0.9")), bMoves = Polished.Behaviour.Viscosity == Clear.Behaviour.Viscosity && Polished.Behaviour.Density == Clear.Behaviour.Density;
		const UMaterialInterface* const Skin = USomaLiquidMaterials::MaterialFor(ESomaLiquidSurface::Worn, Polished.Look);
		const bool bSkin = Skin && Skin == USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::WornMetal) && Skin != USomaLiquidMaterials::MaterialFor(ESomaLiquidSurface::Worn, Clear.Look);
		const UMaterialInstanceDynamic* const Worn = USomaLiquidMaterials::MakeMaterial(On.World, ESomaLiquidSurface::Worn, Polished.Look);
		On.Finds(bTold && bMoves && bSkin && Worn && Worn->Parent == Skin && Polished.Look.Colour.B > 0.85f && Polished.Look.Colour.R < 0.15f, FString::Printf(TEXT("the slime told to be of a blue metal: %s, moves as before: %s, a creature's skin of it is solid: %s"),
			bTold ? TEXT("yes") : TEXT("no"), bMoves ? TEXT("yes") : TEXT("no"), bSkin ? TEXT("yes") : TEXT("no")));
		// A metal has a sky of its own to throw back if it is told so, loose, in a pool and as a creature's skin; no ready liquid has it by itself.
		FSomaLiquid Gleams = Polished;
		const bool bGleam = USomaLiquids::SetByName(Gleams, TEXT("Gleam"), TEXT("1.5"));
		int32 Shine = 0, Honest = 0;
		for (const ESomaLiquidSurface AsDrawn : { ESomaLiquidSurface::Loose, ESomaLiquidSurface::Pool, ESomaLiquidSurface::Worn })
		{
			const UMaterialInstanceDynamic* const Mirror = USomaLiquidMaterials::MakeMaterial(On.World, AsDrawn, Gleams.Look);
			float GleamGiven = 0.f, GleamPlain = 1.f;
			const FHashedMaterialParameterInfo GleamIs(TEXT("Gleam"));
			Shine += Mirror && Mirror->Parent && Mirror->GetScalarParameterValue(GleamIs, GleamGiven) && GleamGiven == 1.5f && Mirror->Parent->GetScalarParameterValue(GleamIs, GleamPlain) && GleamPlain == 0.f ? 1 : 0;
		}
		for (const ESomaLiquidPreset Each : { ESomaLiquidPreset::Water, ESomaLiquidPreset::Oil, ESomaLiquidPreset::Slime, ESomaLiquidPreset::Quicksilver })
		{
			Honest += USomaLiquids::PresetAsItComes(Each).Look.Gleam == 0.f ? 1 : 0;
		}
		On.Finds(bGleam && Shine == 3 && Honest == 4, FString::Printf(TEXT("a metal told to have a sky of its own to throw back in the dark: %d of 3 materials do, and %d of 4 ready liquids have none"), Shine, Honest));
		// And a game may give a ready liquid a look of its own: whoever asks for that one gets it, by its preset or its name, until it has its own again.
		FSomaLiquid SlimeNamed;
		const FSomaLiquid HoneyBefore = USomaLiquids::Preset(ESomaLiquidPreset::Honey);
		USomaLiquids::SetPresetLook(ESomaLiquidPreset::Slime, Polished.Look);
		const FSomaLiquid SlimeGiven = USomaLiquids::Preset(ESomaLiquidPreset::Slime);
		const bool bNamed = USomaLiquids::PresetByName(TEXT("slime"), SlimeNamed) && SlimeNamed.Look.Metal > 0.5f, bAlone = USomaLiquids::Preset(ESomaLiquidPreset::Honey).Look.Metal == HoneyBefore.Look.Metal;
		USomaLiquids::ForgetPresetLook(ESomaLiquidPreset::Slime);
		const FSomaLiquid SlimeAgain = USomaLiquids::Preset(ESomaLiquidPreset::Slime);
		On.Finds(bNamed && bAlone && SlimeGiven.Look.Metal > 0.5f && SlimeGiven.Behaviour.Viscosity == Clear.Behaviour.Viscosity && SlimeGiven.Name == Clear.Name && SlimeAgain.Look.Metal < 0.5f && SlimeAgain.Look.Colour == Clear.Look.Colour,
			FString::Printf(TEXT("the slime as a preset with a look of the game's own: in that look by its preset %s, by its name %s, honey as it was %s, and once that is forgotten its own again %s"),
				SlimeGiven.Look.Metal > 0.5f ? TEXT("yes") : TEXT("no"), bNamed ? TEXT("yes") : TEXT("no"), bAlone ? TEXT("yes") : TEXT("no"), SlimeAgain.Look.Metal < 0.5f ? TEXT("yes") : TEXT("no")));
	}

	// What a wash of one liquid takes along of another: thin liquids rinse everything off, a thick one only what is no stickier than itself.
	{
		const auto Takes = [](ESomaLiquidPreset One, ESomaLiquidPreset Other) { return USomaLiquids::Preset(One).Behaviour.TakesAlong(USomaLiquids::Preset(Other).Behaviour); };
		const bool bRinse = Takes(ESomaLiquidPreset::Water, ESomaLiquidPreset::Glue) && Takes(ESomaLiquidPreset::Iridescent, ESomaLiquidPreset::Glue) && Takes(ESomaLiquidPreset::Water, ESomaLiquidPreset::Oil);
		const bool bLeave = !Takes(ESomaLiquidPreset::Oil, ESomaLiquidPreset::Glue) && !Takes(ESomaLiquidPreset::Honey, ESomaLiquidPreset::Glue) && !Takes(ESomaLiquidPreset::Slime, ESomaLiquidPreset::Glue)
			&& !Takes(ESomaLiquidPreset::Quicksilver, ESomaLiquidPreset::Glue);
		const bool bOver = Takes(ESomaLiquidPreset::Glue, ESomaLiquidPreset::Slime) && Takes(ESomaLiquidPreset::Slime, ESomaLiquidPreset::Honey) && Takes(ESomaLiquidPreset::Honey, ESomaLiquidPreset::Oil);
		FSomaLiquid Solvent = USomaLiquids::Preset(ESomaLiquidPreset::Oil);
		const bool bTold = USomaLiquids::SetByName(Solvent, TEXT("bRinses"), TEXT("true")) && Solvent.Behaviour.TakesAlong(USomaLiquids::Preset(ESomaLiquidPreset::Glue).Behaviour);
		On.Finds(bRinse && bLeave && bOver && bTold, FString::Printf(TEXT("water rinses glue and oil off: %s; oil, honey, slime and quicksilver leave glue where it is: %s; a stickier liquid takes a less sticky one along: %s; an oil that is told to rinse takes glue off: %s"),
			bRinse ? TEXT("yes") : TEXT("no"), bLeave ? TEXT("yes") : TEXT("no"), bOver ? TEXT("yes") : TEXT("no"), bTold ? TEXT("yes") : TEXT("no")));
	}

	// What is thick lies round over whoever comes out of it, and is not their cast: two poles as thick as arms and a hand's breadth from each other, that press it out by 9 cm at a walk.
	Wall->Preset = ESomaLiquidPreset::Custom;
	Wall->Liquid = USomaLiquids::Preset(ESomaLiquidPreset::Iridescent);
	Wall->Liquid.Name = TEXT("TriedGel");
	Wall->Liquid.Behaviour.Viscosity = 200.f;
	Wall->Fill(true, true);
	On.Go(1.0);
	const FVector Sill = Wall->GetComponentLocation();
	for (int32 k = 0; k < 9; ++k)
	{
		for (const double Side : { -9.0, 9.0 })
		{
			const FVector Pole = Sill + FVector(-8.0 + 1.5 * double(k), Side, 90.0);
			Wall->GoesThrough(Pole, Pole + FVector(0.0, 0.0, 40.0), 5.f, FVector(90.0, 0.0, 0.0));
		}
		On.Go(1.0 / 60.0);
	}
	const float Over = Wall->GetStandsOut(Sill + FVector(0.0, 9.0, 110.0)), Between = Wall->GetStandsOut(Sill + FVector(0.0, 0.0, 110.0));
	On.Finds(Over > 8.f && Over < 12.f && Between > 0.6f * Over, FString::Printf(TEXT("a gel that two poles press out side by side lies round over them: it stands out by %.1f cm before them, and by %.1f between them"), Over, Between));
	// (nor does it keep a print of them, as it closes behind them, and it doesn't swing)
	On.Go(4.0 / 60.0);
	const float Where = Wall->GetStandsOut(Sill + FVector(0.0, 9.0, 110.0)), Amid = Wall->GetStandsOut(Sill + FVector(0.0, 0.0, 110.0));
	On.Finds(Where > 5.f && Amid > 0.93f * Where, FString::Printf(TEXT("four pictures after they are gone nothing shows that there were two: it stands out by %.1f cm where they were, and by %.1f between"), Where, Amid));
	On.Go(1.5);
	On.Finds(Wall->GetSwell() < 1.5f, FString::Printf(TEXT("a second and a half after they are gone it is within %.1f cm of flat"), Wall->GetSwell()));
	// A blow runs out in what is thin in a ring: a pole that is struck through it end on, as thick as an arm. In the gel the same blow is a heap that goes back into it where it is.
	const auto Crest = [&](float& OutHigh)
	{
		// (how far from there towards the edge it stands out furthest)
		int32 Where = 0;
		OutHigh = 0.f;
		for (int32 Off = 0; Off <= 56; ++Off)
		{
			const float High = Wall->GetStandsOut(Sill + FVector(0.0, double(Off), 110.0));
			if (High > OutHigh)
			{
				OutHigh = High;
				Where = Off;
			}
		}
		return Where;
	};
	int32 Early[2] = {}, Late[2] = {};
	float High[2] = {};
	for (const int32 Thin : { 0, 1 })
	{
		// (flat first, as the gel that it is until then: in water what is left of the blow before this one would swing for many seconds yet)
		On.Go(2.0);
		if (Thin)
		{
			Wall->Liquid.Behaviour.Viscosity = 0.01f;
		}
		Wall->Fill(true, true);
		On.Go(1.0);
		for (int32 k = 0; k < 24; ++k)
		{
			const FVector Tip = Sill + FVector(-12.0 + 4.0 * double(k), 0.0, 110.0);
			Wall->GoesThrough(Tip, Tip - FVector(40.0, 0.0, 0.0), 5.f, FVector(240.0, 0.0, 0.0));
			On.Go(1.0 / 60.0);
		}
		Early[Thin] = Crest(High[Thin]);
		On.Go(0.25);
		Late[Thin] = Crest(High[Thin]);
	}
	On.Finds(Late[1] >= Early[1] + 8 && High[1] > 0.1f && Late[0] < 8, FString::Printf(TEXT("a blow runs out in water in a ring: its crest is %d cm off as the pole goes, and a quarter of a second later %d, by %.1f mm; in the gel a heap of %.1f cm is left %d cm off"),
		Early[1], Late[1], 10.f * High[1], High[0], Late[0]));
	// Drops that stay its own: something as stout as a leg that is thrust through it strikes them out before it, and they fall sideways, back into it.
	Wall->bKeepsDrops = true;
	Wall->Fill(true, true);
	On.Go(1.0);
	TArray<FVector> InAir;
	TArray<uint8> InAirOf;
	int32 MostInAir = 0, Fallen = 0, Behind = 0, Strays = 0;
	// (how far the middle of those in the air ever is under where they are struck out: in the world's own gravity it would be 44 cm after 0.3 s)
	double Sinks = 0.0;
	for (int32 k = 0; k < 150; ++k)
	{
		if (k < 20)
		{
			const FVector Pole = Sill + FVector(-24.0 + 4.0 * double(k), 0.0, 100.0);
			Wall->GoesThrough(Pole, Pole + FVector(0.0, 0.0, 40.0), 9.f, FVector(240.0, 0.0, 0.0));
		}
		On.Go(1.0 / 60.0);
		if (const USomaFluidComponent* const Flies = Wall->GetLoose())
		{
			Flies->GetParticles(InAir, InAirOf);
			MostInAir = FMath::Max(MostInAir, InAir.Num());
			double Above = 0.0;
			for (const FVector& Each : InAir)
			{
				Above += Each.Z - Sill.Z - 120.0;
				Fallen += Each.Z < Sill.Z;
				Behind += Each.X < Sill.X - 20.0;
			}
			Sinks = InAir.Num() > 50 ? FMath::Max(Sinks, -Above / double(InAir.Num())) : Sinks;
		}
		// (and none of them is the level's own loose liquid, to which that spout still adds)
		Loose->GetParticles(InAir, InAirOf);
		for (const FVector& Each : InAir)
		{
			Strays += Each.Z > Sill.Z && FMath::Abs(Each.X - Sill.X - 60.0) < 80.0 && FMath::Abs(Each.Y - Sill.Y) < 100.0;
		}
	}
	const int32 Struck = Wall->GetNumThrown(), Back = Wall->GetNumBack(), Stays = Wall->GetLoose() ? Wall->GetLoose()->GetNumParticles() : -1;
	On.Finds(MostInAir > 100 && Sinks < 15.0 && Fallen == 0 && Behind == 0 && Stays == 0 && Back > 9 * Struck / 10 && Strays == 0, FString::Printf(TEXT("a leg that is thrust through an upright pool of water with drops of its own strikes %d out of it (%d at once), and %d are back in it within two seconds, with %d left: they fall into it sideways (their middle sinks by %.1f cm at the most) and not to the floor (%d of them), nor through it (%d), and none of them is the level's own loose liquid (%d)"),
		Struck, MostInAir, Back, Stays, Sinks, Fallen, Behind, Strays));
	// Nor do they go along with anybody: somebody walks into it and is put somewhere else once their middle is through, as a game may do it, and then walks out of it, while its gravity presses its drops on them from before.
	if (Mesh)
	{
		On.Go(1.0);
		ASkeletalMeshActor* const Walks = On.World->SpawnActor<ASkeletalMeshActor>(Sill + FVector(70.0, 0.0, 0.0), FRotator::ZeroRotator);
		USkeletalMeshComponent* const Skin = Walks->GetSkeletalMeshComponent();
		Skin->SetSkeletalMesh(Mesh);
		Skin->ComponentTags.Add(USomaFluidComponent::LiesOnTag);
		Skin->SetCollisionProfileName(TEXT("Ragdoll"));
		Skin->SetAllBodiesSimulatePhysics(false);
		On.Go(0.5);
		Wall->Comes(Walks);
		constexpr double Pace = 200.0;
		int32 MostOnThem = 0, WithThem = 0, MostPressed = 0, MostFurther = 0;
		TArray<FVector> OnThem;
		for (double At = 70.0; At > -12.0; At -= Pace / 60.0)
		{
			Walks->SetActorLocation(Sill + FVector(At, 0.0, 0.0));
			On.Go(1.0 / 60.0);
			OnThem.Reset();
			Wall->GetLoose()->GetOnBodies(OnThem);
			MostOnThem = FMath::Max(MostOnThem, OnThem.Num());
		}
		Walks->SetActorLocation(Sill + FVector(400.0, 0.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
		Wall->Leaves(Walks);
		On.Go(2.0 / 60.0);
		Wall->GetLoose()->GetParticles(InAir, InAirOf);
		for (const FVector& Each : InAir)
		{
			WithThem += Each.X > Sill.X + 200.0;
		}
		// (as if they went on it still moves for a moment. What is thrown after that is what shoots out where it closes behind them.)
		On.Go(0.45);
		const int32 ThrewBefore = Wall->GetNumThrown();
		On.Go(2.55);
		const int32 Closes = Wall->GetNumThrown() - ThrewBefore;
		Walks->SetActorLocation(Sill + FVector(-20.0, 0.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
		Wall->Comes(Walks, FVector(Pace, 0.0, 0.0));
		for (double At = -20.0; At < double(Wall->DropsReach) + 40.0; At += Pace / 60.0)
		{
			Walks->SetActorLocation(Sill + FVector(At, 0.0, 0.0));
			On.Go(1.0 / 60.0);
			OnThem.Reset();
			Wall->GetLoose()->GetOnBodies(OnThem);
			// (further out than a step nothing rides along. What lies on them there has just come down on them, and is gone in the next frame.)
			int32 Further = 0;
			for (const FVector& Each : OnThem)
			{
				Further += Each.X - Sill.X > 60.0;
			}
			MostPressed = FMath::Max(MostPressed, OnThem.Num());
			MostFurther = FMath::Max(MostFurther, Further);
		}
		On.Finds(MostOnThem > 10 && WithThem == 0 && Closes > 100 && MostPressed > 10 && MostFurther < MostPressed / 4 && OnThem.Num() == 0,
			FString::Printf(TEXT("of the drops that lie on somebody who walks into it (%d) none are with them where they are put then (%d); where it closes behind them %d more shoot out of it; and those that it presses on them as they walk out (%d at once) they lose on their first step: further out than that %d at once have just struck them, and none are left on them out of its reach (%d)"), MostOnThem, WithThem, Closes, MostPressed, MostFurther, OnThem.Num()));
		Walks->Destroy();
	}
	// An oval, as in a frame on a wall, of a width that isn't its outline's: its edge is the stone's all round, also at its crown and at its foot, and a blow right below the crown stays in it.
	USomaUprightPoolComponent* Oval = Alone<USomaUprightPoolComponent>(On.World, FVector(900.0, 1100.0, 10.0), [](USomaUprightPoolComponent& Is)
	{
		Is.Preset = ESomaLiquidPreset::Water;
		Is.HeavesFor = 0.f;
		Is.Shape = ESomaUprightShape::Oval;
		Is.Wide = 110.f;
		Is.High = 125.f;
		Is.Deep = 10.f;
		Is.bLooks = false;
		Is.FillsIn = 0.5f;
	});
	Oval->Fill(true, true);
	const FVector Foot = Oval->GetComponentLocation();
	const auto IsPoked = [&On, Oval, Foot](int32 k, double Up)
	{
		if (k < 12)
		{
			const FVector Tip = Foot + FVector(-12.0 + 4.0 * double(k), 0.0, Up);
			Oval->GoesThrough(Tip, Tip - FVector(40.0, 0.0, 0.0), 5.f, FVector(240.0, 0.0, 0.0));
		}
		On.Go(1.0 / 60.0);
	};
	double Swells = 0.0, Lifts = 0.0;
	for (int32 k = 0; k < 40; ++k)
	{
		IsPoked(k, 112.0);
		Swells = FMath::Max(Swells, double(Oval->GetSwell()));
		for (const double Up : { 0.0, 125.0 })
		{
			Lifts = FMath::Max(Lifts, double(FMath::Abs(Oval->GetStandsOut(Foot + FVector(0.0, 0.0, Up)))));
		}
	}
	On.Finds(Swells > 0.5 && Lifts < 0.05, FString::Printf(TEXT("an oval pool of 110 by 125 cm swells by %.1f cm under a blow right below its crown, and by %.2f at its crown and its foot, where the stone holds it"), Swells, Lifts));
	// Set solid in the middle of a swing it stands as it stood, and has nothing more to do until it is let go. Then it swings on. Run out it has nothing to do either, whatever still went over it.
	const auto Rests = [&On, Oval](double Seconds)
	{
		On.Go(Seconds);
		return !Oval->IsComponentTickEnabled();
	};
	for (int32 k = 0; k < 14; ++k)
	{
		IsPoked(k, 80.0);
	}
	Oval->SetFrozen(1.f);
	const bool bFixed = Rests(0.2);
	const float Stood = Oval->GetSwell();
	const bool bStood = Rests(1.0) && Oval->GetSwell() == Stood;
	Oval->SetFrozen(0.f);
	const bool bSwings = !Rests(0.2) && Oval->GetSwell() != Stood;
	for (int32 k = 0; k < 14; ++k)
	{
		IsPoked(k, 80.0);
	}
	Oval->Fill(false);
	const bool bRunsOut = !Rests(0.2), bIsOut = Rests(0.6) && Oval->GetSwell() == 0.f;
	On.Finds(Stood > 0.5f && bFixed && bStood && bSwings && bRunsOut && bIsOut, FString::Printf(TEXT("set solid while it stands out by %.1f cm it stays like that (%s) and rests (%s), it swings on once it is let go (%s), and rests again once it has run out (%s)"),
		Stood, bStood ? TEXT("yes") : TEXT("no"), bFixed ? TEXT("yes") : TEXT("no"), bSwings ? TEXT("yes") : TEXT("no"), bRunsOut && bIsOut ? TEXT("yes") : TEXT("no")));
	Oval->GetOwner()->Destroy();
	Wall->GetOwner()->Destroy();
	Bare->Destroy();

	// Ground made of heights: water runs down it into the hollow, and none of it falls through.
	Loose->Clear();
	const FVector Hollow(0.0, 9000.0, 0.0);
	ALandscape* Land = Ground(On.World, Hollow);
	On.Go(0.1);
	FHitResult Hit;
	const bool bThere = On.World->LineTraceSingleByObjectType(Hit, Hollow + FVector(400.0, 0.0, 500.0), Hollow + FVector(400.0, 0.0, -500.0), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects))
		&& Hit.GetComponent() && Hit.GetComponent()->IsA<ULandscapeHeightfieldCollisionComponent>();
	On.Finds(bThere, FString::Printf(TEXT("a landscape stands there for physics (its ground at %.1f cm, for %.1f)"), Hit.ImpactPoint.Z, Bowl(FVector2D(400.0, 0.0))));
	const FVector Runs = Hollow + FVector(500.0, 0.0, 30.0);
	Loose->Pour(Water, Runs, FVector::ZeroVector, 400.f);
	const int32 Rains = Loose->GetNumParticles();
	On.Go(4.0);
	TArray<FVector> Lies;
	TArray<uint8> Which;
	Loose->GetParticles(Lies, Which);
	double Nearer = 0.0, Deepest = 0.0;
	for (const FVector& Each : Lies)
	{
		Nearer += (500.0 - FVector::DistXY(Each, Hollow)) / double(Lies.Num());
		Deepest = FMath::Max(Deepest, Bowl(FVector2D(Each - Hollow)) - Each.Z);
	}
	On.Finds(Rains > 0 && Lies.Num() == Rains && Deepest < 6.0 && Nearer > 50.0, FString::Printf(TEXT("water poured onto its slope stays on it (%d of %d particles, the lowest %.1f cm under a ground that is drawn in metres) and has run %.0f cm toward the hollow"),
		Lies.Num(), Rains, Deepest, Nearer));
	Land->Destroy();

	// Whose push it is goes by numbers, and a thing is to keep its own when others come and go.
	const FSomaFluidPushes::FWho Everybody{ true, true, true };
	FSomaFluidPushes Numbers;
	TArray<UPrimitiveComponent*> Crates;
	for (int32 i = 0; i < 6; ++i)
	{
		AStaticMeshActor* Crate = On.Block(FVector(-1200.0 + 100.0 * i, -1200.0, 25.0), FVector(50.0));
		Crate->GetStaticMeshComponent()->SetSimulatePhysics(true);
		Crates.Add(Crate->GetStaticMeshComponent());
	}
	TMap<UPrimitiveComponent*, int32> Is;
	int32 Changed = 0, Shared = 0;
	for (int32 Round = 0; Round < 400; ++Round)
	{
		Numbers.Begins(FVector::ZeroVector, Everybody);
		TSet<int32> Given;
		for (int32 i = 0; i < Crates.Num(); ++i)
		{
			// (each is near for half a second and gone for a third of one, at its own time, and found in another order each time)
			UPrimitiveComponent* Crate = Crates[(i + Round) % Crates.Num()];
			if ((Round + 7 * ((i + Round) % Crates.Num())) % 50 < 30)
			{
				const int32 Number = Numbers.NumberOf(Crate);
				bool bHad = false;
				Given.Add(Number, &bHad);
				Shared += bHad || Number <= 0;
				const int32* Was = Is.Find(Crate);
				Changed += Was && *Was != Number;
				Is.Add(Crate, Number);
			}
		}
	}
	On.Finds(Is.Num() == Crates.Num() && Changed == 0 && Shared == 0, FString::Printf(TEXT("each of %d things that come and go keeps the number its push goes by (%d changed, %d shared)"), Is.Num(), Changed, Shared));

	// A name that is known, asked for with other numbers: the same liquid, which has the new ones from then on. And what differs between the two can be told.
	FSomaLiquid Sap = USomaLiquids::Preset(ESomaLiquidPreset::Syrup), Now;
	Sap.Name = TEXT("Sap");
	const FSomaLiquid SapWas = Sap;
	Sap.Behaviour.Viscosity = 200.f;
	Sap.Look.Iridescence = 0.6f;
	const int32 First = Loose->AddLiquidOf(SapWas), Again = Loose->AddLiquidOf(Sap);
	const FString Differs = USomaLiquids::Differ(SapWas, Sap);
	On.Finds(First == Again && Loose->GetLiquid(First, Now) && USomaLiquids::Same(Now, Sap) && USomaLiquids::Differ(Now, Sap).IsEmpty() && Differs == TEXT("Viscosity, Iridescence"),
		FString::Printf(TEXT("a liquid of a known name is the same one, and has the numbers that it was last asked for with (other than before: %s)"), *Differs));

	// What a pool and a spout show of themselves where nothing plays: as they stand, and after a move. Gone with them, and in a game never there.
	UWorld* Edited = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("SomaLiquidTryEdited"));
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(Edited);
	const auto PoolSets = [](USomaLiquidComponent& Is) { Is.HalfSize = FVector2D(150.0, 80.0), Is.Depth = 40.f; };
	const auto SpoutSets = [](USomaSpoutComponent& Is) { Is.Speed = 200.f; };
	USomaLiquidComponent* Shows = Alone<USomaLiquidComponent>(Edited, FVector(500.0, 0.0, 100.0), PoolSets);
	USomaSpoutComponent* Pours = Alone<USomaSpoutComponent>(Edited, FVector(0.0, 0.0, 200.0), SpoutSets);
	const FBox PoolWas = Shown(Shows->GetOwner()), SpoutWas = Shown(Pours->GetOwner());
	Shows->GetOwner()->SetActorLocationAndRotation(FVector(-500.0, 0.0, 0.0), FRotator(20.0, 90.0, 0.0));
	const FBox PoolIs = Shown(Shows->GetOwner());
	// (two metres on and 4.9 down in its first second; the heads of its arrow and its mouth stand out a little)
	const bool bPool = PoolWas.Equals(FBox(FVector(350.0, -80.0, 60.0), FVector(650.0, 80.0, 100.0)), 0.1) && PoolIs.Equals(FBox(FVector(-580.0, -150.0, -40.0), FVector(-420.0, 150.0, 0.0)), 0.1);
	const bool bSpout = SpoutWas.IsValid && FMath::IsNearlyEqual(SpoutWas.Max.X, 200.0, 8.0) && FMath::IsNearlyEqual(SpoutWas.Min.Z, 200.0 - 490.0, 1.0) && SpoutWas.Max.Z < 202.0;
	const bool bPlays = Shown(Alone<USomaLiquidComponent>(On.World, FVector(1000.0, 1000.0, 0.0), PoolSets)->GetOwner()).IsValid || Shown(Alone<USomaSpoutComponent>(On.World, FVector(1000.0, 1000.0, 200.0), SpoutSets)->GetOwner()).IsValid;
	AActor* Had = Shows->GetOwner();
	Shows->DestroyComponent();
	const bool bStays = Shown(Had).IsValid;
	On.Finds(bPool && bSpout && !bPlays && !bStays, FString::Printf(TEXT("before play a pool shows its surface and depth (%s) and a spout the way of its stream (%s): in the editor's own view only%s%s"),
		bPool ? TEXT("right") : *(PoolWas.ToString() + TEXT(", then ") + PoolIs.ToString()), bSpout ? TEXT("right") : *SpoutWas.ToString(), bPlays ? TEXT(", but one did in a game") : TEXT(""),
		bStays ? TEXT(", but it stayed when the pool was gone") : TEXT("")));
	GEngine->DestroyWorldContext(Edited);
	Edited->DestroyWorld(false);

	Pages(On);
	Creases(On);
	Pulls(On);
	Splashes(On);
	Freezes(On);

	return On.Ends(TEXT("LiquidTry"));
}
