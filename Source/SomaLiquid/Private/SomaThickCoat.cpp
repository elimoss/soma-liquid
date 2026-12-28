#include "SomaThickCoat.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "PSOPrecache.h"
#include "RHI.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidMaterials.h"
#include "SomaThickCoatGpu.h"
#include "SomaThickCoats.h"
#include "SomaWetMapGpu.h"
#include "TextureResource.h"
#include "UObject/Package.h"

static TAutoConsoleVariable<int32> CVarSomaFluidThickCoat(
	TEXT("soma.FluidThickCoat"), 1,
	TEXT("1: a viscous liquid leaves a coat on skinned meshes that is as thick as its look says (CoatThick) and runs down them. 0: it leaves a film only."));

static TAutoConsoleVariable<int32> CVarSomaThickCoatAhead(
	TEXT("soma.ThickCoatAhead"), 1,
	TEXT("1: the thick coat of a viscous liquid is laid out on every skinned mesh that such a liquid can come to, before it does. That takes a second or so of a few background threads, once for each mesh asset. ")
	TEXT("0: it is laid out when the first of the liquid lies on a mesh, and until then the mesh has a film only."));

static TAutoConsoleVariable<float> CVarSomaThickCoatCell(
	TEXT("soma.ThickCoatCell"), 0.7f,
	TEXT("The least distance between two cells of a thick coat on a mesh, cm. Read when the coat is laid out."));

static TAutoConsoleVariable<float> CVarSomaThickCoatVoxel(
	TEXT("soma.ThickCoatVoxel"), 0.6f,
	TEXT("How wide a voxel of the volume is that a thick coat is drawn by, cm. Read when the coat is laid out."));

static TAutoConsoleVariable<int32> CVarSomaThickCoatTrace(
	TEXT("soma.ThickCoatTrace"), 0,
	TEXT("For tests. 1: the log says twice a second how thick each thick coat is. It is read back from the graphics chip for that, and everything waits meanwhile."));

FSomaThickCoats::FLays& FSomaThickCoats::OnLays()
{
	static FLays All;
	return All;
}

