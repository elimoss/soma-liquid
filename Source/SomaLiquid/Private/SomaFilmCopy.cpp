#include "SomaFilmCopy.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SomaLiquids.h"
#include "SomaWetMap.h"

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
	for (const FIntPoint& Each : Slots)
	{
		if (Each.X < Mesh->GetNumMaterials() && Coats.IsValidIndex(Each.Y))
		{
			Mesh->SetOverlayMaterial(Coats[Each.Y], true, Each.X);
		}
	}
	Mesh->AddAssetUserData(this);
	return true;
}

void USomaFilmCopy::TakeOff(USkinnedMeshComponent* Mesh)
{
	const USomaFilmCopy* const Had = Mesh ? Mesh->GetAssetUserData<USomaFilmCopy>() : nullptr;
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
	Mesh->RemoveUserDataOfClass(USomaFilmCopy::StaticClass());
}
