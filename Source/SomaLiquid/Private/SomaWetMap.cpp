#include "SomaWetMap.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "RHI.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SomaFilmCopy.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquids.h"
#include "SomaLiquidLog.h"
#include "SomaOwnMesh.h"
#include "SomaThickCoat.h"
#include "SomaThickCoatGpu.h"
#include "SomaWetMapGpu.h"
#include "SomaWetSeams.h"
#include "TextureResource.h"
#include "UObject/Package.h"

static TAutoConsoleVariable<int32> CVarSomaFluidFilmMap(
	TEXT("soma.FluidFilmMap"), 1,
	TEXT("How the film that liquid leaves on skin is shown. 1: painted into a map over each mesh's own texture, on the graphics chip. 0: by the mesh's vertices and a coarse block of cells, as it was before."));

static TAutoConsoleVariable<int32> CVarSomaFluidFilmPages(
	TEXT("soma.FluidFilmPages"), 1,
	TEXT("1: the map of what a mesh is wetted with has a page for each of the mesh's materials, and for its left and its right, where these have the same places in the texture. 0: it has one, and such a mesh has no map ")
	TEXT("(or only one of its materials shows it), as it was before. Read when the map is made."));

static TAutoConsoleVariable<float> CVarSomaWetTexel(
	TEXT("soma.WetTexel"), 0.18f,
	TEXT("How wide a texel of the map of what a mesh is wetted with may be on the mesh, cm. Read when the map is made."));

static TAutoConsoleVariable<int32> CVarSomaThickCoatSides(
	TEXT("soma.ThickCoatSides"), 1,
	TEXT("1: where a mesh's own material is two-sided, as that of cloth is, a thick coat is drawn on the back of the mesh as well. 0: on its outside only, which is less work for the graphics chip. It counts within a second."));

namespace
{
	TMap<TWeakObjectPtr<const USkinnedMeshComponent>, TWeakPtr<FSomaWetMap>>& SomaWetMapsOn()
	{
		static TMap<TWeakObjectPtr<const USkinnedMeshComponent>, TWeakPtr<FSomaWetMap>> All;
		return All;
	}

	/** Which of the mesh's materials a section of a level of detail is drawn in. */
	int32 SomaWetMapSlot(const USkinnedAsset& Asset, int32 Lod, int32 Section, const FSkelMeshRenderSection& Is)
	{
		const FSkeletalMeshLODInfo* Info = Asset.GetLODInfo(Lod);
		return Info && Info->LODMaterialMap.IsValidIndex(Section) && Info->LODMaterialMap[Section] != INDEX_NONE ? Info->LODMaterialMap[Section] : int32(Is.MaterialIndex);
	}

	/** Whether a coat goes on what one of a mesh's materials draws: what is solid, and no eye (its lids wipe it clean). */
	bool SomaWetMapTakes(const FSomaDrawnSolid& Solid, const UMaterialInterface* Base)
	{
		return Base && Solid.Has(Base) && !Base->GetShadingModels().HasShadingModel(MSM_Eye);
	}

	/** Whether the texture lies mirrored where a vertex is: as the engine has it, for the maps of normals (a pixel is told the same: Parameters.UnMirrored). */
	bool SomaWetMapTurned(const FStaticMeshVertexBuffer& Said, uint32 Vertex)
	{
		return Said.GetTangentData() && Said.VertexTangentZ(Vertex).W < 0.f;
	}

