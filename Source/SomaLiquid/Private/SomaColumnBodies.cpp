#include "SomaColumnBodies.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "SomaFluidComponent.h"
#include "SomaLiquidColumnComponent.h"

namespace
{
	/** Somebody who isn't near any more is forgotten after so long (s). */
	constexpr double SomaColumnForgets = 0.8;
	/** How fast the water that a body parts runs down that body (cm/s), and how far at most (cm). */
	constexpr double SomaColumnRunsDown = 150.0, SomaColumnRunsDownMost = 200.0;
	/** How much further from the axis of the body it has come for each cm on its way down: at the height of the feet it is on both legs of somebody who runs (cm). */
	constexpr double SomaColumnRunsOut = 0.25;
}

FSomaColumnBodies::FWho& FSomaColumnBodies::Knows(UActorComponent& For, USceneComponent& Is, AActor* Of, double Clock)
{
	const USkeletalMeshComponent* const Mesh = Cast<USkeletalMeshComponent>(&Is);
	const UObject* const Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	const UObject* const Physics = Mesh ? Mesh->GetPhysicsAsset() : nullptr;
	FWho* Its = Who.FindByPredicate([&Is](const FWho& Each) { return Each.Is.Is == &Is; });
	if (!Its || Its->Is.Of[0] != Asset || Its->Is.Of[1] != Physics)
	{
		if (!Its)
		{
			Its = &Who.AddDefaulted_GetRef();
			For.AddTickPrerequisiteComponent(&Is);
		}
		Its->Is.Takes(Is);
		Its->WasA.Reset();
		Its->WasB.Reset();
	}
	Its->Who = Of;
	Its->Seen = Clock;
	return *Its;
}

void FSomaColumnBodies::Looks(UActorComponent& For, const FTransform& In, TConstArrayView<FBoxed> Boxes, double Far, double Clock)
{
	const UWorld* const World = For.GetWorld();
	const AActor* const Own = For.GetOwner();
	// (each once, by whoever they hang on in the end, with the mesh that is seen of them: that may be one that hangs on a character whose own is hidden)
	struct FFound
	{
		AActor* Most;
		USkeletalMeshComponent* Mesh;
		TArray<const AActor*, TInlineAllocator<4>> Asked;
	};
	TArray<FFound, TInlineAllocator<4>> Found;
	for (const FBoxed& Box : Boxes)
	{
		TArray<FOverlapResult> Hits;
		const FTransform At = Box.In * In;
		World->OverlapMultiByObjectType(Hits, At.GetLocation(), At.GetRotation(), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllDynamicObjects), FCollisionShape::MakeBox(Box.Half + FVector(Far)));
		for (const FOverlapResult& Hit : Hits)
		{
			UPrimitiveComponent* const Comp = Hit.GetComponent();
			AActor* const Whose = Comp ? Comp->GetOwner() : nullptr;
			if (!Whose || Whose == Own || Comp->ComponentHasTag(USomaFluidComponent::PoursThroughTag))
			{
				continue;
			}
			if (Whose->IsA<APawn>() || Comp->IsA<USkinnedMeshComponent>())
			{
				// (whatever hangs on a character counts as the character: whoever it hangs on in the end)
				AActor* Most = Whose;
				while (AActor* const Above = Most->GetAttachParentActor())
				{
					Most = Above;
				}
				FFound* Is = Found.FindByPredicate([Most](const FFound& Each) { return Each.Most == Most; });
				if (!Is)
				{
					Is = &Found.AddDefaulted_GetRef();
					Is->Most = Most;
					Is->Mesh = SomaLiquidGuests::Of(*Most);
					Is->Asked.Add(Most);
				}
				if (!Is->Asked.Contains(Whose))
				{
					Is->Asked.Add(Whose);
					USkeletalMeshComponent* const Mesh = SomaLiquidGuests::Of(*Whose);
					if (Mesh && (!Is->Mesh || SomaLiquidGuests::Speaks(*Mesh) > SomaLiquidGuests::Speaks(*Is->Mesh)))
					{
						Is->Mesh = Mesh;
					}
				}
			}
			else if (Comp->IsSimulatingPhysics())
			{
				Knows(For, *Comp, Whose, Clock);
			}
		}
	}
	for (const FFound& Each : Found)
	{
		if (Each.Mesh)
		{
			Knows(For, *Each.Mesh, Each.Most, Clock);
		}
	}
}

