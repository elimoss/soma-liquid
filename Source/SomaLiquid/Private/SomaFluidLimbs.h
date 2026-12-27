#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

class USkeletalMeshComponent;

/**
 * A body as the liquid pushes it: so many parts, each with a body of its own in physics, that hang together as the bones of a mesh do.
 * Here those are the bodies that a skeletal mesh has by its physics asset. A plugin whose bodies are more than that (they stand on
 * their legs, and stagger) makes one of its own and hands it over (USomaFluidComponent::LimbsOf).
 */
class SOMALIQUID_API FSomaFluidLimbs
{
public:
	explicit FSomaFluidLimbs(USkeletalMeshComponent* Mesh);
	virtual ~FSomaFluidLimbs() = default;

	/** The mesh whose physics it is. None: it is there no longer. */
	virtual USkeletalMeshComponent* GetMesh() const;
	virtual int32 Num() const;
	/** The bone that a part goes by, and where it is (the world). False: it isn't there now. */
	virtual bool Get(int32 Part, FName& OutBone, FVector& OutAt) const;
	/** How heavy a part is (kg). */
	virtual double MassOf(int32 Part) const;
	/** Physics moves it at all times, whatever each of its bodies says of itself. */
	virtual bool IsMoved() const { return false; }
	/** It has been given a blow (kg cm/s), which its parts have had by now: the hardest on the one of that bone. */
	virtual void Struck(FName Bone, const FVector& Blow) {}
	/** It is being pushed so hard, for longer than a blow (N); nothing: no longer. */
	virtual void Pushed(const UObject* By, const FVector& Force) {}

private:
	TWeakObjectPtr<USkeletalMeshComponent> Its;
	TArray<FName> Bones;
};
