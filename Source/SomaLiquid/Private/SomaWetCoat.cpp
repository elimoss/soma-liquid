#include "SomaWetCoat.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/VolumeTexture.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "RHICommandList.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquids.h"
#include "SomaLiquidLog.h"
#include "SomaOwnMesh.h"
#include "TextureResource.h"

namespace
{
	/** How many numbers the block has along each of its sides. A head is 30 cm at the most: a number a centimetre. */
	constexpr int32 SomaWetCoatAcross = 32;
	constexpr int32 SomaWetCoatCells = SomaWetCoatAcross * SomaWetCoatAcross * SomaWetCoatAcross;

	/** One of those that wet a mesh: what it last said, and what it has laid in the block. */
	struct FSomaWetCoatSaid
	{
		const void* Who = nullptr;
		float Whole = 0.f;
		TArray<uint8> Laid;
		/** What its places added up to when it laid them, and when that was. */
		double Sum = -1.0;
		double LaidAt = -1.e9;
		bool bPlaced = false;
	};

	struct FSomaWetCoatOn
	{
		TWeakObjectPtr<USkinnedMeshComponent> Mesh;
		/** Which mesh that drew as it was given this. */
		TWeakObjectPtr<const USkinnedAsset> Drew;
		TWeakObjectPtr<UMaterialInstanceDynamic> Coat;
		TArray<int32> Slots;
		/** When a coat was last tried and found no slot to lie on. */
		double TriedAt = -1.e9;
		TWeakObjectPtr<UVolumeTexture> Block;
		FVector3f From = FVector3f::ZeroVector;
		FVector3f Size = FVector3f::OneVector;
		bool bBoxed = false;
		TArray<FSomaWetCoatSaid> Said;
		float Shown = -1.f;
		bool bUnsent = false;
		/** Which coat the block was last given to. */
		TWeakObjectPtr<UMaterialInstanceDynamic> GivenTo;
	};

	TArray<FSomaWetCoatOn>& SomaWetCoatsOn()
	{
		static TArray<FSomaWetCoatOn> All;
		return All;
	}

	void SomaWetCoatOff(FSomaWetCoatOn& On)
	{
		UMaterialInstanceDynamic* Coat = On.Coat.Get();
		USkinnedMeshComponent* Mesh = On.Mesh.Get();
		for (int32 k = 0; Coat && Mesh && k < On.Slots.Num(); ++k)
		{
			if (Mesh->GetOverlayMaterial(true, On.Slots[k]) == Coat)
			{
				Mesh->SetOverlayMaterial(nullptr, true, On.Slots[k]);
			}
		}
		On.Coat.Reset();
		On.Slots.Reset();
	}

	/**
	 * Lays a place in the block: the eight numbers a point there is read from are each made no less than how wet it
	 * is, so that a point of the surface that is wet reads as wet as it is whichever way the block lies across it.
	 */
	inline void SomaWetCoatLay(uint8* Into, const FVector3f& From, const FVector3f& PerCm, const FVector3f& At, uint8 Much)
	{
		const FVector3f In = (At - From) * PerCm - FVector3f(0.5f);
		const int32 X = FMath::FloorToInt32(In.X), Y = FMath::FloorToInt32(In.Y), Z = FMath::FloorToInt32(In.Z);
		for (int32 k = 0; k < 8; ++k)
		{
			const int32 I = FMath::Clamp(X + (k & 1), 0, SomaWetCoatAcross - 1), J = FMath::Clamp(Y + ((k >> 1) & 1), 0, SomaWetCoatAcross - 1), K = FMath::Clamp(Z + (k >> 2), 0, SomaWetCoatAcross - 1);
			uint8& Cell = Into[(K * SomaWetCoatAcross + J) * SomaWetCoatAcross + I];
			Cell = FMath::Max(Cell, Much);
		}
	}