bool FSomaColumnBodies::Gathers(const FTransform& In, double Dt, double Clock, double Far, double Close, TFunctionRef<double(const FVector&)> Off, TArray<FRod>& Rods)
{
	Rods.Reset();
	bool bNear = false;
	Who.RemoveAllSwap([Clock](const FWho& Each)
	{
		return !Each.Is.Is.IsValid() || !Each.Who.IsValid() || Clock - Each.Seen > SomaColumnForgets;
	});
	for (int32 n = 0; n < Who.Num(); ++n)
	{
		FWho& Each = Who[n];
		const FSphere Round = Each.Is.Round();
		if (!Each.Is.IsThere() || Off(In.InverseTransformPosition(Round.Center)) > Round.W + Far)
		{
			Each.WasA.Reset();
			Each.WasB.Reset();
			continue;
		}
		Each.Seen = Clock;
		bNear = true;
		const int32 Num = Each.Is.Shapes.Num();
		const bool bKnown = Each.WasA.Num() == Num;
		if (!bKnown)
		{
			Each.WasA.SetNumZeroed(Num);
			Each.WasB.SetNumZeroed(Num);
		}
		for (int32 k = 0; k < Num; ++k)
		{
			const FSomaLiquidGuest::FShape& One = Each.Is.Shapes[k];
			FVector A, B;
			if (!Each.Is.Places(One, A, B))
			{
				continue;
			}
			FRod Rod;
			Rod.A = In.InverseTransformPosition(A);
			Rod.B = In.InverseTransformPosition(B);
			Rod.Radius = One.Radius;
			Rod.Whose = n;
			Rod.Shape = k;
			// (all velocities are those in the world, along the axes of the component)
			Rod.GoesA = bKnown ? In.InverseTransformVectorNoScale(A - Each.WasA[k]) / Dt : FVector::ZeroVector;
			Rod.GoesB = bKnown ? In.InverseTransformVectorNoScale(B - Each.WasB[k]) / Dt : FVector::ZeroVector;
			Each.WasA[k] = A;
			Each.WasB[k] = B;
			if (!bKnown || FMath::Max(Rod.GoesA.SizeSquared(), Rod.GoesB.SizeSquared()) > FMath::Square(SomaLiquidGuests::Fastest))
			{
				// (seen for the first time, or put there: only what physics moves says by itself how fast it goes)
				FVector GoesA = FVector::ZeroVector, GoesB = FVector::ZeroVector;
				const bool bSays = Each.Is.Moves(One, A, B, GoesA, GoesB);
				Rod.GoesA = bSays ? In.InverseTransformVectorNoScale(GoesA) : FVector::ZeroVector;
				Rod.GoesB = bSays ? In.InverseTransformVectorNoScale(GoesB) : FVector::ZeroVector;
			}
			// (only those that may be in the column within this frame)
			const double Went = FMath::Max(Rod.GoesA.Size(), Rod.GoesB.Size()) * Dt;
			const FVector Middle = (Rod.A + Rod.B) * 0.5;
			if (Off(Middle) < 0.5 * FVector::Dist(Rod.A, Rod.B) + Rod.Radius + Went + Close)
			{
				Rods.Add(Rod);
			}
		}
	}
	return bNear;
}

void FSomaColumnBodies::Names(const FRod& Rod, FSomaColumnTouch& Out) const
{
	const FWho& Whose = Who[Rod.Whose];
	Out.Who = Whose.Who.Get();
	const USkeletalMeshComponent* const Mesh = Cast<USkeletalMeshComponent>(Whose.Is.Is.Get());
	const int32 Bone = Whose.Is.Shapes[Rod.Shape].Bone;
	Out.Bone = Mesh && Bone != INDEX_NONE ? Mesh->GetBoneName(Bone) : NAME_None;
}

FSomaLiquidWash FSomaColumnWashes::RunsDown(const FBox& Round, double For, double Over)
{
	const FVector Middle = Round.GetCenter(), Half = Round.GetExtent();
	const double Down = FMath::Min(For * SomaColumnRunsDown, SomaColumnRunsDownMost);
	FSomaLiquidWash By;
	By.From = FVector(Middle.X, Middle.Y, Round.Max.Z + Over);
	By.To = FVector(Middle.X, Middle.Y, Round.Min.Z - Over - 4.0 - Down);
	By.Radius = float(FMath::Max(Half.X, Half.Y) + 3.0 + SomaColumnRunsOut * Down);
	By.Fades = 6.f;
	By.Streaks = Down > 0.0 ? 8.f : 0.f;
	return By;
}

bool FSomaColumnWashes::Gives(const FSomaLiquid& Liquid, TFunctionRef<bool()> bLasts)
{
	// (taken out first: whoever hears of the first may end the column, and this with it)
	const TArray<TPair<TWeakObjectPtr<AActor>, FSomaLiquidWash>, TInlineAllocator<2>> Now = MoveTemp(Round);
	Round.Reset();
	for (const TPair<TWeakObjectPtr<AActor>, FSomaLiquidWash>& Each : Now)
	{
		USomaFluidComponent::RunsOver(Each.Key.Get(), Liquid, Each.Value);
		if (!bLasts())
		{
			return false;
		}
	}
	return true;
}
