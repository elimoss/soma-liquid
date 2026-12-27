#include "SomaLiquidTwinComponent.h"

#include "Engine/CollisionProfile.h"
#include "Engine/Texture.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshCardBuild.h"
#include "MeshCardRepresentation.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "PrimitiveViewRelevance.h"
#include "RayTracingGeometry.h"
#include "RayTracingInstance.h"
#include "RenderGraphResources.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "SomaFluidGpu.h"
#include "SomaFluidSurfaceComponent.h"
#include "SomaLiquidTwinGpu.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquids.h"
#include "TextureResource.h"

/**
 * The twin as the renderer has it. The pictures its light is kept on are taken of the skin as the chip has it, as many triangles as the chip
 * says there are: so the commands for them stay good from frame to frame. What rays meet is built over the same corners and a list of
 * triangles of its own (FSomaLiquidTwinIndex), again in the same place for each picture of the game.
 */
class FSomaLiquidTwinProxy final : public FPrimitiveSceneProxy
{
public:
	FSomaLiquidTwinProxy(USomaLiquidTwinComponent* Component, const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe>& InSkin, const FVector& InMiddle, const FVector& InCardsHalf)
		: FPrimitiveSceneProxy(Component)
		, Skin(InSkin)
		, Factory(GetScene().GetFeatureLevel(), "FSomaLiquidTwinProxy")
		, Material(Component->GetMaterial(0) ? Component->GetMaterial(0) : UMaterial::GetDefaultMaterial(MD_Surface))
		, MaterialRelevance(Component->GetMaterialRelevance(GetScene().GetShaderPlatform()))
		, Middle(InMiddle)
	{
		// (its place and its box change with the liquid, and the commands the renderer keeps for it stay good through that)
		bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer = true;
		// (whether light by rays is to know of it hangs on what is said of rays below, which the engine's own constructor cannot know)
		UpdateVisibleInLumenScene();
		if (IsVisibleInLumenScene() && DoesPlatformSupportLumenGI(GetScene().GetShaderPlatform()))
		{
			Cards = MakeUnique<FCardRepresentationData>();
			FMeshCardsBuildData& Made = Cards->MeshCardsBuildData;
			Made.Bounds = FBox(-InCardsHalf, InCardsHalf);
			// (it has moved on between the picture its light is kept from and the next: what is found a little off is taken)
			Made.bMostlyTwoSided = true;
			MeshCardRepresentation::SetCardsFromBounds(Made);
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
		const auto Bind = [&RHICmdList](FVertexBuffer& To, const TRefCountPtr<FRDGPooledBuffer>& From)
		{
			To.InitResource(RHICmdList);
			To.VertexBufferRHI = From->GetRHI();
		};
		const auto View = [&RHICmdList](const TRefCountPtr<FRDGPooledBuffer>& From, EPixelFormat As) { return From->GetOrCreateSRV(RHICmdList, FRHIBufferSRVCreateInfo(As)); };
		Bind(Place, Skin->Place);
		Bind(Ways, Skin->Ways);
		Bind(Behind, Skin->Behind);
		Whole.InitResource(RHICmdList);
		Whole.IndexBufferRHI = Skin->Index->GetRHI();
		Listed.InitResource(RHICmdList);
		// (as the liquid's own skin is drawn: SomaFluidSurfaceComponent.cpp)
		FLocalVertexFactory::FDataType Data;
		Data.PositionComponent = FVertexStreamComponent(&Place, 0, 12, VET_Float3);
		Data.PositionComponentSRV = View(Skin->Place, PF_R32_FLOAT);
		Data.TangentBasisComponents[0] = FVertexStreamComponent(&Ways, 0, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
		Data.TangentBasisComponents[1] = FVertexStreamComponent(&Ways, 4, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
		Data.TangentsSRV = View(Skin->Ways, PF_R8G8B8A8_SNORM);
		const int32 Pairs = int32(Skin->EachBehind) / 2;
		for (int32 n = 0; n < Pairs; n += 2)
		{
			Data.TextureCoordinates.Add(FVertexStreamComponent(&Behind, 8 * n, 8 * Pairs, n + 1 < Pairs ? VET_Float4 : VET_Float2, EVertexStreamUsage::ManualFetch));
		}
		Data.TextureCoordinatesSRV = View(Skin->Behind, PF_G32R32F);
		Data.NumTexCoords = Pairs;
		Data.LightMapCoordinateIndex = 0;
		Data.ColorComponent = FVertexStreamComponent(&GNullColorVertexBuffer, 0, 0, VET_Color, EVertexStreamUsage::ManualFetch);
		Data.ColorComponentsSRV = GNullColorVertexBuffer.VertexBufferSRV;
		Data.ColorIndexMask = 0;
		Factory.SetData(RHICmdList, Data);
		Factory.InitResource(RHICmdList);
	}

	virtual void DestroyRenderThreadResources() override
	{
#if RHI_RAYTRACING
		Met.ReleaseResource();
#endif
		Factory.ReleaseResource();
		Listed.ReleaseResource();
		Whole.ReleaseResource();
		Behind.ReleaseResource();
		Ways.ReleaseResource();
		Place.ReleaseResource();
	}

	/** Has what rays meet built from the skin as the chip has it by now. */
	void Build_RenderThread(FRHICommandListImmediate& RHICmdList, const FVector& InMiddle, const FSomaLiquidTwinLook& Look, float SeenThrough)
	{
		Middle = InMiddle;
#if RHI_RAYTRACING
		if (!Skin->bWritten || !IsRayTracingEnabled())
		{
			return;
		}
		Shown.Look = Look;
		Shown.SeenThrough = SeenThrough;
		if (Shown.Fits_RenderThread(*Skin) || !Met.IsValid() || Met.IsEvicted())
		{
			Listed.IndexBufferRHI = Shown.Index->GetRHI();
			FRayTracingGeometryInitializer Made;
			Made.DebugName = TEXT("SomaLiquidTwin");
			Made.IndexBuffer = Listed.IndexBufferRHI;
			Made.TotalPrimitiveCount = Shown.Triangles;
			Made.GeometryType = RTGT_Triangles;
			Made.bFastBuild = true;
			Made.bAllowUpdate = false;
			Made.bAllowCompaction = false;
			FRayTracingGeometrySegment Segment;
			Segment.VertexBuffer = Place.VertexBufferRHI;
			Segment.MaxVertices = Skin->MostCorners;
			Segment.NumPrimitives = Shown.Triangles;
			Made.Segments.Add(Segment);
			Met.SetInitializer(Made);
			if (!Met.IsInitialized())
			{
				Met.InitResource(RHICmdList);
			}
			// (built right below, and never by the engine's own queue, which knows nothing of when there is something in it)
			Met.CreateRayTracingGeometry(RHICmdList, ERTAccelerationStructureBuildPriority::Skip);
			Met.SetRequiresBuild(false);
		}
		Shown.Write_RenderThread(RHICmdList, *Skin);
		// (as the engine's own call for one of them does, which 5.9 gives up: with a buffer to work in)
		FRayTracingGeometryBuildParams Builds;
		Builds.Geometry = Met.GetRHI();
		Builds.BuildMode = EAccelerationStructureBuildMode::Build;
		FRHIBufferRange WorksIn{};
		WorksIn.Buffer = RHICmdList.CreateBuffer(FRHIBufferCreateDesc::Create(TEXT("SomaLiquidTwinWorksIn"), Builds.Geometry->GetSizeInfo().BuildScratchSize, 0, EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::RayTracingScratch).SetInitialState(ERHIAccess::UAVCompute));
		RHICmdList.BuildAccelerationStructures(MakeArrayView(&Builds, 1), WorksIn);
		bBuilt = true;
#endif
	}

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bShadowRelevance = false;
		Result.bStaticRelevance = true;
		Result.bRenderInMainPass = ShouldRenderInMainPass();
		MaterialRelevance.SetPrimitiveViewRelevance(Result);
		return Result;
	}

	virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override
	{
		FMeshBatch Mesh;
		Fill(Mesh);
		FMeshBatchElement& Element = Mesh.Elements[0];
		Element.IndexBuffer = &Whole;
		Element.NumPrimitives = 0;
		Element.IndirectArgsBuffer = Skin->Args->GetRHI();
		Element.IndirectArgsOffset = 0;
		Element.PrimitiveUniformBuffer = GetUniformBuffer();
		PDI->DrawMesh(Mesh, FLT_MAX);
	}

	virtual const FCardRepresentationData* GetMeshCardRepresentation() const override
	{
		return Cards.Get();
	}

	/** The cards' box goes along with the liquid's middle. */
	virtual FMatrix GetMeshCardsToWorld(int32 InstanceIndex) const override
	{
		return FTranslationMatrix(Middle) * GetLocalToWorld();
	}

#if RHI_RAYTRACING
	virtual bool IsRayTracingRelevant() const override { return true; }
	virtual bool HasRayTracingRepresentation() const override { return true; }

	virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override
	{
		if (!bBuilt || !Met.IsValid())
		{
			return;
		}
		FRayTracingInstance Is;
		Is.Geometry = &Met;
		Is.InstanceTransforms.Add(GetLocalToWorld());
		FMeshBatch Mesh;
		Fill(Mesh);
		Mesh.Elements[0].IndexBuffer = &Listed;
		Mesh.Elements[0].NumPrimitives = Shown.Triangles;
		FDynamicPrimitiveUniformBuffer& Uniforms = Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
		FPrimitiveUniformShaderParametersBuilder Builder;
		BuildUniformShaderParameters(Builder);
		Uniforms.Set(Collector.GetRHICommandList(), Builder);
		Mesh.Elements[0].PrimitiveUniformBufferResource = &Uniforms.UniformBuffer;
		Is.Materials.Add(Mesh);
		const uint32 VisibilityMap = Collector.GetVisibilityMap();
		for (int32 ViewIndex = 0; ViewIndex < Collector.GetViews().Num(); ++ViewIndex)
		{
			if (VisibilityMap & (1 << ViewIndex))
			{
				Collector.AddRayTracingInstance(ViewIndex, Is);
			}
		}
	}
#endif

	virtual uint32 GetMemoryFootprint() const override
	{
		return uint32(sizeof(*this) + GetAllocatedSize());
	}

private:
	void Fill(FMeshBatch& Mesh) const
	{
		Mesh.VertexFactory = &Factory;
		Mesh.MaterialRenderProxy = Material->GetRenderProxy();
		Mesh.ReverseCulling = IsLocalToWorldDeterminantNegative();
		Mesh.Type = PT_TriangleList;
		Mesh.DepthPriorityGroup = SDPG_World;
		Mesh.CastShadow = false;
		Mesh.CastRayTracedShadow = false;
		Mesh.bCanApplyViewModeOverrides = false;
		Mesh.LODIndex = 0;
		// (the only part that its geometry for rays has: without being told, the engine looks for none and stops)
		Mesh.SegmentIndex = 0;
		FMeshBatchElement& Element = Mesh.Elements[0];
		Element.FirstIndex = 0;
		Element.NumInstances = 1;
		Element.MinVertexIndex = 0;
		Element.MaxVertexIndex = Skin->MostCorners - 1;
	}

	TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> Skin;
	FSomaLiquidTwinIndex Shown;
	FVertexBuffer Place;
	FVertexBuffer Ways;
	FVertexBuffer Behind;
	/** The skin's own list of triangles, and the mirrors'. */
	FIndexBuffer Whole;
	FIndexBuffer Listed;
	FLocalVertexFactory Factory;
#if RHI_RAYTRACING
	FRayTracingGeometry Met;
#endif
	UMaterialInterface* Material = nullptr;
	FMaterialRelevance MaterialRelevance;
	TUniquePtr<FCardRepresentationData> Cards;
	FVector Middle;
	bool bBuilt = false;
};

USomaLiquidTwinComponent::USomaLiquidTwinComponent()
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
	bAffectDynamicIndirectLighting = true;
	bAffectIndirectLightingWhileHidden = true;
}

bool USomaLiquidTwinComponent::IsSolid(const UMaterialInterface& Look)
{
	return !IsTranslucentBlendMode(Look) && !Look.GetShadingModels().HasShadingModel(MSM_SingleLayerWater);
}

void USomaLiquidTwinComponent::LookOf(const UMaterialInterface& From, UMaterialInstanceDynamic& To)
{
	// (each number of a look is a parameter of its name in both, and what is as it was costs next to nothing to say again)
	for (TFieldIterator<FProperty> It(FSomaLiquidLook::StaticStruct()); It; ++It)
	{
		const FName Name = It->GetFName();
		float Number = 0.f;
		FLinearColor Colour = FLinearColor::Black;
		if (CastField<FFloatProperty>(*It) && From.GetScalarParameterValue(FHashedMaterialParameterInfo(Name), Number))
		{
			To.SetScalarParameterValue(Name, Number);
		}
		else if (CastField<FStructProperty>(*It) && From.GetVectorParameterValue(FHashedMaterialParameterInfo(Name), Colour))
		{
			To.SetVectorParameterValue(Name, Colour);
		}
	}
}

void USomaLiquidTwinComponent::Dress()
{
	const USomaFluidSurfaceComponent* Liquid = Of.Get();
	UMaterialInterface* Wears = Liquid ? Liquid->GetMaterial(0) : nullptr;
	if (!Wears)
	{
		return;
	}
	if (IsSolid(*Wears))
	{
		// (a game's own, and solid: a mirror shows it as it is)
		Solid = nullptr;
		Its = FSomaLiquidTwinLook();
		Table = nullptr;
		if (GetMaterial(0) != Wears)
		{
			SetMaterial(0, Wears);
		}
		return;
	}
	const UMaterialInterface* Mixed = USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Mixed);
	UMaterialInterface* Base = USomaLiquidMaterials::BaseMaterial(Mixed && Wears->GetMaterial() == Mixed->GetMaterial() ? ESomaLiquidSurface::TwinMixed : ESomaLiquidSurface::Twin);
	if (!Base)
	{
		return;
	}
	if (!Solid || Solid->Parent != Base)
	{
		Solid = UMaterialInstanceDynamic::Create(Base, this);
		SetMaterial(0, Solid);
	}
	LookOf(*Wears, *Solid);
	// (and whether the skin says where among its veins a point of it lies)
	static const FName Veined(TEXT("Veined"));
	float Says = 0.f;
	Wears->GetScalarParameterValue(FHashedMaterialParameterInfo(Veined), Says);
	Solid->SetScalarParameterValue(Veined, Says);
	static const FName Looks(TEXT("Looks")), Takes(TEXT("Takes")), Scatters(TEXT("Scatters")), Shows(TEXT("Shows")), Left(TEXT("CoatShowsLeft")), Tints(TEXT("CoatTints"));
	Its = FSomaLiquidTwinLook();
	Table = nullptr;
	if (UTexture* Has = nullptr; Wears->GetTextureParameterValue(FHashedMaterialParameterInfo(Looks), Has) && Has)
	{
		// (several liquids in one skin: the numbers of each are in that table)
		Solid->SetTextureParameterValue(Looks, Has);
		Table = Has;
		const auto Texel = [](FName Name) { int32 Of = 0, Part = 0; USomaLiquidMaterials::PlaceOf(Name, Of, Part); return uint32(Of); };
		const auto Place = [](FName Name) { int32 Of = 0, Part = 0; USomaLiquidMaterials::PlaceOf(Name, Of, Part); return uint32(4 * Of + Part); };
		Its.Places = FUintVector4(Texel(Takes), Texel(Scatters), Place(Shows), Place(Left));
		Its.FilmPlace = Place(Tints);
		return;
	}
	const auto Number = [this](FName Name, float Else)
	{
		Solid->GetScalarParameterValue(FHashedMaterialParameterInfo(Name), Else);
		return Else;
	};
	FLinearColor Taken = FLinearColor::White, Scattered = FLinearColor::Black;
	Solid->GetVectorParameterValue(FHashedMaterialParameterInfo(Takes), Taken);
	Solid->GetVectorParameterValue(FHashedMaterialParameterInfo(Scatters), Scattered);
	Its.Stops = FVector4f(Taken.R + Scattered.R, Taken.G + Scattered.G, Taken.B + Scattered.B, FMath::Clamp(Number(Shows, 1.f), 0.f, 1.f));
	Its.Film = FVector2f(FMath::Clamp(Number(Left, 1.f), 0.f, 1.f), FMath::Max(Number(Tints, 0.f), 0.f));
}