	/** Lays all that one of them says in its own copy of the block. */
	void SomaWetCoatLayAll(FSomaWetCoatSaid& Said, const FVector3f& From, const FVector3f& Size, const SomaWetCoat::FTold& Told)
	{
		Said.Laid.SetNumUninitialized(SomaWetCoatCells, EAllowShrinking::No);
		FMemory::Memzero(Said.Laid.GetData(), SomaWetCoatCells);
		uint8* Into = Said.Laid.GetData();
		const FVector3f PerCm = FVector3f(float(SomaWetCoatAcross)) / Size;
		const float Cell = (Size / float(SomaWetCoatAcross)).GetMin();
		const int32 Num = Told.At.Num();
		const auto Byte = [](float Wet) { return uint8(FMath::Clamp(FMath::RoundToInt32(Wet * 255.f), 0, 255)); };
		if (Told.Triangles.Num() >= 3)
		{
			// (each face at places no further apart than half a number of the block)
			for (int32 t = 0; t + 2 < Told.Triangles.Num(); t += 3)
			{
				const int32 A = int32(Told.Triangles[t]), B = int32(Told.Triangles[t + 1]), C = int32(Told.Triangles[t + 2]);
				if (A >= Num || B >= Num || C >= Num || (Told.Wet[A] <= 0.f && Told.Wet[B] <= 0.f && Told.Wet[C] <= 0.f))
				{
					continue;
				}
				const FVector3f& P = Told.At[A];
				const FVector3f U = Told.At[B] - P, V = Told.At[C] - P;
				const float Longest = FMath::Sqrt(FMath::Max3(U.SizeSquared(), V.SizeSquared(), (U - V).SizeSquared()));
				const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Longest / (0.5f * Cell)), 1, 12);
				const float Each = 1.f / float(Steps);
				for (int32 i = 0; i <= Steps; ++i)
				{
					for (int32 j = 0; i + j <= Steps; ++j)
					{
						const float S = float(i) * Each, T = float(j) * Each;
						const uint8 Much = Byte(Told.Wet[A] * (1.f - S - T) + Told.Wet[B] * S + Told.Wet[C] * T);
						if (Much > 0)
						{
							SomaWetCoatLay(Into, From, PerCm, P + U * S + V * T, Much);
						}
					}
				}
			}
			return;
		}
		// (no faces: each place speaks for what is within its reach of it)
		const float Reach = FMath::Clamp(Told.Reach, 0.f, 8.f);
		const FVector3f Cells = Size / float(SomaWetCoatAcross);
		for (int32 p = 0; p < Num; ++p)
		{
			const uint8 Much = Byte(Told.Wet[p]);
			if (Much == 0)
			{
				continue;
			}
			SomaWetCoatLay(Into, From, PerCm, Told.At[p], Much);
			const FVector3f In = (Told.At[p] - From) * PerCm - FVector3f(0.5f);
			const FVector3f By = FVector3f(Reach) * PerCm;
			const int32 X0 = FMath::Max(FMath::CeilToInt32(In.X - By.X), 0), X1 = FMath::Min(FMath::FloorToInt32(In.X + By.X), SomaWetCoatAcross - 1);
			const int32 Y0 = FMath::Max(FMath::CeilToInt32(In.Y - By.Y), 0), Y1 = FMath::Min(FMath::FloorToInt32(In.Y + By.Y), SomaWetCoatAcross - 1);
			const int32 Z0 = FMath::Max(FMath::CeilToInt32(In.Z - By.Z), 0), Z1 = FMath::Min(FMath::FloorToInt32(In.Z + By.Z), SomaWetCoatAcross - 1);
			for (int32 K = Z0; K <= Z1; ++K)
			{
				for (int32 J = Y0; J <= Y1; ++J)
				{
					for (int32 I = X0; I <= X1; ++I)
					{
						const FVector3f Off = (FVector3f(float(I), float(J), float(K)) - In) * Cells;
						if (Off.SizeSquared() <= Reach * Reach)
						{
							uint8& One = Into[(K * SomaWetCoatAcross + J) * SomaWetCoatAcross + I];
							One = FMath::Max(One, Much);
						}
					}
				}
			}
		}
	}
}

