#include "SomaLiquidGuests.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "SomaFluidComponent.h"
#include "SomaOwnMesh.h"

void FSomaLiquidGuest::Takes(USceneComponent& Whom)
{
	const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(&Whom);
	UPrimitiveComponent* Thing = Cast<UPrimitiveComponent>(&Whom);
	Is = &Whom;
	Of[0] = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	Of[1] = Mesh ? Mesh->GetPhysicsAsset() : nullptr;
	Shapes.Reset();
	if (Mesh)
	{
		Shapes = SomaLiquidGuests::ShapesOf(*Mesh);
	}
	else if (const UBodySetup* Setup = Thing ? Thing->GetBodySetup() : nullptr)
	{
		SomaLiquidGuests::Rods(Setup->AggGeom, Whom.GetComponentScale(), INDEX_NONE, Shapes);
	}
}

bool FSomaLiquidGuest::IsThere() const
{
	const USkeletalMeshComponent* Mesh = bTold ? nullptr : Cast<USkeletalMeshComponent>(Is.Get());
	return Is.IsValid() && (!Mesh || SomaLiquidGuests::IsDrawn(*Mesh));
}

bool FSomaLiquidGuest::Carried(const FShape& Shape, FTransform& Out) const
{
	const USceneComponent* Its = Is.Get();
	const USkeletalMeshComponent* Mesh = Shape.Bone == INDEX_NONE ? nullptr : Cast<USkeletalMeshComponent>(Its);
	if (!Its || (Shape.Bone != INDEX_NONE && !(Mesh && Mesh->GetComponentSpaceTransforms().IsValidIndex(Shape.Bone))))
	{
		return false;
	}
	Out = Mesh ? Mesh->GetBoneTransform(Shape.Bone) : Its->GetComponentTransform();
	return true;
}

bool FSomaLiquidGuest::Places(const FShape& Shape, FVector& OutA, FVector& OutB) const
{
	FTransform At;
	if (!Carried(Shape, At))
	{
		return false;
	}
	OutA = bTold ? At.TransformPosition(Shape.A) : At.TransformPositionNoScale(Shape.A);
	OutB = bTold ? At.TransformPosition(Shape.B) : At.TransformPositionNoScale(Shape.B);
	return true;
}

bool FSomaLiquidGuest::Moves(const FShape& Shape, const FVector& A, const FVector& B, FVector& OutA, FVector& OutB) const
{
	const UPrimitiveComponent* Its = Cast<UPrimitiveComponent>(Is.Get());
	const USkeletalMeshComponent* Mesh = Shape.Bone == INDEX_NONE ? nullptr : Cast<USkeletalMeshComponent>(Its);
	const FName Bone = Mesh ? Mesh->GetBoneName(Shape.Bone) : NAME_None;
	if (!Its || !Its->IsSimulatingPhysics(Bone))
	{
		return false;
	}
	OutA = Its->GetPhysicsLinearVelocityAtPoint(A, Bone);
	OutB = Its->GetPhysicsLinearVelocityAtPoint(B, Bone);
	return true;
}

FSphere FSomaLiquidGuest::Round() const
{
	const USceneComponent* Its = Is.Get();
	if (!Its)
	{
		return FSphere(ForceInit);
	}
	FVector A, B;
	if (bTold && Shapes.Num() > 0 && Places(Shapes[0], A, B))
	{
		return FSphere(0.5 * (A + B), 0.5 * FVector::Dist(A, B) + Shapes[0].Radius);
	}
	return Its->Bounds.GetSphere();
}

bool SomaLiquidGuests::IsDrawn(const USkeletalMeshComponent& Mesh)
{
	const AActor* Whose = Mesh.GetOwner();
	return Mesh.IsVisible() && !(Whose && Whose->IsHidden());
}

bool SomaLiquidGuests::MayGoIn(const USkeletalMeshComponent* Mesh)
{
	return IsValid(Mesh) && Mesh->GetOwner() && Mesh->IsRegistered() && Mesh->GetSkeletalMeshAsset() && Mesh->GetPhysicsAsset() && !Mesh->LeaderPoseComponent.IsValid()
		&& !Mesh->ComponentHasTag(USomaFluidComponent::PoursThroughTag);
}

int32 SomaLiquidGuests::Speaks(const USkeletalMeshComponent& Mesh)
{
	return (IsDrawn(Mesh) ? 100000 : 0) + Mesh.GetPhysicsAsset()->SkeletalBodySetups.Num();
}