	bool SomaWetMapRead(const USkinnedMeshComponent& Mesh, int32 Lod, TConstArrayView<FVector3f> Rest, TConstArrayView<FVector3f> Faces, TConstArrayView<uint32> Triangles,
		TConstArrayView<int32> VertexOf, FSomaWetMapMesh& Out)
	{
		const USkinnedAsset* Asset = Mesh.GetSkinnedAsset();
		const FSkeletalMeshRenderData* Data = Asset ? Asset->GetResourceForRendering() : nullptr;
		if (!Data || !Data->LODRenderData.IsValidIndex(Lod) || Rest.Num() == 0 || Rest.Num() != Faces.Num() || Triangles.Num() < 3)
		{
			return false;
		}
		const FSkeletalMeshLODRenderData& Has = Data->LODRenderData[Lod];
		const FStaticMeshVertexBuffer& Said = Has.StaticVertexBuffers.StaticMeshVertexBuffer;
		const int32 Num = int32(Has.GetNumVertices());
		if (!Said.GetAllowCPUAccess() || int32(Said.GetNumVertices()) != Num || Said.GetNumTexCoords() == 0 || (VertexOf.Num() == 0 && Rest.Num() != Num))
		{
			return false;
		}
		Out.Rest = TArray<FVector3f>(Rest);
		Out.Faces = TArray<FVector3f>(Faces);
		Out.UV.SetNumUninitialized(Rest.Num());
		Out.Mirrored.SetNumUninitialized(Rest.Num());
		TArray<int32> SectionOf;
		SectionOf.Init(INDEX_NONE, Num);
		TArray<int32> SlotIs;
		const FSomaDrawnSolid Solid(Mesh);
		for (int32 s = 0; s < Has.RenderSections.Num(); ++s)
		{
			const FSkelMeshRenderSection& Section = Has.RenderSections[s];
			const int32 Slot = SomaWetMapSlot(*Asset, Lod, s, Section);
			SlotIs.Add(!Section.bDisabled && SomaWetMapTakes(Solid, Mesh.GetMaterial(Slot)) ? Slot : INDEX_NONE);
			for (int32 v = int32(Section.BaseVertexIndex); v < FMath::Min(int32(Section.BaseVertexIndex + Section.NumVertices), Num); ++v)
			{
				SectionOf[v] = s;
			}
		}
		const auto Own = [&VertexOf](int32 v) { return VertexOf.IsValidIndex(v) ? VertexOf[v] : v; };
		for (int32 v = 0; v < Rest.Num(); ++v)
		{
			if (Own(v) < 0 || Own(v) >= Num)
			{
				return false;
			}
			Out.UV[v] = Said.GetVertexUV(uint32(Own(v)), 0);
			Out.Mirrored[v] = SomaWetMapTurned(Said, uint32(Own(v)));
		}
		Out.Triangles.Reserve(Triangles.Num());
		for (int32 i = 0; i + 2 < Triangles.Num(); i += 3)
		{
			const int32 Section = Triangles[i] < uint32(Rest.Num()) ? SectionOf[Own(int32(Triangles[i]))] : INDEX_NONE;
			if (Section != INDEX_NONE && SlotIs[Section] != INDEX_NONE && Triangles[i + 1] < uint32(Rest.Num()) && Triangles[i + 2] < uint32(Rest.Num()))
			{
				Out.Triangles.Append({ Triangles[i], Triangles[i + 1], Triangles[i + 2] });
				Out.SlotOf.Add(SlotIs[Section]);
			}
		}
		// (some hundreds of places of every section of every level of detail there is, for which materials are the map's)
		for (int32 l = 0; l < Data->LODRenderData.Num(); ++l)
		{
			const FSkeletalMeshLODRenderData& Each = Data->LODRenderData[l];
			const FStaticMeshVertexBuffer& Theirs = Each.StaticVertexBuffers.StaticMeshVertexBuffer;
			const FPositionVertexBuffer& At = Each.StaticVertexBuffers.PositionVertexBuffer;
			if (!Theirs.GetAllowCPUAccess() || !At.GetAllowCPUAccess() || Theirs.GetNumTexCoords() == 0 || At.GetNumVertices() != Theirs.GetNumVertices() || !Theirs.GetTexCoordData() || !At.GetVertexData())
			{
				continue;
			}
			for (int32 s = 0; s < Each.RenderSections.Num(); ++s)
			{
				const FSkelMeshRenderSection& Section = Each.RenderSections[s];
				const int32 Slot = SomaWetMapSlot(*Asset, l, s, Section);
				if (Section.bDisabled || !SomaWetMapTakes(Solid, Mesh.GetMaterial(Slot)))
				{
					continue;
				}
				const uint32 Step = FMath::Max(Section.NumVertices / 300u, 1u), End = FMath::Min(Section.BaseVertexIndex + Section.NumVertices, At.GetNumVertices());
				for (uint32 v = Section.BaseVertexIndex; v < End; v += Step)
				{
					Out.Places.Add({ Slot, SomaWetMapTurned(Theirs, v), Theirs.GetVertexUV(v, 0), At.VertexPosition(v) });
				}
			}
		}
		return Out.SlotOf.Num() > 0;
	}

	FLinearColor SomaWetMapColour(const FSomaLiquidLook& Look, bool bLeft)
	{
		return FLinearColor(Look.CoatColour.R, Look.CoatColour.G, Look.CoatColour.B, FMath::Clamp(bLeft ? Look.CoatShowsLeft : Look.CoatShows, 0.f, 1.f));
	}

	FLinearColor SomaWetMapCoat(const FSomaLiquidLook& Look, bool bOnCloth)
	{
		return FLinearColor(FMath::Clamp(bOnCloth ? FMath::Max(Look.CoatRoughness, Look.CoatRoughnessOnCloth) : Look.CoatRoughness, 0.02f, 1.f), FMath::Clamp(Look.CoatShine, 0.f, 1.f), Look.CoatSheen * Look.Iridescence, Look.CoatGlow * Look.Iridescence * Look.Glows);
	}

	/** What the coat stops of the light that comes up through it from the skin, seen straight on; and how much of a metal it is. */
	FLinearColor SomaWetMapTint(const FSomaLiquidLook& Look)
	{
		const float Deep = FMath::Max(Look.CoatTints, 0.f);
		return FLinearColor(Deep * FMath::Max(Look.Takes.R + Look.Scatters.R, 0.f), Deep * FMath::Max(Look.Takes.G + Look.Scatters.G, 0.f), Deep * FMath::Max(Look.Takes.B + Look.Scatters.B, 0.f), FMath::Clamp(Look.Metal, 0.f, 1.f));
	}

	const TCHAR* const SomaWetMapColours[4] = { TEXT("Film0Colour"), TEXT("Film1Colour"), TEXT("Film2Colour"), TEXT("Film3Colour") };
	const TCHAR* const SomaWetMapCoats[4] = { TEXT("Film0Coat"), TEXT("Film1Coat"), TEXT("Film2Coat"), TEXT("Film3Coat") };
	const TCHAR* const SomaWetMapTints[4] = { TEXT("Film0Tint"), TEXT("Film1Tint"), TEXT("Film2Tint"), TEXT("Film3Tint") };
	/** Of a thick coat of each: its colour, with how much of it shows; how rough it is, how much it throws back, how much of the rim's colour it has seen at a slant, and whether there is one at all. */
	const TCHAR* const SomaWetMapThickColours[4] = { TEXT("Thick0Colour"), TEXT("Thick1Colour"), TEXT("Thick2Colour"), TEXT("Thick3Colour") };
	const TCHAR* const SomaWetMapThickCoats[4] = { TEXT("Thick0Coat"), TEXT("Thick1Coat"), TEXT("Thick2Coat"), TEXT("Thick3Coat") };
}

bool FSomaWetMap::FCoat::Has(const UMaterialInterface* Material) const
{
	return Material && (Material == Is.Get() || Material == Thick.Get());
}

TSharedPtr<const FSomaLiquidLook> FSomaWetMap::ThickLook(const FSomaLiquidLook& Look, const TSharedPtr<const FSomaLiquidLook>& Had)
{
	if (Look.CoatThick <= 0.f)
	{
		return nullptr;
	}
	// (a look is numbers and colours and nothing else, so it can be compared as a whole)
	return Had.IsValid() && FMemory::Memcmp(Had.Get(), &Look, sizeof(FSomaLiquidLook)) == 0 ? Had : MakeShared<const FSomaLiquidLook>(Look);
}

