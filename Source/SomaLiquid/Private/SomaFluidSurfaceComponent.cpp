#include "SomaFluidSurfaceComponent.h"

#include "SomaFluidGpu.h"
#include "SomaLiquidPipelines.h"

#include "Engine/CollisionProfile.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveSceneProxy.h"
#include "RenderGraphResources.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"

/** The skin as the renderer has it: built into buffers of one frame's standing, each frame it is seen in. */
class FSomaFluidSurfaceProxy final : public FPrimitiveSceneProxy
{
public:
	FSomaFluidSurfaceProxy(USomaFluidSurfaceComponent* Component, TSharedPtr<const FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> InMesh, const TSharedRef<std::atomic<uint32>, ESPMode::ThreadSafe>& InDrawnIn)
		: FPrimitiveSceneProxy(Component)
		, DrawnIn(InDrawnIn)
		, Drawn(MoveTemp(InMesh))
		, Material(Component->GetMaterial(0))
		, MaterialRelevance(Component->GetMaterialRelevance(GetScene().GetShaderPlatform()))
	{
		if (!Material)
		{
			Material = UMaterial::GetDefaultMaterial(MD_Surface);
		}
	}

	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	void SetMesh_RenderThread(TSharedPtr<const FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> InMesh)
	{
		Drawn = MoveTemp(InMesh);
	}

	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
	{
		DrawnIn->store(uint32(GFrameCounterRenderThread), std::memory_order_relaxed);
		if (!Drawn.IsValid() || Drawn->Indices.Num() < 3 || Drawn->Vertices.Num() < 3 || !Material)
		{
			return;
		}
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			if (!(VisibilityMap & (1 << ViewIndex)))
			{
				continue;
			}
			FDynamicMeshBuilder Builder(Views[ViewIndex]->GetFeatureLevel(), uint32(FMath::Clamp(Drawn->Coordinates, 1, int32(MAX_STATIC_TEXCOORDS))));
			Builder.AddVertices(Drawn->Vertices);
			Builder.AddTriangles(Drawn->Indices);
			FDynamicMeshBuilderSettings Settings;
			Settings.CastShadow = CastsDynamicShadow();
			Settings.bReceivesDecals = ReceivesDecals();
			Settings.bUseSelectionOutline = false;
			Builder.GetMesh(GetLocalToWorld(), Material->GetRenderProxy(), SDPG_World, Settings, nullptr, ViewIndex, Collector);
		}
	}

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bShadowRelevance = IsShadowCast(View);
		Result.bDynamicRelevance = true;
		Result.bRenderInMainPass = ShouldRenderInMainPass();
		Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
		Result.bRenderCustomDepth = ShouldRenderCustomDepth();
		MaterialRelevance.SetPrimitiveViewRelevance(Result);
		Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
		return Result;
	}

	virtual bool CanBeOccluded() const override
	{
		return !MaterialRelevance.bDisableDepthTest;
	}

	virtual uint32 GetMemoryFootprint() const override
	{
		return uint32(sizeof(*this) + GetAllocatedSize());
	}

private:
	TSharedRef<std::atomic<uint32>, ESPMode::ThreadSafe> DrawnIn;
	TSharedPtr<const FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> Drawn;
	UMaterialInterface* Material = nullptr;
	FMaterialRelevance MaterialRelevance;
};

/**
 * A skin that the graphics chip has made: drawn from the buffers it is in, as many triangles as the chip has written
 * down. Nothing of it is known here but where it is.
 */