USkeletalMeshComponent* SomaLiquidGuests::Of(const AActor& Who)
{
	TInlineComponentArray<USkeletalMeshComponent*> Meshes(&Who);
	USkeletalMeshComponent* Most = nullptr;
	for (USkeletalMeshComponent* Each : Meshes)
	{
		if (MayGoIn(Each) && (!Most || Speaks(*Each) > Speaks(*Most)))
		{
			Most = Each;
		}
	}
	return Most;
}

/**
 * The shapes of something in physics as rods with round ends: a capsule as it is, and a ball; a box, or the box round a hull, along its longest side, as thick as a round rod of the same section, and as long
 * as leaves it the same volume.
 */
void SomaLiquidGuests::Rods(const FKAggregateGeom& Geom, const FVector& Scale, int32 Bone, TArray<FSomaLiquidGuest::FShape>& Into)
{
	const FVector Wide = Scale.GetAbs();
	const auto Adds = [&Into, Bone](const FVector& A, const FVector& B, double Radius)
	{
		if (Radius >= 0.2)
		{
			Into.Add({ Bone, A, B, Radius });
		}
	};
	const auto Boxes = [&Adds, &Scale, &Wide](const FTransform& In, const FVector& Its)
	{
		const FVector Half = Its * Wide;
		const int32 Long = Half.X >= Half.Y && Half.X >= Half.Z ? 0 : Half.Y >= Half.Z ? 1 : 2;
		const double Stout = FMath::Sqrt(4.0 * Half[(Long + 1) % 3] * Half[(Long + 2) % 3] / UE_DOUBLE_PI);
		FVector Axis = FVector::ZeroVector;
		Axis[Long] = FMath::Max(Half[Long] - 2.0 * Stout / 3.0, 0.0);
		const FVector Middle = In.GetLocation() * Scale, Along = In.GetRotation().RotateVector(Axis);
		Adds(Middle - Along, Middle + Along, Stout);
	};
	for (const FKSphereElem& Elem : Geom.SphereElems)
	{
		Adds(Elem.Center * Scale, Elem.Center * Scale, double(Elem.Radius) * Wide.GetMin());
	}
	for (const FKSphylElem& Elem : Geom.SphylElems)
	{
		const FVector Half = Elem.Rotation.RotateVector(FVector(0.0, 0.0, 0.5 * double(Elem.Length)));
		Adds((Elem.Center - Half) * Scale, (Elem.Center + Half) * Scale, double(Elem.Radius) * FMath::Max(Wide.X, Wide.Y));
	}
	for (const FKTaperedCapsuleElem& Elem : Geom.TaperedCapsuleElems)
	{
		const FVector Half = Elem.Rotation.RotateVector(FVector(0.0, 0.0, 0.5 * double(Elem.Length)));
		Adds((Elem.Center - Half) * Scale, (Elem.Center + Half) * Scale, 0.5 * double(Elem.Radius0 + Elem.Radius1) * FMath::Max(Wide.X, Wide.Y));
	}
	for (const FKBoxElem& Elem : Geom.BoxElems)
	{
		Boxes(FTransform(Elem.Rotation, Elem.Center), 0.5 * FVector(Elem.X, Elem.Y, Elem.Z));
	}
	for (const FKConvexElem& Elem : Geom.ConvexElems)
	{
		const FTransform In = Elem.GetTransform();
		Boxes(FTransform(In.GetRotation(), In.TransformPosition(Elem.ElemBox.GetCenter())), Elem.ElemBox.GetExtent());
	}
}

/**
 * Each of somebody's rods as thick as they are there with their flesh on: as far as their skin at rest lies from its middle, on average. (The shapes of a physics asset often lie well within the skin, and what
 * leaves from beside them would come out of the flesh.) A mesh that can't be read leaves them as they are.
 */