bool FSomaWetMap::CanBe()
{
	return CVarSomaFluidFilmMap.GetValueOnGameThread() != 0 && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5 && FApp::CanEverRender() && USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::FilmMap) != nullptr;
}

TSharedPtr<FSomaWetMap> FSomaWetMap::Find(const USkinnedMeshComponent* Mesh)
{
	const TWeakPtr<FSomaWetMap>* Had = SomaWetMapsOn().Find(Mesh);
	const TSharedPtr<FSomaWetMap> Is = Had ? Had->Pin() : nullptr;
	return Is.IsValid() && Is->Drew.Get() == Mesh->GetSkinnedAsset() ? Is : nullptr;
}

TSharedPtr<FSomaWetMap> FSomaWetMap::Of(USkinnedMeshComponent* Mesh, int32 Lod, TConstArrayView<FVector3f> Rest, TConstArrayView<FVector3f> Faces, TConstArrayView<uint32> Triangles, TConstArrayView<int32> VertexOf,
	bool bCloth)
{
	check(IsInGameThread());
	if (!Mesh || !CanBe())
	{
		return nullptr;
	}
	if (const TSharedPtr<FSomaWetMap> Had = Find(Mesh))
	{
		return Had;
	}
	if (const TWeakPtr<FSomaWetMap>* Before = SomaWetMapsOn().Find(Mesh))
	{
		// (laid out for the mesh it drew before. Whoever has it still finds that it fails.)
		if (const TSharedPtr<FSomaWetMap> Old = Before->Pin())
		{
			Old->TakeOff();
			Old->Leaves();
			Old->bReady = false;
			Old->bFailed = true;
		}
	}
	for (auto It = SomaWetMapsOn().CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	const TSharedRef<FSomaWetMapMesh, ESPMode::ThreadSafe> Read = MakeShared<FSomaWetMapMesh, ESPMode::ThreadSafe>();
	if (!SomaWetMapRead(*Mesh, Lod, Rest, Faces, Triangles, VertexOf, *Read))
	{
		return nullptr;
	}
	const TSharedPtr<FSomaWetMap> Made = MakeShared<FSomaWetMap>();
	Made->Mesh = Mesh;
	Made->Drew = Mesh->GetSkinnedAsset();
	Made->Read = Read;
	Made->LodOf = Lod;
	Made->VertexIs = TArray<int32>(VertexOf);
	Made->SlotAt.Init(INDEX_NONE, Read->Rest.Num());
	for (int32 i = 0; i < Read->Triangles.Num(); ++i)
	{
		Made->SlotAt[int32(Read->Triangles[i])] = Read->SlotOf[i / 3];
	}
	Made->bOnCloth = bCloth;
	if (!bCloth)
	{
		SomaWetSeams::Notes(*Mesh, *Read);
	}
	for (const TPair<TWeakObjectPtr<const USkinnedMeshComponent>, TWeakPtr<FSomaWetMap>>& Other : SomaWetMapsOn())
	{
		const TSharedPtr<FSomaWetMap> Its = Other.Value.Pin();
		if (Its.IsValid() && Its->Four.IsValid() && !Its->bOnCloth && !bCloth && Other.Key.IsValid() && Mesh->GetOwner() && Other.Key->GetOwner() == Mesh->GetOwner())
		{
			Made->Four = Its->Four;
			break;
		}
	}
	if (!Made->Four.IsValid())
	{
		Made->Four = MakeShared<FFour>();
	}
	Made->Four->Maps.Add(Made.Get());
	Made->Gpu = MakeShared<FSomaWetMapGpu, ESPMode::ThreadSafe>();
	Made->bAsked = true;
	// (A material that was made before there were pages reads the whole map: with that one it has one page.)
	FLinearColor Page;
	const bool bPages = CVarSomaFluidFilmPages.GetValueOnGameThread() != 0 && USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::FilmMap)->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("WetPage")), Page);
	Made->Laying = UE::Tasks::Launch(TEXT("SomaWetMapLay"), [Of = Made->Gpu, Read, Texel = CVarSomaWetTexel.GetValueOnGameThread(), bPages]() { return Of->Lay(*Read, Texel, bPages); });
	SomaWetMapsOn().Add(Mesh, Made);
	static const FDelegateHandle Each = FWorldDelegates::OnWorldPostActorTick.AddLambda([](UWorld* World, ELevelTick Kind, float DeltaTime)
	{
		if (World && Kind != LEVELTICK_TimeOnly && Kind != LEVELTICK_PauseTick)
		{
			ThickenAll(World, DeltaTime);
		}
	});
	return Made;
}

TSharedPtr<FSomaWetMap> FSomaWetMap::OfWorn(USkinnedMeshComponent* Mesh, int32 Num)
{
	const USkinnedAsset* Asset = Mesh ? Mesh->GetSkinnedAsset() : nullptr;
	const FSkeletalMeshRenderData* Data = Asset ? Asset->GetResourceForRendering() : nullptr;
	const FStaticMeshVertexBuffers* Made = Data && Data->LODRenderData.Num() > 0 ? &Data->LODRenderData[0].StaticVertexBuffers : nullptr;
	if (Num <= 0 || !Made || !Made->PositionVertexBuffer.GetAllowCPUAccess() || !Made->PositionVertexBuffer.GetVertexData() || !Made->StaticMeshVertexBuffer.GetAllowCPUAccess()
		|| !Made->StaticMeshVertexBuffer.GetTangentData() || int32(Made->PositionVertexBuffer.GetNumVertices()) != Num || int32(Made->StaticMeshVertexBuffer.GetNumVertices()) != Num)
	{
		return nullptr;
	}
	TArray<FVector3f> Rest, Faces;
	Rest.Reserve(Num);
	Faces.Reserve(Num);
	for (int32 v = 0; v < Num; ++v)
	{
		Rest.Add(Made->PositionVertexBuffer.VertexPosition(uint32(v)));
		Faces.Add(FVector3f(Made->StaticMeshVertexBuffer.VertexTangentZ(uint32(v))));
	}
	TArray<uint32> Triangles;
	Data->LODRenderData[0].MultiSizeIndexContainer.GetIndexBuffer(Triangles);
	return Of(Mesh, 0, Rest, Faces, Triangles, TConstArrayView<int32>(), true);
}

