#include "SomaFluidLimbs.h"

#include "Components/SkeletalMeshComponent.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

FSomaFluidLimbs::FSomaFluidLimbs(USkeletalMeshComponent* Mesh) : Its(Mesh)
{
	if (const UPhysicsAsset* Asset = Mesh ? Mesh->GetPhysicsAsset() : nullptr)
	{
		for (const USkeletalBodySetup* Each : Asset->SkeletalBodySetups)
		{
			if (Each && Mesh->GetBodyInstance(Each->BoneName))
			{
				Bones.Add(Each->BoneName);
			}
		}
	}
}

USkeletalMeshComponent* FSomaFluidLimbs::GetMesh() const
{
	return Its.Get();
}

int32 FSomaFluidLimbs::Num() const
{
	return Bones.Num();
}

bool FSomaFluidLimbs::Get(int32 Part, FName& OutBone, FVector& OutAt) const
{
	const USkeletalMeshComponent* Mesh = Its.Get();
	const FBodyInstance* Body = Mesh && Bones.IsValidIndex(Part) ? Mesh->GetBodyInstance(Bones[Part]) : nullptr;
	if (!Body)
	{
		return false;
	}
	OutBone = Bones[Part];
	OutAt = Body->GetCOMPosition();
	return true;
}

double FSomaFluidLimbs::MassOf(int32 Part) const
{
	const USkeletalMeshComponent* Mesh = Its.Get();
	const FBodyInstance* Body = Mesh && Bones.IsValidIndex(Part) ? Mesh->GetBodyInstance(Bones[Part]) : nullptr;
	return Body ? double(Body->GetBodyMass()) : 0.0;
}