void USomaLiquidTwinComponent::Take()
{
	const USomaFluidSurfaceComponent* Liquid = Of.Get();
	if (Liquid)
	{
		Liquid->MetByRays();
	}
	const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> Now = Liquid ? Liquid->GetChipSkin() : nullptr;
	const bool bOther = Now != Skin;
	Skin = Now;
	Box = Skin.IsValid() ? Liquid->GetBox() : FBox(ForceInit);
	UpdateBounds();
	const FVector Half = Box.IsValid ? Box.GetExtent() : FVector::ZeroVector, Lost = Half * 3.5 + 40.0;
	// (another skin; or it has outgrown the box its light is kept in, or is lost in it)
	if (bOther || (Skin.IsValid() && (Half.X > CardsHalf.X || Half.Y > CardsHalf.Y || Half.Z > CardsHalf.Z || CardsHalf.X > Lost.X || CardsHalf.Y > Lost.Y || CardsHalf.Z > Lost.Z)))
	{
		MarkRenderStateDirty();
	}
	else
	{
		MarkRenderTransformDirty();
	}
}

void USomaLiquidTwinComponent::Build(float SeenThrough)
{
	if (SceneProxy)
	{
		FSomaLiquidTwinProxy* Drawn = static_cast<FSomaLiquidTwinProxy*>(SceneProxy);
		const UTexture* Looks = Table.Get();
		Its.Table = Looks ? Looks->GetResource() : nullptr;
		ENQUEUE_RENDER_COMMAND(SomaLiquidTwinBuild)([Drawn, Middle = Box.GetCenter(), Look = Its, SeenThrough](FRHICommandListImmediate& RHICmdList)
		{
			Drawn->Build_RenderThread(RHICmdList, Middle, Look, SeenThrough);
		});
		// (the pictures its light is kept on are of a moment ago)
		InvalidateLumenSurfaceCache();
	}
}

FPrimitiveSceneProxy* USomaLiquidTwinComponent::CreateSceneProxy()
{
	if (!Skin.IsValid() || !Box.IsValid)
	{
		return nullptr;
	}
	CardsHalf = Box.GetExtent() * 1.5 + 8.0;
	return new FSomaLiquidTwinProxy(this, Skin, Box.GetCenter(), CardsHalf);
}

FBoxSphereBounds USomaLiquidTwinComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	if (!Box.IsValid)
	{
		return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector(1.0), 1.0);
	}
	return FBoxSphereBounds(Box).TransformBy(LocalToWorld);
}