FSomaWetMap::~FSomaWetMap()
{
	TakeOff();
	Leaves();
}

void FSomaWetMap::Leaves()
{
	if (Four.IsValid())
	{
		Four->Maps.Remove(this);
		for (FFour::FChannel& Each : Four->Each)
		{
			Each.Users.RemoveAll([this](const FFour::FUser& User) { return User.On == this; });
		}
	}
}

void FSomaWetMap::Dresses(int32 Channel)
{
	for (const FCoat& Coat : Coats)
	{
		const FFour::FChannel& Is = Four->Each[Channel];
		Coat.Is->SetVectorParameterValue(SomaWetMapColours[Channel], Is.Colour);
		Coat.Is->SetVectorParameterValue(SomaWetMapCoats[Channel], Is.Coat);
		Coat.Is->SetVectorParameterValue(SomaWetMapTints[Channel], Is.Tint);
		if (UMaterialInstanceDynamic* const Its = Coat.Thick.Get())
		{
			// (what light does inside a coat goes by the first liquid that has one, and how its surface looks by each)
			const FSomaLiquidLook* const Look = Is.Thick.Get();
			if (Look && &Is == Four->Each.FindByPredicate([](const FFour::FChannel& One) { return One.Thick.IsValid(); }))
			{
				USomaLiquidMaterials::ApplyLook(Its, *Look);
			}
			Its->SetVectorParameterValue(SomaWetMapColours[Channel], Is.Colour);
			Its->SetVectorParameterValue(SomaWetMapCoats[Channel], Is.Coat);
			Its->SetVectorParameterValue(SomaWetMapTints[Channel], Is.Tint);
			Its->SetVectorParameterValue(SomaWetMapThickColours[Channel], Look ? FLinearColor(Look->Colour.R, Look->Colour.G, Look->Colour.B, FMath::Clamp(Look->Shows, 0.f, 1.f)) : FLinearColor(0.f, 0.f, 0.f, 0.f));
			Its->SetVectorParameterValue(SomaWetMapThickCoats[Channel], Look ? FLinearColor(FMath::Clamp(Look->CoatRoughnessThick, 0.02f, 1.f), FMath::Clamp(Look->CoatShineThick, 0.f, 1.f), FMath::Clamp(Look->RimBy, 0.f, 1.f), 1.f) : FLinearColor(0.f, 0.f, 0.f, 0.f));
		}
	}
}

void FSomaWetMap::Turns()
{
	for (const FCoat& Coat : Coats)
	{
		const FVector4f &Plain = Coat.Pages[bTurned ? 1 : 0], &Mirrored = Coat.Pages[bTurned ? 0 : 1];
		for (UMaterialInstanceDynamic* const Its : { Coat.Is.Get(), Coat.Thick.Get() })
		{
			if (Its)
			{
				Its->SetVectorParameterValue(TEXT("WetPage"), FLinearColor(Plain.X, Plain.Y, Plain.Z, Plain.W));
				Its->SetVectorParameterValue(TEXT("WetPageMirrored"), FLinearColor(Mirrored.X, Mirrored.Y, Mirrored.Z, Mirrored.W));
			}
		}
	}
}

UMaterialInstanceDynamic* FSomaWetMap::CoatOf(int32 Slot) const
{
	const FCoat* Its = Coats.FindByPredicate([Plain = Gpu->PageOf(Slot, false), Mirrored = Gpu->PageOf(Slot, true)](const FCoat& Coat) { return Coat.Pages[0] == Plain && Coat.Pages[1] == Mirrored; });
	return Its ? Its->Drawn() : nullptr;
}

FVector2f FSomaWetMap::PlaceOf(int32 Slot, bool bMirrored, const FVector2f& UV) const
{
	return bReady ? FSomaWetMapGpu::PlaceOn(Gpu->PageOf(Slot, bMirrored), Gpu->Size(), UV) : UV;
}

void FSomaWetMap::TakeOff()
{
	USkinnedMeshComponent* Theirs = Mesh.Get();
	for (const int32 Slot : On)
	{
		const UMaterialInterface* Over = Theirs ? Theirs->GetOverlayMaterial(true, Slot) : nullptr;
		if (Over && Coats.ContainsByPredicate([Over](const FCoat& Coat) { return Coat.Has(Over); }))
		{
			Theirs->SetOverlayMaterial(nullptr, true, Slot);
		}
	}
	On.Reset();
}

bool FSomaWetMap::IsLaid()
{
	// (with a fixed time step, as in a test or a film, the frame waits for it: the same run then gives the same result every time)
	if (bLaid || bFailed || !bAsked || (!Laying.IsCompleted() && !FApp::UseFixedTimeStep()))
	{
		return bLaid;
	}
	bLaid = Laying.GetResult(); // (waits for the task)
	UE_LOG(LogSomaLiquid, Log, TEXT("%s: a map of what wets it, %d by %d%s, %d texels of %.2f cm in %d tiles that reach %.2f cm, %.1f%% of it twice; shown by %d of its %d materials%s"), Mesh.IsValid() ? *Mesh->GetPathName() : TEXT("(gone)"),
		Gpu->Size().X, Gpu->Size().Y, Gpu->NumPages() > 1 ? *FString::Printf(TEXT(" in %d pages"), Gpu->NumPages()) : TEXT(""), Gpu->NumTexels(), Gpu->TexelWide(), Gpu->NumTiles(), Gpu->Reaches(), 100.f * Gpu->Doubled(), Gpu->Slots().Num(), Mesh.IsValid() ? Mesh->GetNumMaterials() : 0,
		bLaid ? TEXT("") : TEXT(": it can have none"));
	if (!bLaid || Gpu->Slots().Num() == 0)
	{
		bLaid = false;
		bFailed = true;
		Gpu.Reset();
	}
	return bLaid;
}