class FSomaFluidChipSurfaceProxy final : public FPrimitiveSceneProxy
{
public:
	FSomaFluidChipSurfaceProxy(USomaFluidSurfaceComponent* Component, const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe>& InSkin, const TSharedRef<std::atomic<uint32>, ESPMode::ThreadSafe>& InDrawnIn)
		: FPrimitiveSceneProxy(Component)
		, DrawnIn(InDrawnIn)
		, Skin(InSkin)
		, Factory(GetScene().GetFeatureLevel(), "FSomaFluidChipSurfaceProxy")
		, Material(Component->GetMaterial(0))
		, MaterialRelevance(Component->GetMaterialRelevance(GetScene().GetShaderPlatform()))
	{
		// (it stands where it is while the liquid in it goes about, and that says itself how it moves)
		bAlwaysHasVelocity = true;
		if (!Material)
		{
			Material = UMaterial::GetDefaultMaterial(MD_Surface);
		}
	}

	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override
	{
		Skin->Make_RenderThread();
		const auto Bind = [&RHICmdList](FVertexBuffer& To, const TRefCountPtr<FRDGPooledBuffer>& Of)
		{
			To.InitResource(RHICmdList);
			To.VertexBufferRHI = Of->GetRHI();
		};
		const auto View = [&RHICmdList](const TRefCountPtr<FRDGPooledBuffer>& Of, EPixelFormat As) { return Of->GetOrCreateSRV(RHICmdList, FRHIBufferSRVCreateInfo(As)); };
		// (places and ways in vertex buffers of their own: the passes that draw depth alone read the places and nothing else)
		Bind(Place, Skin->Place);
		Bind(Ways, Skin->Ways);
		Bind(Behind, Skin->Behind);
		Index.InitResource(RHICmdList);
		Index.IndexBufferRHI = Skin->Index->GetRHI();
		FLocalVertexFactory::FDataType Data;
		Data.PositionComponent = FVertexStreamComponent(&Place, 0, 12, VET_Float3);
		Data.PositionComponentSRV = View(Skin->Place, PF_R32_FLOAT);
		Data.TangentBasisComponents[0] = FVertexStreamComponent(&Ways, 0, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
		Data.TangentBasisComponents[1] = FVertexStreamComponent(&Ways, 4, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
		Data.TangentsSRV = View(Skin->Ways, PF_R8G8B8A8_SNORM);
		const int32 Pairs = int32(Skin->EachBehind) / 2;
		// (the engine takes them two pairs at a time, four times at the most)
		for (int32 n = 0; n < Pairs; n += 2)
		{
			Data.TextureCoordinates.Add(FVertexStreamComponent(&Behind, 8 * n, 8 * Pairs, n + 1 < Pairs ? VET_Float4 : VET_Float2, EVertexStreamUsage::ManualFetch));
		}
		Data.TextureCoordinatesSRV = View(Skin->Behind, PF_G32R32F);
		Data.NumTexCoords = Pairs;
		Data.LightMapCoordinateIndex = 0;
		// (white, but for what is cold: as the skin made on the processor is. And in two parts of it that nobody sees, which that one leaves full, how fast it goes: SomaLiquidGoes.ush. It is there for a vertex shader that
		// fetches it by itself and nowhere else, as every chip has it that can make a skin: as a stream the engine takes no colour but one of a byte to a part)
		Data.ColorComponentsSRV = View(Skin->Tint, PF_R16G16B16A16_UNORM);
		Data.ColorIndexMask = ~0u;
		Factory.SetData(RHICmdList, Data);
		Factory.InitResource(RHICmdList);
	}

	virtual void DestroyRenderThreadResources() override
	{
		Factory.ReleaseResource();
		Index.ReleaseResource();
		Behind.ReleaseResource();
		Ways.ReleaseResource();
		Place.ReleaseResource();
	}

	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
	{
		DrawnIn->store(uint32(GFrameCounterRenderThread), std::memory_order_relaxed);
		if (!Skin->bWritten || !Material)
		{
			return;
		}
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			if (!(VisibilityMap & (1 << ViewIndex)))
			{
				continue;
			}
			FMeshBatch& Batch = Collector.AllocateMesh();
			Batch.VertexFactory = &Factory;
			Batch.MaterialRenderProxy = Material->GetRenderProxy();
			Batch.Type = PT_TriangleList;
			Batch.DepthPriorityGroup = SDPG_World;
			Batch.ReverseCulling = IsLocalToWorldDeterminantNegative();
			Batch.CastShadow = CastsDynamicShadow();
			Batch.bUseSelectionOutline = false;
			Batch.bCanApplyViewModeOverrides = true;
			FMeshBatchElement& Element = Batch.Elements[0];
			Element.IndexBuffer = &Index;
			Element.FirstIndex = 0;
			Element.NumPrimitives = 0;
			Element.NumInstances = 1;
			Element.MinVertexIndex = 0;
			Element.MaxVertexIndex = 0;
			Element.IndirectArgsBuffer = Skin->Args->GetRHI();
			Element.IndirectArgsOffset = 0;
			Collector.AddMesh(ViewIndex, Batch);
		}
	}

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bShadowRelevance = IsShadowCast(View);
		Result.bDynamicRelevance = true;
		Result.bRenderInMainPass = ShouldRenderInMainPass();
		Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
		Result.bRenderCustomDepth = ShouldRenderCustomDepth();
		MaterialRelevance.SetPrimitiveViewRelevance(Result);
		Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
		return Result;
	}