namespace
{
	/** For each vertex the two bones that move it most, and for each bone which way is down along it in the reference pose. */
	void SomaThickCoatMoves(const USkinnedMeshComponent& Mesh, int32 Lod, TConstArrayView<int32> VertexOf, FSomaThickCoatMesh& Out)
	{
		const USkinnedAsset* const Asset = Mesh.GetSkinnedAsset();
		const FSkeletalMeshRenderData* const Data = Asset ? Asset->GetResourceForRendering() : nullptr;
		if (!Data || !Data->LODRenderData.IsValidIndex(Lod))
		{
			return;
		}
		const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
		const int32 NumBones = Skeleton.GetNum();
		TArray<FTransform> Stands;
		TArray<FVector> Sum;
		Stands.SetNum(NumBones);
		Sum.Init(FVector::ZeroVector, NumBones);
		for (int32 b = 0; b < NumBones; ++b)
		{
			const int32 Parent = Skeleton.GetParentIndex(b);
			Stands[b] = Parent != INDEX_NONE ? Skeleton.GetRefBonePose()[b] * Stands[Parent] : Skeleton.GetRefBonePose()[b];
			if (Parent != INDEX_NONE)
			{
				Sum[Parent] += Stands[b].GetLocation() - Stands[Parent].GetLocation();
			}
		}
		Out.Along.SetNumUninitialized(NumBones);
		for (int32 b = 0; b < NumBones; ++b)
		{
			// (toward its children; one that has none goes on as the one before it)
			const int32 Parent = Skeleton.GetParentIndex(b);
			Out.Along[b] = FVector3f(Sum[b].GetSafeNormal(1.e-4, Parent != INDEX_NONE ? FVector(Out.Along[Parent]) : FVector::UpVector));
		}
		// Down along each. A bone that rises (the spine) has it the other way round. One that is nearly level and leads to one that hangs down (a collarbone, in a pose with the arms at the sides) lies in the trunk, where a liquid runs straight down.
		TArray<bool> LeadsDown;
		LeadsDown.Init(false, NumBones);
		for (int32 b = NumBones - 1; b > 0; --b)
		{
			LeadsDown[Skeleton.GetParentIndex(b)] |= Out.Along[b].Z < -0.4f;
		}
		for (int32 b = 0; b < NumBones; ++b)
		{
			FVector3f& Is = Out.Along[b];
			Is = Is.Z > 0.4f ? -Is : Is.Z > -0.3f && LeadsDown[b] ? FVector3f::DownVector : Is;
		}
		const FSkeletalMeshLODRenderData& Has = Data->LODRenderData[Lod];
		const FSkinWeightVertexBuffer* const Skin = Has.GetSkinWeightVertexBuffer();
		const int32 Num = int32(Has.GetNumVertices());
		if (!Skin || !Skin->GetNeedsCPUAccess() || int32(Skin->GetNumVertices()) != Num)
		{
			return;
		}
		TArray<FSomaThickCoatMesh::FMoves> Each;
		Each.SetNum(Num);
		const int32 Influences = int32(Skin->GetMaxBoneInfluences());
		for (const FSkelMeshRenderSection& Section : Has.RenderSections)
		{
			for (int32 v = int32(Section.BaseVertexIndex); v < FMath::Min(int32(Section.BaseVertexIndex + Section.NumVertices), Num); ++v)
			{
				uint32 First = 0, Second = 0;
				FSomaThickCoatMesh::FMoves& Its = Each[v];
				for (int32 k = 0; k < Influences; ++k)
				{
					const uint32 Weight = Skin->GetBoneWeight(uint32(v), uint32(k));
					const int32 Local = int32(Skin->GetBoneIndex(uint32(v), uint32(k)));
					if (Weight <= Second || !Section.BoneMap.IsValidIndex(Local) || int32(Section.BoneMap[Local]) >= NumBones)
					{
						continue;
					}
					const uint16 Bone = uint16(Section.BoneMap[Local]);
					if (Weight > First)
					{
						Its.Second = Its.First;
						Second = First;
						Its.First = Bone;
						First = Weight;
					}
					else
					{
						Its.Second = Bone;
						Second = Weight;
					}
				}
				Its.Share = float(First) / float(FMath::Max(First + Second, 1u));
			}
		}
		const int32 Vertices = Out.Is->Rest.Num();
		Out.Moves.SetNum(Vertices);
		for (int32 v = 0; v < Vertices; ++v)
		{
			const int32 Own = VertexOf.IsValidIndex(v) ? VertexOf[v] : v;
			Out.Moves[v] = Each.IsValidIndex(Own) ? Each[Own] : FSomaThickCoatMesh::FMoves();
		}
	}
}

/** Asks for the pipelines of the coat's material for the vertex factories that this mesh is drawn with. */
static FGraphEventArray SomaThickCoatShaders(const USkinnedMeshComponent& Mesh)
{
	UMaterialInterface* const Material = USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Thick);
	FGraphEventArray Out;
	if (!Material || !IsComponentPSOPrecachingEnabled())
	{
		return Out;
	}
	// (the engine only reads the component for this, through functions that aren't const)
	USkinnedMeshComponent& Theirs = const_cast<USkinnedMeshComponent&>(Mesh);
	FPSOPrecacheParams Params;
	Theirs.SetupPrecachePSOParams(Params);
	FMaterialInterfacePSOPrecacheParamsList Has;
	Theirs.CollectPSOPrecacheData(Params, Has);
	if (Has.Num() > 0)
	{
		FPSOPrecacheParams Over = Has[0].PSOPrecacheParams;
		Over.bCastShadow = false;
		TArray<FMaterialPSOPrecacheRequestID> Asked;
		Out = Material->PrecachePSOs(Has[0].VertexFactoryDataList, Over, EPSOPrecachePriority::High, Asked);
	}
	return Out;
}

bool FSomaThickCoat::CanBe()
{
	return CVarSomaFluidThickCoat.GetValueOnGameThread() != 0 && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5 && FApp::CanEverRender() && USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Thick) != nullptr;
}

bool FSomaThickCoat::GoesAhead()
{
	return CVarSomaThickCoatAhead.GetValueOnGameThread() != 0;
}