bool FSomaWetMap::IsReady()
{
	if (bReady || bFailed || !IsLaid())
	{
		return bReady;
	}
	UTextureRenderTarget2D* Made = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Made->bCanCreateUAV = true;
	Made->ClearColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
	Made->AddressX = TA_Wrap;
	Made->AddressY = TA_Wrap;
	Made->Filter = TF_Bilinear;
	Made->InitCustomFormat(uint32(Gpu->Size().X), uint32(Gpu->Size().Y), PF_R8G8B8A8, true);
	Made->UpdateResourceImmediate(true);
	Map.Reset(Made);
	for (const int32 Slot : Gpu->Slots())
	{
		if (!CoatOf(Slot))
		{
			FCoat& New = Coats.AddDefaulted_GetRef();
			New.Pages[0] = Gpu->PageOf(Slot, false);
			New.Pages[1] = Gpu->PageOf(Slot, true);
			New.Is.Reset(UMaterialInstanceDynamic::Create(USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::FilmMap), GetTransientPackage()));
			New.Is->SetTextureParameterValue(TEXT("WetMap"), Made);
			New.Is->SetVectorParameterValue(TEXT("WetTexel"), FLinearColor(1.f / float(Gpu->Size().X), 1.f / float(Gpu->Size().Y), 0.f, 0.f));
		}
	}
	Turns();
	for (int32 k = 0; k < Four->Each.Num(); ++k)
	{
		Dresses(k);
	}
	bReady = true;
	Gpu->MakesReady(Target());
	return true;
}

bool FSomaWetMap::Fails()
{
	IsLaid();
	return bFailed;
}

bool FSomaWetMap::Prepares()
{
	const USkinnedMeshComponent* const Theirs = Mesh.Get();
	if (!IsLaid() || !Theirs || Drew.Get() != Theirs->GetSkinnedAsset() || !FSomaThickCoat::CanBe() || !FSomaThickCoat::GoesAhead() || (Thick.IsValid() && (!bThin || Thick->Fits(*Theirs))))
	{
		return false;
	}
	Thick = MakeShared<FSomaThickCoat>(*Theirs, LodOf, VertexIs, Read.ToSharedRef(), Gpu.ToSharedRef(), !bOnCloth);
	return true;
}

bool FSomaWetMap::IsPrepared()
{
	return Thick.IsValid() ? !Thick->IsComing() : Fails() || !FSomaThickCoat::CanBe() || !FSomaThickCoat::GoesAhead();
}

float FSomaWetMap::Reaches() const
{
	return bReady ? Gpu->Reaches() : 0.f;
}

float FSomaWetMap::TexelWide() const
{
	return bReady ? Gpu->TexelWide() : 0.f;
}

int32 FSomaWetMap::NumVertices() const
{
	return bReady ? Gpu->NumVertices() : 0;
}

bool FSomaWetMap::Shows(int32 Vertex) const
{
	return bReady && SlotAt.IsValidIndex(Vertex) && SlotAt[Vertex] != INDEX_NONE && Gpu->Slots().Contains(SlotAt[Vertex]);
}

uint32 FSomaWetMap::ChannelOf(const void* Who, int32 Liquid, const FSomaLiquidLook& Look, bool bLeft, float DriesIn)
{
	const FLinearColor Colour = SomaWetMapColour(Look, bLeft), Coated = SomaWetMapCoat(Look, bOnCloth), Tint = SomaWetMapTint(Look);
	const bool bThick = Look.CoatThick > 0.f;
	const auto IsIts = [Who, Liquid](const FFour::FUser& User) { return User.Who == Who && User.Liquid == Liquid; };
	const auto Alike = [&Colour, &Coated, &Tint, bThick](const FFour::FChannel& Each) { return Each.Colour.Equals(Colour, 1.e-3f) && Each.Coat.Equals(Coated, 1.e-3f) && Each.Tint.Equals(Tint, 1.e-3f) && Each.Thick.IsValid() == bThick; };
	TArray<FFour::FChannel, TInlineAllocator<4>>& All = Four->Each;
	int32 Which = All.IndexOfByPredicate([&IsIts](const FFour::FChannel& Each) { return Each.Users.ContainsByPredicate(IsIts); });
	if (Which != INDEX_NONE && !IsIts(All[Which].Users[0]) && !Alike(All[Which]))
	{
		// (It looked like another's, and does not now. What there is of it goes on as the other's, on each of the maps: so there is somebody whom it dries with.)
		TArray<FFour::FUser, TInlineAllocator<4>>& Users = All[Which].Users;
		const FFour::FUser First = Users[0];
		for (int32 u = Users.Num() - 1; u > 0; --u)
		{
			if (!IsIts(Users[u]))
			{
				continue;
			}
			const FSomaWetMap* Its = Users[u].On;
			Users.RemoveAt(u);
			if (!Users.ContainsByPredicate([Its](const FFour::FUser& User) { return User.On == Its; }))
			{
				Users.Add({ First.Who, First.Liquid, Its });
			}
		}
		Which = INDEX_NONE;
	}
	if (Which == INDEX_NONE)
	{
		// (what looks the same is the same film, whoever's it is)
		Which = All.IndexOfByPredicate([&Alike](const FFour::FChannel& Each) { return Each.Users.Num() > 0 && Alike(Each); });
		if (Which == INDEX_NONE)
		{
			Which = All.IndexOfByPredicate([](const FFour::FChannel& Each) { return Each.Users.Num() == 0; });
		}
		if (Which == INDEX_NONE && All.Num() < 4)
		{
			Which = All.AddDefaulted();
		}
		if (Which == INDEX_NONE)
		{
			float Nearest = MAX_flt;
			for (int32 k = 0; k < All.Num(); ++k)
			{
				const float Off = FLinearColor::Dist(All[k].Colour, Colour) + FLinearColor::Dist(All[k].Coat, Coated) + FLinearColor::Dist(All[k].Tint, Tint);
				Which = Off < Nearest ? k : Which;
				Nearest = FMath::Min(Nearest, Off);
			}
			return uint32(FMath::Max(Which, 0));
		}
	}
	FFour::FChannel& Is = All[Which];
	if (!Is.Users.ContainsByPredicate([this, &IsIts](const FFour::FUser& User) { return User.On == this && IsIts(User); }))
	{
		Is.Users.Add({ Who, Liquid, this });
	}
	Is.DriesIn = IsIts(Is.Users[0]) ? DriesIn : Is.DriesIn;
	const TSharedPtr<const FSomaLiquidLook> ItsThick = IsIts(Is.Users[0]) ? ThickLook(Look, Is.Thick) : Is.Thick;
	if (IsIts(Is.Users[0]) && (Is.Colour != Colour || Is.Coat != Coated || Is.Tint != Tint || Is.Thick != ItsThick))
	{
		Is.Colour = Colour;
		Is.Coat = Coated;
		Is.Tint = Tint;
		Is.Thick = ItsThick;
		for (FSomaWetMap* Each : Four->Maps)
		{
			Each->Dresses(Which);
		}
	}
	return uint32(Which);
}