void SomaWetCoat::Tell(USkinnedMeshComponent* Mesh, const void* Who, const FTold& Told, double Now)
{
	check(IsInGameThread());
	if (!Mesh || !Who)
	{
		return;
	}
	TArray<FSomaWetCoatOn>& All = SomaWetCoatsOn();
	for (int32 i = All.Num() - 1; i >= 0; --i)
	{
		// (or it draws another mesh than it did, whose places are others)
		if (!All[i].Mesh.IsValid() || All[i].Drew.Get() != All[i].Mesh->GetSkinnedAsset())
		{
			SomaWetCoatOff(All[i]);
			All.RemoveAtSwap(i);
		}
	}
	const bool bPlaces = Told.bByPlace && Told.At.Num() > 0 && Told.At.Num() == Told.Wet.Num();
	double Sum = 0.0;
	for (int32 p = 0; bPlaces && p < Told.Wet.Num(); ++p)
	{
		Sum += double(FMath::Clamp(Told.Wet[p], 0.f, 1.f));
	}
	const bool bSaysAny = Told.Whole > 0.f || Sum > 0.0;
	FSomaWetCoatOn* On = All.FindByPredicate([Mesh](const FSomaWetCoatOn& Other) { return Other.Mesh.Get() == Mesh; });
	FSomaWetCoatSaid* Said = On ? On->Said.FindByPredicate([Who](const FSomaWetCoatSaid& Other) { return Other.Who == Who; }) : nullptr;
	if (!bSaysAny)
	{
		if (Said)
		{
			Forget(Mesh, Who);
		}
		return;
	}
	if (!On)
	{
		On = &All.AddDefaulted_GetRef();
		On->Mesh = Mesh;
		On->Drew = Mesh->GetSkinnedAsset();
	}
	if (!Said)
	{
		Said = &On->Said.AddDefaulted_GetRef();
		Said->Who = Who;
	}
	Said->Whole = FMath::Clamp(Told.Whole, 0.f, 1.f);

	// The coat itself: on what the mesh draws solid (not on lashes and other cards cut out of their faces, nor on
	// what is seen through), and not where the game has an overlay of its own.
	UMaterialInstanceDynamic* Coat = On->Coat.Get();
	bool bFresh = false;
	if (!Coat && Told.Material && (Now - On->TriedAt >= 1.0 || Now < On->TriedAt))
	{
		On->TriedAt = Now;
		Coat = UMaterialInstanceDynamic::Create(Told.Material, Mesh);
		On->Slots.Reset();
		const FSomaDrawnSolid Solid(*Mesh);
		int32 Eyes = 0;
		for (int32 Slot = 0; Coat && Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			const UMaterialInterface* Base = Mesh->GetMaterial(Slot);
			// (an eye is left as it is: its lids wipe it clean)
			if (Base && Base->GetShadingModels().HasShadingModel(MSM_Eye))
			{
				++Eyes;
				continue;
			}
			if (Base && Solid.Has(Base) && !Mesh->GetOverlayMaterial(true, Slot))
			{
				Mesh->SetOverlayMaterial(Coat, true, Slot);
				On->Slots.Add(Slot);
			}
		}
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: a wet coat on %d of its %d materials (%d of them eyes, which are left as they are)"), *Mesh->GetPathName(), On->Slots.Num(), Mesh->GetNumMaterials(), Eyes);
		Coat = On->Slots.Num() > 0 ? Coat : nullptr;
		On->Coat = Coat;
		On->Shown = -1.f;
		bFresh = Coat != nullptr;
	}
	if (Coat && Told.Look && (bFresh || Told.bLookNew))
	{
		USomaLiquidMaterials::ApplyLook(Coat, *Told.Look, Told.bLookLeft);
	}

	// What this one lays in the block: its places, when what they add up to has changed (no more than ten times a
	// second); or, if it has no places, the whole of the block as wet as it says the mesh is.
	if (bPlaces)
	{
		if (!On->bBoxed)
		{
			FBox3f Box(ForceInit);
			for (const FVector3f& At : Told.At)
			{
				Box += At;
			}
			Box = Box.ExpandBy(FMath::Max(Told.Reach, 2.f));
			On->From = Box.Min;
			On->Size = Box.GetSize().ComponentMax(FVector3f(1.f));
			On->bBoxed = true;
		}
		const bool bChanged = !Said->bPlaced || FMath::Abs(Sum - Said->Sum) > 0.02;
		if (bChanged && (Now - Said->LaidAt >= 0.1 || Now < Said->LaidAt || !Said->bPlaced))
		{
			SomaWetCoatLayAll(*Said, On->From, On->Size, Told);
			Said->Sum = Sum;
			Said->LaidAt = Now;
			Said->bPlaced = true;
			On->bUnsent = true;
		}
	}
	else
	{
		const uint8 Much = uint8(FMath::Clamp(FMath::RoundToInt32(Said->Whole * 255.f), 0, 255));
		if (Said->bPlaced || Said->Laid.Num() != SomaWetCoatCells || Said->Laid[0] != Much)
		{
			Said->Laid.SetNumUninitialized(SomaWetCoatCells, EAllowShrinking::No);
			FMemory::Memset(Said->Laid.GetData(), Much, SomaWetCoatCells);
			Said->bPlaced = false;
			Said->Sum = -1.0;
			On->bUnsent = true;
		}
	}
	if (!Coat)
	{
		return;
	}

	// As a whole: as wet as the wettest of them says.
	float Whole = 0.f;
	bool bAnyPlaced = false;
	for (const FSomaWetCoatSaid& Each : On->Said)
	{
		Whole = FMath::Max(Whole, Each.Whole);
		bAnyPlaced |= Each.bPlaced;
	}
	if (FMath::Abs(Whole - On->Shown) >= 0.004f || bFresh)
	{
		Coat->SetScalarParameterValue(TEXT("Wet"), Whole);
		On->Shown = Whole;
	}

	// By place: the block, the wettest any of them has laid at each of its numbers.
	if (!bAnyPlaced || !On->bBoxed)
	{
		if (On->GivenTo.Get() == Coat)
		{
			Coat->SetScalarParameterValue(TEXT("WetByPlace"), 0.f);
			On->GivenTo.Reset();
		}
		return;
	}
	UVolumeTexture* Block = On->Block.Get();
	if (!Block)
	{
		Block = UVolumeTexture::CreateTransient(SomaWetCoatAcross, SomaWetCoatAcross, SomaWetCoatAcross, PF_G8);
		if (!Block || !Block->GetPlatformData() || Block->GetPlatformData()->Mips.Num() == 0)
		{
			return;
		}
		Block->SRGB = false;
		Block->Filter = TF_Bilinear;
		Block->AddressMode = TA_Clamp;
		Block->NeverStream = true;
		FByteBulkData& Bulk = Block->GetPlatformData()->Mips[0].BulkData;
		if (void* Bytes = Bulk.Lock(LOCK_READ_WRITE))
		{
			FMemory::Memzero(Bytes, Bulk.GetBulkDataSize());
		}
		Bulk.Unlock();
		Block->UpdateResource();
		On->Block = Block;
		On->bUnsent = true;
	}
	if (On->GivenTo.Get() != Coat)
	{
		Coat->SetTextureParameterValue(TEXT("WetIn"), Block);
		Coat->SetVectorParameterValue(TEXT("WetFrom"), FLinearColor(On->From.X, On->From.Y, On->From.Z, 0.f));
		Coat->SetVectorParameterValue(TEXT("WetSize"), FLinearColor(On->Size.X, On->Size.Y, On->Size.Z, 0.f));
		Coat->SetScalarParameterValue(TEXT("WetByPlace"), 1.f);
		On->GivenTo = Coat;
	}
	if (On->bUnsent)
	{
		On->bUnsent = false;
		TArray<uint8> Sent;
		Sent.SetNumZeroed(SomaWetCoatCells);
		for (const FSomaWetCoatSaid& Each : On->Said)
		{
			for (int32 c = 0; Each.Laid.Num() == SomaWetCoatCells && c < SomaWetCoatCells; ++c)
			{
				Sent[c] = FMath::Max(Sent[c], Each.Laid[c]);
			}
		}
		if (FTextureResource* Resource = Block->GetResource())
		{
			ENQUEUE_RENDER_COMMAND(SomaWetCoatSend)([Resource, Sent = MoveTemp(Sent)](FRHICommandListImmediate& RHICmdList)
			{
				if (FRHITexture* Texture = Resource->GetTextureRHI())
				{
					const FUpdateTextureRegion3D Region(0, 0, 0, 0, 0, 0, SomaWetCoatAcross, SomaWetCoatAcross, SomaWetCoatAcross);
					RHICmdList.UpdateTexture3D(Texture, 0, Region, SomaWetCoatAcross, SomaWetCoatAcross * SomaWetCoatAcross, Sent.GetData());
				}
			});
		}
	}
}

