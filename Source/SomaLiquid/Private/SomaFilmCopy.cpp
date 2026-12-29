#include "SomaFilmCopy.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SomaLiquids.h"
#include "SomaThickCoat.h"
#include "SomaWetMap.h"
#include "UObject/Package.h"

USomaFilmCopy* USomaFilmCopy::Take(USkinnedMeshComponent* From)
{
	const TSharedPtr<FSomaWetMap> Map = From ? FSomaWetMap::Find(From) : nullptr;
	USomaFilmCopy* const Made = Map.IsValid() ? Map->Copies() : nullptr;
	return Made || !From ? Made : From->GetAssetUserData<USomaFilmCopy>();
}

bool USomaFilmCopy::Fits(const USkinnedMeshComponent* Mesh) const
{
	return Mesh && Of && Mesh->GetSkinnedAsset() == Of;
}

bool USomaFilmCopy::ShowOn(USkinnedMeshComponent* Mesh)
{
	if (!Fits(Mesh))
	{
		return false;
	}
	TakeOff(Mesh);
	if (Turns.IsValid() && On.IsValid())
	{
		return Another()->ShowOn(Mesh);
	}
	for (const FIntPoint& Each : Slots)
	{
		if (Each.X < Mesh->GetNumMaterials() && Coats.IsValidIndex(Each.Y))
		{
			Mesh->SetOverlayMaterial(Coats[Each.Y], true, Each.X);
		}
	}
	Mesh->AddAssetUserData(this);
	if (Turns.IsValid())
	{
		On = Mesh;
		Turns->Follows(*Mesh);
		EachTick = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &USomaFilmCopy::Follows);
	}
	return true;
}

USomaFilmCopy* USomaFilmCopy::Another() const
{
	USomaFilmCopy* const Made = NewObject<USomaFilmCopy>(GetTransientPackage(), NAME_None, RF_Transient);
	Made->Of = Of;
	Made->Picture = Picture;
	Made->Volume = Volume;
	Made->DriesIn = DriesIn;
	Made->Slots = Slots;
	Made->Looks = Looks;
	Made->Thick = Thick;
	Made->Turns = Turns->Another();
	for (const UMaterialInstanceDynamic* const Each : Coats)
	{
		UMaterialInstanceDynamic* const Is = UMaterialInstanceDynamic::Create(Each->Parent, Made);
		Is->CopyParameterOverrides(const_cast<UMaterialInstanceDynamic*>(Each));
		Made->Turns->Dresses(*Is);
		Made->Coats.Add(Is);
	}
	return Made;
}

void USomaFilmCopy::Follows(UWorld* World, ELevelTick, float)
{
	const USkinnedMeshComponent* const Mesh = On.Get();
	if (Mesh && Mesh->GetWorld() == World && Fits(Mesh))
	{
		Turns->Follows(*Mesh);
	}
}

void USomaFilmCopy::BeginDestroy()
{
	FWorldDelegates::OnWorldPostActorTick.Remove(EachTick);
	Super::BeginDestroy();
}

void USomaFilmCopy::TakeOff(USkinnedMeshComponent* Mesh)
{
	USomaFilmCopy* const Had = Mesh ? Mesh->GetAssetUserData<USomaFilmCopy>() : nullptr;
	if (!Had)
	{
		return;
	}
	for (const FIntPoint& Each : Had->Slots)
	{
		if (Mesh->GetOverlayMaterial(true, Each.X) == Had->Coats[Each.Y])
		{
			Mesh->SetOverlayMaterial(nullptr, true, Each.X);
		}
	}
	FWorldDelegates::OnWorldPostActorTick.Remove(Had->EachTick);
	Had->EachTick.Reset();
	Had->On.Reset();
	Mesh->RemoveUserDataOfClass(USomaFilmCopy::StaticClass());
}