void FSomaWetMap::Show()
{
	USkinnedMeshComponent* Theirs = Mesh.Get();
	if (const bool bTurns = Theirs && Theirs->GetComponentTransform().GetDeterminant() < 0.0; bTurns != bTurned)
	{
		bTurned = bTurns;
		Turns();
	}
	const double Now = FPlatformTime::Seconds();
	if (!Theirs || Coats.IsEmpty() || Now - ShownAt < 1.0)
	{
		return;
	}
	// (looked at again once a second: a game may have put another mesh's materials on it since)
	ShownAt = Now;
	const int32 Had = On.Num();
	const FSomaDrawnSolid Solid(*Theirs);
	On.Reset();
	for (const int32 Slot : Gpu->Slots())
	{
		if (Slot >= Theirs->GetNumMaterials() || !SomaWetMapTakes(Solid, Theirs->GetMaterial(Slot)))
		{
			continue;
		}
		UMaterialInstanceDynamic* const Coat = CoatOf(Slot);
		const UMaterialInterface* Over = Theirs->GetOverlayMaterial(true, Slot);
		if (Over && !Coats.ContainsByPredicate([Over](const FCoat& Its) { return Its.Has(Over); }))
		{
			continue;
		}
		if (Over != Coat)
		{
			Theirs->SetOverlayMaterial(Coat, true, Slot);
		}
		On.Add(Slot);
	}
	// (What has a material that is drawn on both sides, as cloth has, is seen from its back as well. There a thick coat is drawn on both, too: M_SomaLiquidThick.)
	for (const FCoat& Coat : Coats)
	{
		if (Coat.Thick.IsValid())
		{
			const bool bSides = CVarSomaThickCoatSides.GetValueOnGameThread() != 0 && On.ContainsByPredicate([this, Theirs, &Coat](int32 Slot) { return CoatOf(Slot) == Coat.Thick.Get() && Theirs->GetMaterial(Slot)->IsTwoSided(); });
			Coat.Thick->SetScalarParameterValue(TEXT("ThickSides"), bSides ? 1.f : 0.f);
		}
	}
	if (On.Num() != Had)
	{
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: the film on it is drawn on %d of its %d materials"), *Theirs->GetPathName(), On.Num(), Theirs->GetNumMaterials());
	}
}

void FSomaWetMap::GetLooks(TArray<FLinearColor>& Out) const
{
	Out.Reset();
	for (int32 k = 0; !Coats.IsEmpty() && k < 4; ++k)
	{
		UMaterialInstanceDynamic& Coat = *Coats[0].Is;
		Out.Append({ Coat.K2_GetVectorParameterValue(SomaWetMapColours[k]), Coat.K2_GetVectorParameterValue(SomaWetMapCoats[k]), Coat.K2_GetVectorParameterValue(SomaWetMapTints[k]) });
	}
}

TFunction<FRHITexture*()> FSomaWetMap::TextureOf(const UTextureRenderTarget2D* Is)
{
	FTextureRenderTargetResource* const There = Is ? const_cast<UTextureRenderTarget2D*>(Is)->GameThread_GetRenderTargetResource() : nullptr;
	return [There]() -> FRHITexture* { return There ? There->GetRenderTargetTexture() : nullptr; };
}

TFunction<FRHITexture*()> FSomaWetMap::Target() const
{
	return TextureOf(Map.Get());
}