TArray<FSomaThickCoat::FKept>& FSomaThickCoat::Kept()
{
	static TArray<FKept> All;
	// (let go of while there are still threads to let go of them)
	static const FDelegateHandle Ends = FCoreDelegates::OnEnginePreExit.AddLambda([]() { All.Empty(); });
	return All;
}

FSomaThickCoat::FSomaThickCoat(const USkinnedMeshComponent& Mesh, int32 Lod, TConstArrayView<int32> VertexOf, const TSharedRef<const FSomaWetMapMesh, ESPMode::ThreadSafe>& Read, const TSharedRef<const FSomaWetMapGpu, ESPMode::ThreadSafe>& Film)
	: LodOf(Lod)
	, Name(Mesh.GetPathName())
{
	const double Began = FPlatformTime::Seconds();
	FSomaThickCoatMesh Of;
	Of.Is = Read;
	SomaThickCoatMoves(Mesh, Lod, VertexOf, Of);
	if (FSomaThickCoats::OnLays().IsBound())
	{
		Of.May.Init(1.f, Read->Rest.Num());
		FSomaThickCoats::OnLays().Broadcast(Mesh, Read->Rest, Read->Faces, Of.May);
	}
	constexpr int32 AsksMost = 512;
	for (int32 k = 0, Num = Read->Rest.Num(); k < FMath::Min(AsksMost, Num); ++k)
	{
		const int32 v = int32(int64(k) * int64(Num) / int64(FMath::Min(AsksMost, Num)));
		AsksAt.Add(Read->Rest[v]);
		AsksFaces.Add(Read->Faces[v]);
		Told.Add(Of.May.IsEmpty() ? 1.f : Of.May[v]);
	}
	Shaders = SomaThickCoatShaders(Mesh);
	const float Cell = CVarSomaThickCoatCell.GetValueOnGameThread(), Voxel = CVarSomaThickCoatVoxel.GetValueOnGameThread();
	TArray<FKept>& All = Kept();
	FKept Its;
	Its.Key = FSomaThickCoatLay::KeyOf(Of, *Film, Cell, Voxel);
	const int32 Had = All.IndexOfByPredicate([&Its](const FKept& Each) { return Each.Key == Its.Key; });
	if (Had != INDEX_NONE)
	{
		Its = All[Had];
		All.RemoveAt(Had);
	}
	else
	{
		Its.Laying = UE::Tasks::Launch(TEXT("SomaThickCoatLay"), [Of = MoveTemp(Of), Film, Cell, Voxel]() { return FSomaThickCoatLay::Make(Of, *Film, Cell, Voxel); }, LowLevelTasks::ETaskPriority::BackgroundNormal);
		if (All.Num() >= KeptMost)
		{
			All.RemoveAt(0);
		}
	}
	All.Add(Its);
	Laying = Its.Laying;
	UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s; reading the mesh for that took %.2f ms of the game thread"), *Name, Had != INDEX_NONE ? TEXT("it has the thick coat that was laid out for a mesh like it") : TEXT("a thick coat is being laid out for it on background threads"),
		1000.0 * (FPlatformTime::Seconds() - Began));
}

bool FSomaThickCoat::Fits(const USkinnedMeshComponent& Mesh) const
{
	TArray<float> May;
	May.Init(1.f, AsksAt.Num());
	FSomaThickCoats::OnLays().Broadcast(Mesh, AsksAt, AsksFaces, May);
	for (int32 k = 0; k < May.Num(); ++k)
	{
		if (!FMath::IsNearlyEqual(May[k], Told[k], 0.01f))
		{
			return false;
		}
	}
	return true;
}

bool FSomaThickCoat::IsLaid()
{
	if (Laying.IsValid())
	{
		if (!Laying.IsCompleted() || Shaders.ContainsByPredicate([](const FGraphEventRef& Each) { return Each.IsValid() && !Each->IsComplete(); }))
		{
			return false;
		}
		Shaders.Empty();
		Lay = Laying.GetResult();
		Laying = UE::Tasks::TTask<FLaid>();
		UE_CLOG(!Lay.IsValid(), LogSomaLiquid, Log, TEXT("%s: it can have no thick coat"), *Name);
		UE_CLOG(Lay.IsValid(), LogSomaLiquid, Log, TEXT("%s: a thick coat for it: %d cells %.2f cm apart, %d runs, %d voxels of %.2f cm in a volume of %d by %d by %d, %d bones, laid out in %.2f s"), *Name, Lay->At.Num(), Lay->Apart, Lay->Runs.Num(), Lay->Voxels.Num(),
			Lay->Wide, Lay->Across.X, Lay->Across.Y, Lay->Across.Z, Lay->Bones.Num(), Lay->Took);
	}
	return Lay.IsValid();
}

