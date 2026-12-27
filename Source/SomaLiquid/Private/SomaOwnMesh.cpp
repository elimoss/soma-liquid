#include "SomaOwnMesh.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"

FSomaDrawnSolid::FSomaDrawnSolid(const USkinnedMeshComponent& Mesh)
{
	const USkinnedAsset* Asset = Mesh.GetSkinnedAsset();
	const FSkeletalMeshRenderData* Data = Asset ? Asset->GetResourceForRendering() : nullptr;
	if (!Data || Data->LODRenderData.IsEmpty())
	{
		return;
	}
	// (by the triangles of its finest level of detail)
	uint32 Solid = 0, Masked = 0;
	const FSkeletalMeshLODInfo* Info = Asset->GetLODInfo(0);
	const TArray<FSkelMeshRenderSection>& Sections = Data->LODRenderData[0].RenderSections;
	for (int32 s = 0; s < Sections.Num(); ++s)
	{
		if (!Sections[s].bDisabled)
		{
			const int32 Slot = Info && Info->LODMaterialMap.IsValidIndex(s) && Info->LODMaterialMap[s] != INDEX_NONE ? Info->LODMaterialMap[s] : int32(Sections[s].MaterialIndex);
			const UMaterialInterface* Drawn = Mesh.GetMaterial(Slot);
			const EBlendMode Is = Drawn ? Drawn->GetBlendMode() : BLEND_Opaque;
			Solid += Is == BLEND_Opaque ? Sections[s].NumTriangles : 0;
			Masked += Is == BLEND_Masked ? Sections[s].NumTriangles : 0;
		}
	}
	bMaskedToo = Masked > 3 * Solid;
}

bool FSomaDrawnSolid::Has(const UMaterialInterface* Drawn) const
{
	const EBlendMode Is = Drawn ? Drawn->GetBlendMode() : BLEND_Opaque;
	return Is == BLEND_Opaque || (bMaskedToo && Is == BLEND_Masked);
}

bool FSomaOwnMesh::Read(const USkinnedMeshComponent& Mesh, FString& OutWhy)
{
	const USkinnedAsset* Asset = Mesh.GetSkinnedAsset();
	const FSkeletalMeshRenderData* Data = Asset ? Asset->GetResourceForRendering() : nullptr;
	if (!Data || Data->LODRenderData.Num() == 0)
	{
		OutWhy = TEXT("it has nothing to draw");
		return false;
	}
	Lod = FMath::Clamp(Data->GetPendingFirstLODIdx(0), 0, Data->LODRenderData.Num() - 1);
	while (Lod + 1 < Data->LODRenderData.Num() && Data->LODRenderData[Lod].GetNumVertices() > 9000)
	{
		++Lod;
	}
	const FSkeletalMeshLODRenderData& LOD = Data->LODRenderData[Lod];
	const FPositionVertexBuffer& Positions = LOD.StaticVertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& Tangents = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;
	const FSkinWeightVertexBuffer* Skin = LOD.GetSkinWeightVertexBuffer();
	const int32 NumVerts = int32(LOD.GetNumVertices());
	if (NumVerts == 0 || !Skin || !Positions.GetAllowCPUAccess() || !Tangents.GetAllowCPUAccess() || !Skin->GetNeedsCPUAccess() || int32(Positions.GetNumVertices()) != NumVerts || int32(Tangents.GetNumVertices()) != NumVerts)
	{
		OutWhy = FString::Printf(TEXT("its vertices at level of detail %d cannot be read on the CPU"), Lod);
		return false;
	}
	const int32 NumBones = Asset->GetRefSkeleton().GetNum();
	const int32 NumInfluences = int32(Skin->GetMaxBoneInfluences());
	const FSkeletalMeshLODInfo* Info = Asset->GetLODInfo(Lod);
	const FSomaDrawnSolid Solid(Mesh);
	TArray<uint32> All;
	LOD.MultiSizeIndexContainer.GetIndexBuffer(All);
	TArray<int32> Ours;
	Ours.Init(INDEX_NONE, NumVerts);
	RefAt.Reset();
	RefFaces.Reset();
	Bones.Reset();
	Weights.Reset();
	VertexOf.Reset();
	Triangles.Reset();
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
			// (the four bones that have most of it)
			uint16 Bone[4] = { 0, 0, 0, 0 };
			float Share[4] = { 0.f, 0.f, 0.f, 0.f };
			for (int32 k = 0; k < NumInfluences; ++k)
			{
				const float W = float(Skin->GetBoneWeight(uint32(v), uint32(k))) / 65535.f;
				if (W <= 0.f)
				{
					continue;
				}
				const uint32 Local = Skin->GetBoneIndex(uint32(v), uint32(k));
				const int32 Of = Section.BoneMap.IsValidIndex(int32(Local)) ? int32(Section.BoneMap[int32(Local)]) : 0;
				if (Of < 0 || Of >= NumBones)
				{
					continue;
				}
				int32 Least = 0;
				for (int32 q = 1; q < 4; ++q)
				{
					if (Share[q] < Share[Least])
					{
						Least = q;
					}
				}
				if (W > Share[Least])
				{
					Share[Least] = W;
					Bone[Least] = uint16(Of);
				}
			}
			const float Total = Share[0] + Share[1] + Share[2] + Share[3];
			if (Total <= 1.e-6f)
			{
				continue;
			}
			Ours[v] = RefAt.Num();
			RefAt.Add(Positions.VertexPosition(v));
			const FVector4f N = Tangents.VertexTangentZ(v);
			RefFaces.Add(FVector3f(N.X, N.Y, N.Z).GetSafeNormal());
			for (int32 q = 0; q < 4; ++q)
			{
				Bones.Add(Bone[q]);
				Weights.Add(Share[q] / Total);
			}
			VertexOf.Add(v);
		}
		const int32 FirstIndex = int32(Section.BaseIndex), LastIndex = FMath::Min(FirstIndex + 3 * int32(Section.NumTriangles), All.Num() - All.Num() % 3);
		for (int32 i = FirstIndex; i + 2 < LastIndex; i += 3)
		{
			const int32 A = All[i] < uint32(NumVerts) ? Ours[All[i]] : INDEX_NONE;
			const int32 B = All[i + 1] < uint32(NumVerts) ? Ours[All[i + 1]] : INDEX_NONE;
			const int32 C = All[i + 2] < uint32(NumVerts) ? Ours[All[i + 2]] : INDEX_NONE;
			if (A != INDEX_NONE && B != INDEX_NONE && C != INDEX_NONE)
			{
				Triangles.Add(uint32(A));
				Triangles.Add(uint32(B));
				Triangles.Add(uint32(C));
			}
		}
	}
	if (RefAt.Num() < 16)
	{
		OutWhy = TEXT("none of it is drawn solid (by a material whose blend mode is Opaque; Masked counts if it is most of the mesh)");
		return false;
	}
	return true;
}