USomaFilmCopy* FSomaWetMap::Copies() const
{
	const auto Lies = [this](const FFour::FChannel& Each) { return Each.Users.ContainsByPredicate([this](const FFour::FUser& User) { return User.On == this; }); };
	if (!bReady || bFailed || On.IsEmpty() || !Four->Each.ContainsByPredicate(Lies))
	{
		return nullptr;
	}
	USomaFilmCopy* const Made = NewObject<USomaFilmCopy>(GetTransientPackage(), NAME_None, RF_Transient);
	Made->Of = Drew.Get();
	Made->Picture = NewObject<UTextureRenderTarget2D>(Made, NAME_None, RF_Transient);
	Made->Picture->ClearColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
	Made->Picture->AddressX = TA_Wrap;
	Made->Picture->AddressY = TA_Wrap;
	Made->Picture->Filter = TF_Bilinear;
	Made->Picture->InitCustomFormat(uint32(Gpu->Size().X), uint32(Gpu->Size().Y), PF_R8G8B8A8, true);
	Made->Picture->UpdateResourceImmediate(true);
	FSomaWetMapGpu::Copies(Target(), TextureOf(Made->Picture));
	const bool bThick = Thick.IsValid() && Coats[0].Thick.IsValid() && Thick->IsReady();
	if (bThick)
	{
		Made->Volume = FSomaThickCoat::MakeVolume(Made, FIntVector(Thick->GetVolume()->SizeX, Thick->GetVolume()->SizeY, Thick->GetVolume()->SizeZ));
		FSomaThickCoatGpu::Copies(FSomaThickCoat::TextureOf(Thick->GetVolume()), FSomaThickCoat::TextureOf(Made->Volume));
		Made->Turns = Thick->GetTurns().IsValid() ? Thick->GetTurns()->Another().ToSharedPtr() : nullptr;
	}
	for (const FCoat& Coat : Coats)
	{
		UMaterialInstanceDynamic* const Is = UMaterialInstanceDynamic::Create(Coat.Drawn()->Parent, Made);
		Is->CopyParameterOverrides(Coat.Drawn());
		Is->SetTextureParameterValue(TEXT("WetMap"), Made->Picture);
		if (bThick)
		{
			Is->SetTextureParameterValue(TEXT("ThickMap"), Made->Volume);
		}
		if (Made->Turns.IsValid())
		{
			Made->Turns->Dresses(*Is);
		}
		Made->Coats.Add(Is);
	}
	for (const int32 Slot : On)
	{
		const UMaterialInstanceDynamic* const Its = CoatOf(Slot);
		if (const int32 Which = Coats.IndexOfByPredicate([Its](const FCoat& Coat) { return Coat.Drawn() == Its; }); Which != INDEX_NONE)
		{
			Made->Slots.Add(FIntPoint(Slot, Which));
		}
	}
	for (const FFour::FChannel& Each : Four->Each)
	{
		Made->Looks.Append({ Each.Colour, Each.Coat, Each.Tint });
		Made->DriesIn.Add(Lies(Each) ? Each.DriesIn : -1.f);
		Made->Thick.Add(Each.Thick);
	}
	return Made;
}

bool FSomaWetMap::TakesOver(const void* Who, const USomaFilmCopy& Is)
{
	if (!IsReady() || !Is.Picture || Is.Of != Drew.Get() || FIntPoint(Is.Picture->SizeX, Is.Picture->SizeY) != Gpu->Size() || Is.Looks.Num() != 3 * Is.DriesIn.Num() || Is.DriesIn.Num() > 4)
	{
		return false;
	}
	for (FFour::FChannel& Each : Four->Each)
	{
		// (what they had on it is gone with that)
		Each.Users.RemoveAll([this](const FFour::FUser& User) { return User.On == this; });
	}
	for (int32 k = 0; k < Is.DriesIn.Num(); ++k)
	{
		if (Four->Each.Num() <= k)
		{
			Four->Each.AddDefaulted();
		}
		Owes[k] = 0.f;
		if (Is.DriesIn[k] < 0.f)
		{
			continue;
		}
		FFour::FChannel& Its = Four->Each[k];
		Its.Users.Insert({ Who, k, this }, 0);
		Its.Colour = Is.Looks[3 * k];
		Its.Coat = Is.Looks[3 * k + 1];
		Its.Tint = Is.Looks[3 * k + 2];
		Its.DriesIn = Is.DriesIn[k];
		Its.Thick = Is.Thick.IsValidIndex(k) ? Is.Thick[k] : nullptr;
		for (FSomaWetMap* Each : Four->Maps)
		{
			Each->Dresses(k);
		}
	}
	Gpu->TakesOver(Target(), TextureOf(Is.Picture));
	Thickens(0.f);
	if (Thick.IsValid() && Is.Volume)
	{
		Thick->TakesOver(Is.Volume);
	}
	ShownAt = -1.e9;
	Show();
	return true;
}

void FSomaWetMap::Paint(TArray<FVector3f>&& Places, const TSharedRef<const FSomaWetFeet, ESPMode::ThreadSafe>& Feet, const FUintVector2& Channels)
{
	if (IsReady() && Places.Num() == Gpu->NumVertices())
	{
		// (Shown first: that is where it is seen which way round the mesh stands.)
		Show();
		const FVector4f Each = Thicks();
		const bool bFeeds = Each.X + Each.Y + Each.Z + Each.W > 0.f && Thick.IsValid() && Thick->IsReady();
		Gpu->Paint(Target(), MoveTemp(Places), Feet, Channels, bTurned, bFeeds ? Thick->GetGpu() : nullptr, Each);
		if (bFeeds)
		{
			Thick->Stirs();
		}
	}
}

void FSomaWetMap::PaintVertices(TArray<float>&& HowWet, uint32 Channel)
{
	if (IsReady() && HowWet.Num() == Gpu->NumVertices())
	{
		Gpu->PaintVertices(Target(), MoveTemp(HowWet), Channel);
		Show();
		if (Thick.IsValid())
		{
			Thick->Stirs();
		}
	}
}

void FSomaWetMap::Bares(const void* Who, TArray<float>&& HowMuch)
{
	uint32 Which = 0;
	for (int32 k = 0; k < FMath::Min(Four->Each.Num(), 4); ++k)
	{
		Which |= Four->Each[k].Users.ContainsByPredicate([this, Who](const FFour::FUser& User) { return User.On == this && User.Who == Who; }) ? 1u << k : 0u;
	}
	if (Which != 0 && IsReady() && HowMuch.Num() == Gpu->NumVertices())
	{
		Gpu->PaintVertices(Target(), MoveTemp(HowMuch), NoChannel, Which);
		if (Thick.IsValid())
		{
			Thick->Stirs();
		}
	}
}