bool FSomaThickCoat::IsReady()
{
	if (!bReady && IsLaid())
	{
		Volume.Reset(MakeVolume(GetTransientPackage(), Lay->Across));
		Gpu = MakeShared<FSomaThickCoatGpu, ESPMode::ThreadSafe>(Lay.ToSharedRef());
		DownsThen.Reset();
		Stirs();
		bReady = true;
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: its thick coat takes %.1f MB of graphics memory from now on"), *Name, double(Lay->Takes()) / 1048576.0);
	}
	return bReady;
}

void FSomaThickCoat::LetsGo()
{
	bReady = false;
	Gpu.Reset();
	Volume.Reset();
	Before.Reset();
}

void FSomaThickCoat::Dresses(UMaterialInstanceDynamic& Is) const
{
	if (!bReady)
	{
		return;
	}
	const FVector3f From = Lay->Corner, Size = FVector3f(Lay->Across) * Lay->Wide;
	Is.SetTextureParameterValue(TEXT("ThickMap"), Volume.Get());
	Is.SetVectorParameterValue(TEXT("ThickFrom"), FLinearColor(From.X, From.Y, From.Z, Lay->Wide));
	Is.SetVectorParameterValue(TEXT("ThickSize"), FLinearColor(Size.X, Size.Y, Size.Z, 0.f));
}

void FSomaThickCoat::Steps(const USkinnedMeshComponent& Mesh, TFunction<FRHITexture*()>&& Film, const FVector4f& Thick, float Runs, float Rests, float DeltaTime)
{
	const USkinnedAsset* const Asset = Mesh.GetSkinnedAsset();
	const FSkeletalMeshRenderData* const Data = Asset ? Asset->GetResourceForRendering() : nullptr;
	if (!IsReady() || !Data || !Data->LODRenderData.IsValidIndex(LodOf) || DeltaTime <= 0.f)
	{
		return;
	}
	const double Began = FPlatformTime::Seconds();
	++Times;
	ON_SCOPE_EXIT { Took += FPlatformTime::Seconds() - Began; };
	if (Before.IsValid())
	{
		TFunction<FRHITexture*()> Again = Film;
		Gpu->TakesOver(MoveTemp(Again), TextureOf(Volume.Get()), TextureOf(Before.Get()), Thick);
		Before.Reset();
		Stirs();
	}
	// Which way is down for each bone, in the reference pose, and how deep the origin of that pose lies under the surface of a pool. The depth of a place in the mesh's space is linear in the place: Down is its gradient, Deep its value at the origin. By way of
	// the bone's matrix both are found for the reference pose.
	TArray<FMatrix44f> Goes;
	Mesh.GetCurrentRefToLocalMatrices(Goes, LodOf);
	const FMatrix InWorld = Mesh.GetComponentTransform().ToMatrixWithScale();
	const FVector3f Down(float(-InWorld.M[0][2]), float(-InWorld.M[1][2]), float(-InWorld.M[2][2]));
	const float Deep = Pool.IsSet() ? float(Pool.GetValue() - InWorld.M[3][2]) : 0.f;
	if (Pool.IsSet())
	{
		Stirs();
	}
	FSomaThickCoatStep By;
	By.Downs.Reserve(Lay->Bones.Num());
	bool bTurned = DownsThen.Num() != Lay->Bones.Num();
	for (const int32 Bone : Lay->Bones)
	{
		const FMatrix44f& M = Goes.IsValidIndex(Bone) ? Goes[Bone] : FMatrix44f::Identity;
		const auto DownBy = [&M, &Down](int32 Row) { return Down.X * M.M[Row][0] + Down.Y * M.M[Row][1] + Down.Z * M.M[Row][2]; };
		FVector3f Is(DownBy(0), DownBy(1), DownBy(2));
		const float Long = FMath::Max(Is.Size(), 1.e-6f);
		Is /= Long;
		bTurned = bTurned || (Is | FVector3f(DownsThen[By.Downs.Num()])) < 0.985f;
		By.Downs.Emplace(Is.X, Is.Y, Is.Z, Pool.IsSet() ? (Deep + DownBy(3)) / Long : FSomaThickCoatStep::NoPool);
	}
	Pool.Reset();
	if (bTurned)
	{
		DownsThen = By.Downs;
		Stirs();
	}
	if (AwakeFor <= 0.f)
	{
		return;
	}
	AwakeFor -= DeltaTime;
	By.Thick = Thick;
	By.Runs = Runs;
	By.RunsMost = FMath::Max(5.f * Runs, 1.f);
	By.Rests = Rests;
	By.DeltaTime = DeltaTime;
	Traces(By, Mesh);
	Gpu->Steps(MoveTemp(Film), TextureOf(Volume.Get()), MoveTemp(By));
}