static void SomaLiquidFlesh(const USkeletalMeshComponent& Mesh, TArray<FSomaLiquidGuest::FShape>& Shapes)
{
	const USkeletalMesh* Asset = Mesh.GetSkeletalMeshAsset();
	const UPhysicsAsset* Physics = Mesh.GetPhysicsAsset();
	FSomaOwnMesh Skin;
	FString Why;
	if (!Asset || !Physics || !Skin.Read(Mesh, Why))
	{
		return;
	}
	const FReferenceSkeleton& Bones = Asset->GetRefSkeleton();
	const TArray<FTransform>& Pose = Bones.GetRefBonePose();
	// Where each bone rests, and to whose shapes the flesh on it belongs: its own, or those of the nearest above it that has some.
	TArray<FTransform> Rests;
	TArray<int32> FleshOf;
	for (int32 b = 0; b < Bones.GetNum() && Pose.IsValidIndex(b); ++b)
	{
		const int32 Above = Bones.GetParentIndex(b);
		Rests.Add(Rests.IsValidIndex(Above) ? Pose[b] * Rests[Above] : Pose[b]);
		FleshOf.Add(Physics->FindBodyIndex(Bones.GetBoneName(b)) != INDEX_NONE ? b : FleshOf.IsValidIndex(Above) ? FleshOf[Above] : INDEX_NONE);
	}
	const FVector Scale = Mesh.GetComponentScale();
	TArray<FVector2D> Sums;
	Sums.Init(FVector2D::ZeroVector, Shapes.Num());
	for (int32 v = 0; v < Skin.RefAt.Num(); ++v)
	{
		int32 Most = 4 * v;
		for (int32 k = Most + 1; k < 4 * v + 4; ++k)
		{
			Most = Skin.Weights[k] > Skin.Weights[Most] ? k : Most;
		}
		const int32 Bone = FleshOf.IsValidIndex(Skin.Bones[Most]) ? FleshOf[Skin.Bones[Most]] : INDEX_NONE;
		if (Bone == INDEX_NONE)
		{
			continue;
		}
		const FVector At = Rests[Bone].InverseTransformPosition(FVector(Skin.RefAt[v])) * Scale;
		// (it counts for the nearest of that bone's rods, and only beside it: past an end is the next one's joint)
		int32 Nearest = INDEX_NONE;
		double Least = 0.0, Far = 0.0;
		bool bBeside = false;
		for (int32 s = 0; s < Shapes.Num(); ++s)
		{
			const FSomaLiquidGuest::FShape& Shape = Shapes[s];
			if (Shape.Bone != Bone)
			{
				continue;
			}
			const FVector Along = Shape.B - Shape.A;
			const double Length = Along.SizeSquared(), Part = Length > 1.0 ? ((At - Shape.A) | Along) / Length : 0.5;
			const double Away = FVector::Dist(At, Shape.A + Along * FMath::Clamp(Part, 0.0, 1.0));
			if (Nearest == INDEX_NONE || Away - Shape.Radius < Least)
			{
				Nearest = s;
				Least = Away - Shape.Radius;
				Far = Away;
				bBeside = Part >= 0.0 && Part <= 1.0;
			}
		}
		if (Nearest != INDEX_NONE && bBeside)
		{
			Sums[Nearest] += FVector2D(Far, 1.0);
		}
	}
	for (int32 s = 0; s < Shapes.Num(); ++s)
	{
		if (Sums[s].Y >= 8.0)
		{
			Shapes[s].Radius = FMath::Clamp(Sums[s].X / Sums[s].Y, Shapes[s].Radius, 2.0 * Shapes[s].Radius);
		}
	}
}

TArray<FSomaLiquidGuest::FShape> SomaLiquidGuests::ShapesOf(const USkeletalMeshComponent& Mesh)
{
	struct FKnown
	{
		TWeakObjectPtr<const USkeletalMesh> Asset;
		TWeakObjectPtr<const UPhysicsAsset> Physics;
		FVector Scale = FVector::OneVector;
		TArray<FSomaLiquidGuest::FShape> Shapes;
	};
	static TArray<FKnown> Known;
	check(IsInGameThread());
	const USkeletalMesh* Asset = Mesh.GetSkeletalMeshAsset();
	const UPhysicsAsset* Physics = Mesh.GetPhysicsAsset();
	if (!Asset || !Physics)
	{
		return {};
	}
	const FVector Scale = Mesh.GetComponentScale();
	Known.RemoveAll([](const FKnown& Each) { return !Each.Asset.IsValid() || !Each.Physics.IsValid(); });
	if (const FKnown* Its = Known.FindByPredicate([&](const FKnown& Each) { return Each.Asset == Asset && Each.Physics == Physics && Each.Scale.Equals(Scale, 1.e-3); }))
	{
		return Its->Shapes;
	}
	FKnown& New = Known.AddDefaulted_GetRef();
	New.Asset = Asset;
	New.Physics = Physics;
	New.Scale = Scale;
	for (const USkeletalBodySetup* Setup : Physics->SkeletalBodySetups)
	{
		const int32 Bone = Setup ? Asset->GetRefSkeleton().FindBoneIndex(Setup->BoneName) : INDEX_NONE;
		if (Bone != INDEX_NONE)
		{
			Rods(Setup->AggGeom, Scale, Bone, New.Shapes);
		}
	}
	SomaLiquidFlesh(Mesh, New.Shapes);
	return New.Shapes;
}