void FSomaWetMap::Dips(double Surface)
{
	if (Thick.IsValid())
	{
		Thick->Dips(Surface);
	}
}

bool FSomaWetMap::Dries(const void* Who, float Much, int32 Liquid)
{
	// (the map tells 255 steps of wet: what is less than one is kept till it is one)
	uint32 Less[4] = { 0, 0, 0, 0 };
	bool bAny = false;
	for (int32 k = 0; k < Four->Each.Num(); ++k)
	{
		if (Much > 0.f && Four->Each[k].Users.ContainsByPredicate([this, Who, Liquid](const FFour::FUser& User) { return User.On == this && User.Who == Who && (Liquid == INDEX_NONE || User.Liquid == Liquid); }))
		{
			Owes[k] += 255.f * FMath::Min(Much, 1.f);
			Less[k] = uint32(Owes[k]);
			Owes[k] -= float(Less[k]);
			bAny |= Less[k] > 0;
		}
	}
	if (bAny && bReady)
	{
		Gpu->Dries(Target(), FUintVector4(Less[0], Less[1], Less[2], Less[3]));
		if (Thick.IsValid())
		{
			Thick->Stirs();
		}
	}
	return bAny;
}

void FSomaWetMap::Dry(const void* Who, int32 Liquid, bool bButShared)
{
	const auto IsTheirs = [this, Who, Liquid](const FFour::FUser& User) { return User.On == this && User.Who == Who && (Liquid == INDEX_NONE || User.Liquid == Liquid); };
	if (bButShared)
	{
		for (FFour::FChannel& Each : Four->Each)
		{
			if (Each.Users.ContainsByPredicate([this, &IsTheirs](const FFour::FUser& User) { return User.On == this && !IsTheirs(User); }))
			{
				Each.Users.RemoveAll(IsTheirs);
			}
		}
	}
	Dries(Who, 1.f, Liquid);
	for (int32 k = 0; k < Four->Each.Num(); ++k)
	{
		if (Four->Each[k].Users.RemoveAll(IsTheirs) > 0)
		{
			Owes[k] = 0.f;
		}
	}
}

FVector4f FSomaWetMap::Thicks() const
{
	FVector4f Is(0.f, 0.f, 0.f, 0.f);
	for (int32 k = 0; k < FMath::Min(Four->Each.Num(), 4); ++k)
	{
		const FFour::FChannel& Each = Four->Each[k];
		if (Each.Thick.IsValid() && Each.Users.ContainsByPredicate([this](const FFour::FUser& User) { return User.On == this; }))
		{
			Is[k] = Each.Thick->CoatThick;
		}
	}
	return Is;
}

void FSomaWetMap::ThickenAll(const UWorld* World, float DeltaTime)
{
	for (const TPair<TWeakObjectPtr<const USkinnedMeshComponent>, TWeakPtr<FSomaWetMap>>& Each : SomaWetMapsOn())
	{
		const USkinnedMeshComponent* const Theirs = Each.Key.Get();
		const TSharedPtr<FSomaWetMap> Its = Theirs && Theirs->GetWorld() == World ? Each.Value.Pin() : nullptr;
		if (Its.IsValid() && Its->bReady && Its->Drew.Get() == Theirs->GetSkinnedAsset())
		{
			Its->Thickens(DeltaTime);
		}
	}
}

void FSomaWetMap::Thickens(float DeltaTime)
{
	const FVector4f Each = Thicks();
	if (Each.X + Each.Y + Each.Z + Each.W <= 0.f || !FSomaThickCoat::CanBe())
	{
		// (The last of it has dried or been washed off, or none has come yet. It is gone from the picture at once, and the graphics chip has its memory back after half a minute without any.)
		if (Thick.IsValid() && !Coats.IsEmpty() && Coats[0].Thick.IsValid())
		{
			TakeOff();
			for (FCoat& Coat : Coats)
			{
				Coat.Thick.Reset();
			}
			ShownAt = -1.e9;
			Show();
		}
		bThin = true;
		ThinFor += DeltaTime;
		if (ThinFor > 30.f && Thick.IsValid())
		{
			Thick->LetsGo();
		}
		return;
	}
	ThinFor = 0.f;
	USkinnedMeshComponent* const Theirs = Mesh.Get();
	if (!Theirs || !Read.IsValid())
	{
		return;
	}
	if (!Thick.IsValid() || (bThin && !Thick->Fits(*Theirs)))
	{
		Thick = MakeShared<FSomaThickCoat>(*Theirs, LodOf, VertexIs, Read.ToSharedRef(), Gpu.ToSharedRef(), !bOnCloth);
	}
	bThin = false;
	if (!Thick->IsReady())
	{
		return;
	}
	const int32 First = Each.X > 0.f ? 0 : Each.Y > 0.f ? 1 : Each.Z > 0.f ? 2 : 3;
	Thick->Steps(*Theirs, Target(), Each, Four->Each[First].Thick->CoatRuns, Four->Each[First].Thick->CoatRests, DeltaTime);
	if (!Coats.IsEmpty() && !Coats[0].Thick.IsValid())
	{
		TakeOff();
		for (FCoat& Coat : Coats)
		{
			Coat.Thick.Reset(UMaterialInstanceDynamic::Create(USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Thick), GetTransientPackage()));
			Coat.Thick->SetTextureParameterValue(TEXT("WetMap"), Map.Get());
			Coat.Thick->SetVectorParameterValue(TEXT("WetTexel"), FLinearColor(1.f / float(Gpu->Size().X), 1.f / float(Gpu->Size().Y), 0.f, 0.f));
			Thick->Dresses(*Coat.Thick);
		}
		Turns();
		for (int32 k = 0; k < Four->Each.Num(); ++k)
		{
			Dresses(k);
		}
		ShownAt = -1.e9;
		Show();
	}
}