void FSomaThickCoat::Traces(FSomaThickCoatStep& By, const USkinnedMeshComponent& Mesh)
{
	if (CVarSomaThickCoatTrace.GetValueOnGameThread() <= 0)
	{
		return;
	}
	TracesIn -= By.DeltaTime;
	if (TracesIn > 0.f)
	{
		return;
	}
	TracesIn = 0.5f;
	const UWorld* const World = Mesh.GetWorld();
	By.Told = [Name = Name, Now = World ? World->GetTimeSeconds() : 0.0, Ms = 1000.0 * Took / double(FMath::Max(Times, 1))](TConstArrayView<FVector4f> Has, TConstArrayView<float> Touched)
	{
		double Sum = 0.0, Most = 0.0;
		int32 Any = 0, Over = 0, Thicker = 0, Lies = 0;
		for (int32 i = 0; i < Has.Num(); ++i)
		{
			Sum += Has[i].X;
			Most = FMath::Max(Most, double(Has[i].X));
			Any += Has[i].X > 0.05f ? 1 : 0;
			Over += Has[i].X > 0.5f ? 1 : 0;
			Thicker += Has[i].X > 1.5f ? 1 : 0;
			Lies += Touched[i] > 0.05f ? 1 : 0;
		}
		const double Each = 100.0 / double(FMath::Max(Has.Num(), 1));
		UE_LOG(LogSomaLiquid, Log, TEXT("thick coat t=%.2f on %s: on %.0f %% of its cells, over 0.5 cm on %.0f %%, over 1.5 cm on %.0f %%, %.2f cm on average where there is any, %.2f cm at the most; loose liquid touches %.0f %%; it took %.3f ms of the game thread a frame"),
			Now, *Name, Each * Any, Each * Over, Each * Thicker, Any > 0 ? Sum / double(Any) : 0.0, Most, Each * Lies, Ms);
	};
	Took = 0.0;
	Times = 0;
}

UTextureRenderTargetVolume* FSomaThickCoat::MakeVolume(UObject* Outer, const FIntVector& Size)
{
	UTextureRenderTargetVolume* const Made = NewObject<UTextureRenderTargetVolume>(Outer, NAME_None, RF_Transient);
	Made->bCanCreateUAV = true;
	Made->ClearColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
	Made->Filter = TF_Bilinear;
	Made->Init(uint32(Size.X), uint32(Size.Y), uint32(Size.Z), PF_G16R16F);
	Made->UpdateResourceImmediate(true);
	// (That empties the first of its slices, and no other.)
	FSomaThickCoatGpu::Empties(TextureOf(Made));
	return Made;
}

TFunction<FRHITexture*()> FSomaThickCoat::TextureOf(const UTextureRenderTargetVolume* Is)
{
	FTextureRenderTargetResource* const There = Is ? const_cast<UTextureRenderTargetVolume*>(Is)->GameThread_GetRenderTargetResource() : nullptr;
	return [There]() -> FRHITexture* { return There ? There->GetRenderTargetTexture() : nullptr; };
}
