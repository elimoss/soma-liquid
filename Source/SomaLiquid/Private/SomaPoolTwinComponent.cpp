#include "SomaPoolTwinComponent.h"

#include "Engine/CollisionProfile.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SomaLiquidComponent.h"
#include "SomaLiquidTwinComponent.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquids.h"

USomaPoolTwinComponent::USomaPoolTwinComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	SetGenerateOverlapEvents(false);
	Mobility = EComponentMobility::Movable;
	CastShadow = false;
	bUseAsOccluder = false;
	bReceivesDecals = false;
	SetCanEverAffectNavigation(false);
	// (not drawn, and there for the light that goes round: which is what mirrors show)
	bHiddenInGame = true;
	bAffectIndirectLightingWhileHidden = true;
}

void USomaPoolTwinComponent::OnUnregister()
{
	if (UProceduralMeshComponent* Shown = Kept.Get())
	{
		Shown->SetVisibleInRayTracing(true);
	}
	Kept.Reset();
	Super::OnUnregister();
}

void USomaPoolTwinComponent::Dress()
{
	const USomaLiquidComponent* Pool = Of.Get();
	const UProceduralMeshComponent* Shown = Pool ? Pool->GetDrawnSurface() : nullptr;
	UMaterialInterface* Wears = Shown ? Shown->GetMaterial(0) : nullptr;
	if (!Wears)
	{
		return;
	}
	if (USomaLiquidTwinComponent::IsSolid(*Wears))
	{
		// (a game's own, and solid: a mirror shows it as it is)
		Solid = nullptr;
		if (GetMaterial(0) != Wears)
		{
			SetMaterial(0, Wears);
		}
		return;
	}
	UMaterialInterface* Base = USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::TwinPool);
	if (!Base)
	{
		return;
	}
	if (!Solid)
	{
		Solid = UMaterialInstanceDynamic::Create(Base, this);
		SetMaterial(0, Solid);
	}
	USomaLiquidTwinComponent::LookOf(*Wears, *Solid);
	static const FName Rides(TEXT("RidesShow")), Deep(TEXT("Deep"));
	float Shows = 1.f;
	Wears->GetScalarParameterValue(FHashedMaterialParameterInfo(Rides), Shows);
	Solid->SetScalarParameterValue(Rides, Shows);
	Solid->SetScalarParameterValue(Deep, Pool->Depth);
}

void USomaPoolTwinComponent::Take()
{
	const USomaLiquidComponent* Pool = Of.Get();
	UProceduralMeshComponent* Shown = Pool ? Pool->GetDrawnSurface() : nullptr;
	const FProcMeshSection* Is = Shown ? Shown->GetProcMeshSection(0) : nullptr;
	if (!Is || Is->ProcVertexBuffer.IsEmpty())
	{
		if (GetNumSections() > 0)
		{
			ClearAllMeshSections();
		}
		Stamp = 0;
		return;
	}
	if (Shown->bVisibleInRayTracing)
	{
		Shown->SetVisibleInRayTracing(false);
		Kept = Shown;
	}
	if (Stamp == Pool->GetSurfaceStamp())
	{
		return;
	}
	Stamp = Pool->GetSurfaceStamp();
	const int32 Num = Is->ProcVertexBuffer.Num();
	TArray<FVector> Points, Faces;
	TArray<FColor> Colours;
	Points.Reserve(Num);
	Faces.Reserve(Num);
	Colours.Reserve(Num);
	for (const FProcMeshVertex& Each : Is->ProcVertexBuffer)
	{
		Points.Add(Each.Position);
		Faces.Add(Each.Normal);
		Colours.Add(Each.Color);
	}
	if (const FProcMeshSection* Mine = GetProcMeshSection(0); Mine && Mine->ProcVertexBuffer.Num() == Num)
	{
		UpdateMeshSection(0, Points, Faces, TArray<FVector2D>(), Colours, TArray<FProcMeshTangent>());
	}
	else
	{
		TArray<FVector2D> Pattern;
		Pattern.Reserve(Num);
		for (const FProcMeshVertex& Each : Is->ProcVertexBuffer)
		{
			Pattern.Add(Each.UV0);
		}
		CreateMeshSection(0, Points, TArray<int32>(Is->ProcIndexBuffer), Faces, Pattern, Colours, TArray<FProcMeshTangent>(), false);
	}
	// (the pictures its light is kept on are of a moment ago)
	InvalidateLumenSurfaceCache();
}