void SomaWetCoat::Forget(USkinnedMeshComponent* Mesh, const void* Who)
{
	check(IsInGameThread());
	TArray<FSomaWetCoatOn>& All = SomaWetCoatsOn();
	for (int32 i = All.Num() - 1; i >= 0; --i)
	{
		FSomaWetCoatOn& On = All[i];
		if (Mesh && On.Mesh.Get() != Mesh)
		{
			continue;
		}
		const int32 Had = On.Said.RemoveAll([Who](const FSomaWetCoatSaid& Other) { return Other.Who == Who; });
		if (On.Said.Num() == 0)
		{
			SomaWetCoatOff(On);
			All.RemoveAtSwap(i);
		}
		else if (Had > 0)
		{
			// (what the others have laid is sent the next time one of them says anything)
			On.bUnsent = true;
			On.Shown = -1.f;
		}
	}
}

void SomaWetCoat::ForgetAll(const void* Who)
{
	Forget(nullptr, Who);
}

bool SomaWetCoat::Spread(const USkinnedMeshComponent& Mesh, float Apart, TArray<FVector3f>& OutAt, TArray<int32>& OutBone)
{
	OutAt.Reset();
	OutBone.Reset();
	const USkinnedAsset* Asset = Mesh.GetSkinnedAsset();
	const FSkeletalMeshRenderData* Data = Asset ? Asset->GetResourceForRendering() : nullptr;
	if (!Data || Data->LODRenderData.Num() == 0 || Apart <= 0.f)
	{
		return false;
	}
	int32 Lod = FMath::Clamp(Data->GetPendingFirstLODIdx(0), 0, Data->LODRenderData.Num() - 1);
	while (Lod + 1 < Data->LODRenderData.Num() && Data->LODRenderData[Lod].GetNumVertices() > 9000)
	{
		++Lod;
	}
	const FSkeletalMeshLODRenderData& LOD = Data->LODRenderData[Lod];
	const FPositionVertexBuffer& Positions = LOD.StaticVertexBuffers.PositionVertexBuffer;
	const FSkinWeightVertexBuffer* Skin = LOD.GetSkinWeightVertexBuffer();
	const int32 NumVerts = int32(LOD.GetNumVertices());
	if (NumVerts == 0 || !Skin || !Positions.GetAllowCPUAccess() || !Skin->GetNeedsCPUAccess() || int32(Positions.GetNumVertices()) != NumVerts || int32(Skin->GetNumVertices()) != NumVerts)
	{
		return false;
	}
	const int32 NumBones = Asset->GetRefSkeleton().GetNum();
	const int32 NumInfluences = int32(Skin->GetMaxBoneInfluences());
	const FSkeletalMeshLODInfo* Info = Asset->GetLODInfo(Lod);
	const FSomaDrawnSolid Solid(Mesh);
	TSet<FIntVector> Taken;
	for (int32 s = 0; s < LOD.RenderSections.Num(); ++s)
	{
		const FSkelMeshRenderSection& Section = LOD.RenderSections[s];
		if (Section.bDisabled)
		{
			continue;
		}
		int32 Slot = Section.MaterialIndex;
		if (Info && Info->LODMaterialMap.IsValidIndex(s) && Info->LODMaterialMap[s] != INDEX_NONE)
		{
			Slot = Info->LODMaterialMap[s];
		}
		if (!Solid.Has(Mesh.GetMaterial(Slot)))
		{
			continue;
		}
		const int32 First = int32(Section.BaseVertexIndex), Last = FMath::Min(First + int32(Section.NumVertices), NumVerts);
		for (int32 v = First; v < Last; ++v)
		{
			const FVector3f At = Positions.VertexPosition(v);
			const FIntVector Cell(FMath::FloorToInt32(At.X / Apart), FMath::FloorToInt32(At.Y / Apart), FMath::FloorToInt32(At.Z / Apart));
			if (Taken.Contains(Cell))
			{
				continue;
			}
			int32 Most = INDEX_NONE;
			float Share = 0.f;
			for (int32 k = 0; k < NumInfluences; ++k)
			{
				const float W = float(Skin->GetBoneWeight(uint32(v), uint32(k))) / 65535.f;
				const int32 Local = int32(Skin->GetBoneIndex(uint32(v), uint32(k)));
				const int32 Of = Section.BoneMap.IsValidIndex(Local) ? int32(Section.BoneMap[Local]) : INDEX_NONE;
				if (W > Share && Of >= 0 && Of < NumBones)
				{
					Share = W;
					Most = Of;
				}
			}
			if (Most == INDEX_NONE)
			{
				continue;
			}
			Taken.Add(Cell);
			OutAt.Add(At);
			OutBone.Add(Most);
		}
	}
	return OutAt.Num() >= 16;
}