	virtual bool CanBeOccluded() const override
	{
		return !MaterialRelevance.bDisableDepthTest;
	}

	virtual uint32 GetMemoryFootprint() const override
	{
		return uint32(sizeof(*this) + GetAllocatedSize());
	}

private:
	TSharedRef<std::atomic<uint32>, ESPMode::ThreadSafe> DrawnIn;
	TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> Skin;
	FVertexBuffer Place;
	FVertexBuffer Ways;
	FVertexBuffer Behind;
	FIndexBuffer Index;
	FLocalVertexFactory Factory;
	UMaterialInterface* Material = nullptr;
	FMaterialRelevance MaterialRelevance;
};

USomaFluidSurfaceComponent::USomaFluidSurfaceComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	SetGenerateOverlapEvents(false);
	CastShadow = false;
	bUseAsOccluder = false;
	bReceivesDecals = false;
	SetCanEverAffectNavigation(false);
}

void USomaFluidSurfaceComponent::SetSurface(TSharedPtr<const FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> InMesh, const FBox& InBox)
{
	const bool bOther = ChipSkin.IsValid();
	ChipSkin.Reset();
	Mesh = MoveTemp(InMesh);
	Box = InBox;
	UpdateBounds();
	if (bOther)
	{
		// (it was drawn from the chip's buffers: what draws it is of another kind)
		MarkRenderStateDirty();
		return;
	}
	MarkRenderTransformDirty();
	if (SceneProxy)
	{
		FSomaFluidSurfaceProxy* Proxy = static_cast<FSomaFluidSurfaceProxy*>(SceneProxy);
		ENQUEUE_RENDER_COMMAND(SomaFluidSurfaceSet)([Proxy, Sent = Mesh](FRHICommandListImmediate&)
		{
			Proxy->SetMesh_RenderThread(Sent);
		});
	}
}

void USomaFluidSurfaceComponent::SetChipSkin(const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe>& InSkin, const FBox& InBox)
{
	Box = InBox;
	UpdateBounds();
	if (ChipSkin == InSkin && (InSkin.IsValid() || !Mesh.IsValid()))
	{
		MarkRenderTransformDirty();
		return;
	}
	Mesh.Reset();
	ChipSkin = InSkin;
	MarkRenderStateDirty();
}

void USomaFluidSurfaceComponent::SetLooksSolid(bool bSolid)
{
	if (CastShadow != bSolid)
	{
		SetCastShadow(bSolid);
		SetReceivesDecals(bSolid);
	}
}

void USomaFluidSurfaceComponent::OnRegister()
{
	Super::OnRegister();
	PrecachePSOs();
}

void USomaFluidSurfaceComponent::CollectPSOPrecacheData(const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into)
{
	SomaLiquidPipelines::Says(*this, How, Into);
}

FPrimitiveSceneProxy* USomaFluidSurfaceComponent::CreateSceneProxy()
{
	if (SomaLiquidPipelines::Waits(*this))
	{
		return nullptr;
	}
	if (ChipSkin.IsValid())
	{
		return new FSomaFluidChipSurfaceProxy(this, ChipSkin, DrawnIn);
	}
	return new FSomaFluidSurfaceProxy(this, Mesh, DrawnIn);
}

FBoxSphereBounds USomaFluidSurfaceComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	if (!Box.IsValid)
	{
		return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector(1.0), 1.0);
	}
	return FBoxSphereBounds(Box).TransformBy(LocalToWorld);
}
