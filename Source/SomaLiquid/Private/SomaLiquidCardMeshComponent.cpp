#include "SomaLiquidCardMeshComponent.h"

#include "Async/ParallelFor.h"
#include "DynamicMeshBuilder.h"
#include "Engine/Engine.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshCardBuild.h"
#include "MeshCardRepresentation.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "PrimitiveViewRelevance.h"
#include "RayTracingGeometry.h"
#include "RayTracingInstance.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "SomaLiquidPipelines.h"
#include "StaticMeshResources.h"
#include "UObject/UObjectIterator.h"

namespace
{
	/** A section's points as they are now, on their way to the renderer: packed as its buffers have them. */
	struct FSomaLiquidCardMeshChange
	{
		int32 Section = 0;
		TArray<FVector3f> At;
		/** Two for each point: along the surface, and out of it. */
		TArray<FPackedNormal> Ways;
		TArray<FColor> Colours;
		TArray<FVector2f> Pattern;
		/** The middle of the whole mesh. */
		FVector Middle = FVector::ZeroVector;
	};

	/** The way along the surface, and the way out of it (its last number says which way round the third of them goes). */
	FORCEINLINE void PackLiquidWays(const FProcMeshVertex& From, FPackedNormal& Along, FPackedNormal& Out)
	{
		Along = FPackedNormal(FVector3f(From.Tangent.TangentX));
		Out = FPackedNormal(FVector3f(From.Normal));
		Out.Vector.W = From.Tangent.bFlipTangentY ? -127 : 127;
	}
}

/** The mesh as the renderer has it. */
class FSomaLiquidCardMeshProxy final : public FPrimitiveSceneProxy
{
	struct FSection
	{
		FSection(ERHIFeatureLevel::Type Level) : Factory(Level, "FSomaLiquidCardMeshProxy") {}

		UMaterialInterface* Material = nullptr;
		FStaticMeshVertexBuffers Points;
		FDynamicMeshIndexBuffer32 Corners;
		FLocalVertexFactory Factory;
		bool bShown = true;
#if RHI_RAYTRACING
		FRayTracingGeometry Traced;
#endif
	};

public:
	FSomaLiquidCardMeshProxy(USomaLiquidCardMeshComponent* Component, const FVector& InMiddle, const FVector& InCardsHalf)
		: FPrimitiveSceneProxy(Component)
		, MaterialRelevance(Component->GetMaterialRelevance(GetScene().GetShaderPlatform()))
		, Middle(InMiddle)
	{
		// (its place, its middle and its box change as it bends, and the commands the renderer keeps for it stay good through that)
		bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer = true;
		Name = Component->GetFName();
		Sections.SetNum(Component->GetNumSections());
		for (int32 i = 0; i < Sections.Num(); ++i)
		{
			const FProcMeshSection* From = Component->GetProcMeshSection(i);
			if (!From || From->ProcIndexBuffer.Num() < 3 || From->ProcVertexBuffer.Num() < 3)
			{
				continue;
			}
			TArray<FDynamicMeshVertex> Vertices;
			Vertices.SetNum(From->ProcVertexBuffer.Num());
			for (int32 v = 0; v < Vertices.Num(); ++v)
			{
				const FProcMeshVertex& Was = From->ProcVertexBuffer[v];
				FDynamicMeshVertex& Is = Vertices[v];
				Is.Position = FVector3f(Was.Position);
				Is.Color = Was.Color;
				Is.TextureCoordinate[0] = FVector2f(Was.UV0);
				Is.TextureCoordinate[1] = FVector2f(Was.UV1);
				Is.TextureCoordinate[2] = FVector2f(Was.UV2);
				Is.TextureCoordinate[3] = FVector2f(Was.UV3);
				PackLiquidWays(Was, Is.TangentX, Is.TangentZ);
			}
			Sections[i] = MakeUnique<FSection>(GetScene().GetFeatureLevel());
			FSection& To = *Sections[i];
			To.Material = Component->GetMaterial(i) ? Component->GetMaterial(i) : UMaterial::GetDefaultMaterial(MD_Surface);
			To.bShown = From->bSectionVisible;
			To.Corners.Indices = From->ProcIndexBuffer;
			To.Points.InitFromDynamicVertex(&To.Factory, Vertices, 4);
		}
		// (whether light by rays is to know of it hangs on what is said of rays below, which the engine's own constructor cannot know)
		UpdateVisibleInLumenScene();
		if (IsVisibleInLumenScene() && DoesPlatformSupportLumenGI(GetScene().GetShaderPlatform()))
		{
			Cards = MakeUnique<FCardRepresentationData>();
			FMeshCardsBuildData& Made = Cards->MeshCardsBuildData;
			Made.Bounds = FBox(-InCardsHalf, InCardsHalf);
			// (it moves between one time its light is kept and the next, as a body's skin does: what is found a little off is taken)
			Made.bMostlyTwoSided = true;
			MeshCardRepresentation::SetCardsFromBounds(Made);
		}
	}

	virtual ~FSomaLiquidCardMeshProxy() override
	{
		for (const TUniquePtr<FSection>& Each : Sections)
		{
			if (Each)
			{
				Each->Points.PositionVertexBuffer.ReleaseResource();
				Each->Points.StaticMeshVertexBuffer.ReleaseResource();
				Each->Points.ColorVertexBuffer.ReleaseResource();
				Each->Corners.ReleaseResource();
				Each->Factory.ReleaseResource();
#if RHI_RAYTRACING
				Each->Traced.ReleaseResource();
#endif
			}
		}
	}

	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override
	{
		for (const TUniquePtr<FSection>& Each : Sections)
		{
			if (Each)
			{
				Each->Points.PositionVertexBuffer.InitResource(RHICmdList);
				Each->Points.StaticMeshVertexBuffer.InitResource(RHICmdList);
				Each->Points.ColorVertexBuffer.InitResource(RHICmdList);
				Each->Corners.InitResource(RHICmdList);
				Each->Factory.InitResource(RHICmdList);
				MakeTraced(RHICmdList, *Each);
			}
		}
	}

	void Change_RenderThread(FRHICommandListBase& RHICmdList, const FSomaLiquidCardMeshChange& Change)
	{
		Middle = Change.Middle;
		if (!Sections.IsValidIndex(Change.Section) || !Sections[Change.Section])
		{
			return;
		}
		FSection& To = *Sections[Change.Section];
		Put(RHICmdList, To.Points.PositionVertexBuffer.VertexBufferRHI, Change.At.GetData(), Change.At.Num() * Change.At.GetTypeSize());
		if (!To.Points.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis())
		{
			Put(RHICmdList, To.Points.StaticMeshVertexBuffer.TangentsVertexBuffer.VertexBufferRHI, Change.Ways.GetData(), Change.Ways.Num() * Change.Ways.GetTypeSize());
		}
		Put(RHICmdList, To.Points.ColorVertexBuffer.VertexBufferRHI, Change.Colours.GetData(), Change.Colours.Num() * Change.Colours.GetTypeSize());
		if (Change.Pattern.Num() > 0)
		{
			FStaticMeshVertexBuffer& Points = To.Points.StaticMeshVertexBuffer;
			for (int32 v = 0; v < Change.Pattern.Num(); ++v)
			{
				Points.SetVertexUV(v, 0, Change.Pattern[v]);
			}
			Put(RHICmdList, Points.TexCoordVertexBuffer.VertexBufferRHI, Points.GetTexCoordData(), Points.GetTexCoordSize());
		}
		MakeTraced(RHICmdList, To);
	}

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bShadowRelevance = IsShadowCast(View);
		Result.bDynamicRelevance = IsWire(View);
		Result.bStaticRelevance = !Result.bDynamicRelevance;
		Result.bRenderInMainPass = ShouldRenderInMainPass();
		Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
		Result.bRenderCustomDepth = ShouldRenderCustomDepth();
		Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
		MaterialRelevance.SetPrimitiveViewRelevance(Result);
		Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
		return Result;
	}

	virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override
	{
		for (int32 i = 0; i < Sections.Num(); ++i)
		{
			if (Sections[i] && Sections[i]->bShown)
			{
				FMeshBatch Mesh;
				Fill(Mesh, *Sections[i], i);
				Mesh.Elements[0].PrimitiveUniformBuffer = GetUniformBuffer();
				PDI->DrawMesh(Mesh, FLT_MAX);
			}
		}
	}

	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
	{
		// (only where its triangles are to be seen as lines)
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			if (!(VisibilityMap & (1 << ViewIndex)) || !IsWire(Views[ViewIndex]) || !GEngine || !GEngine->WireframeMaterial)
			{
				continue;
			}
			FColoredMaterialRenderProxy* Lines = new FColoredMaterialRenderProxy(GEngine->WireframeMaterial->GetRenderProxy(), FLinearColor(0.f, 0.5f, 1.f));
			Collector.RegisterOneFrameMaterialProxy(Lines);
			for (int32 i = 0; i < Sections.Num(); ++i)
			{
				if (Sections[i] && Sections[i]->bShown)
				{
					FMeshBatch& Mesh = Collector.AllocateMesh();
					Fill(Mesh, *Sections[i], i);
					Mesh.Elements[0].PrimitiveUniformBufferResource = Uniforms(Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>(), Collector.GetRHICommandList());
					Mesh.bWireframe = true;
					Mesh.MaterialRenderProxy = Lines;
					Collector.AddMesh(ViewIndex, Mesh);
				}
			}
		}
	}

	virtual const FCardRepresentationData* GetMeshCardRepresentation() const override
	{
		return Cards.Get();
	}

	/** The cards' box goes along with the mesh's middle, wherever in its own space (which may be the world's) that is. */
	virtual FMatrix GetMeshCardsToWorld(int32 InstanceIndex) const override
	{
		return FTranslationMatrix(Middle) * GetLocalToWorld();
	}

#if RHI_RAYTRACING
	virtual bool IsRayTracingRelevant() const override { return true; }
	virtual bool HasRayTracingRepresentation() const override { return true; }

	virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override
	{
		const TConstArrayView<const FSceneView*> Views = Collector.GetViews();
		const uint32 VisibilityMap = Collector.GetVisibilityMap();
		const int32 First = FMath::CountTrailingZeros(VisibilityMap);
		if (!Views.IsValidIndex(First))
		{
			return;
		}
		for (int32 i = 0; i < Sections.Num(); ++i)
		{
			if (!Sections[i] || !Sections[i]->bShown || !Sections[i]->Traced.IsValid())
			{
				continue;
			}
			FRayTracingInstance Met;
			Met.Geometry = &Sections[i]->Traced;
			Met.InstanceTransforms.Add(GetLocalToWorld());
			FMeshBatch Mesh;
			Fill(Mesh, *Sections[i], 0);
			Mesh.CastRayTracedShadow = IsShadowCast(Views[First]);
			Mesh.Elements[0].PrimitiveUniformBufferResource = Uniforms(Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>(), Collector.GetRHICommandList());
			Met.Materials.Add(Mesh);
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (VisibilityMap & (1 << ViewIndex))
				{
					Collector.AddRayTracingInstance(ViewIndex, Met);
				}
			}
		}
	}
#endif

	virtual bool CanBeOccluded() const override
	{
		return !MaterialRelevance.bDisableDepthTest;
	}

	virtual uint32 GetMemoryFootprint() const override
	{
		return uint32(sizeof(*this) + GetAllocatedSize() + Sections.GetAllocatedSize());
	}

private:
	static void Put(FRHICommandListBase& RHICmdList, FRHIBuffer* Into, const void* From, uint32 Bytes)
	{
		if (Into && Bytes > 0 && Bytes <= Into->GetSize())
		{
			FMemory::Memcpy(RHICmdList.LockBuffer(Into, 0, Bytes, RLM_WriteOnly), From, Bytes);
			RHICmdList.UnlockBuffer(Into);
		}
	}

	static bool IsWire(const FSceneView* View)
	{
		return AllowDebugViewmodes() && View && View->Family && View->Family->EngineShowFlags.Wireframe;
	}

	void Fill(FMeshBatch& Mesh, const FSection& Of, int32 Segment) const
	{
		Mesh.VertexFactory = &Of.Factory;
		Mesh.MaterialRenderProxy = Of.Material->GetRenderProxy();
		Mesh.ReverseCulling = IsLocalToWorldDeterminantNegative();
		Mesh.Type = PT_TriangleList;
		Mesh.DepthPriorityGroup = SDPG_World;
		Mesh.bCanApplyViewModeOverrides = false;
		Mesh.LODIndex = 0;
		Mesh.SegmentIndex = uint8(Segment);
		Mesh.MeshIdInPrimitive = uint16(Segment);
		FMeshBatchElement& Element = Mesh.Elements[0];
		Element.IndexBuffer = &Of.Corners;
		Element.FirstIndex = 0;
		Element.NumPrimitives = Of.Corners.Indices.Num() / 3;
		Element.MinVertexIndex = 0;
		Element.MaxVertexIndex = Of.Points.PositionVertexBuffer.GetNumVertices() - 1;
	}

	const TUniformBuffer<FPrimitiveUniformShaderParameters>* Uniforms(FDynamicPrimitiveUniformBuffer& Into, FRHICommandListBase& RHICmdList) const
	{
		FPrimitiveUniformShaderParametersBuilder Builder;
		BuildUniformShaderParameters(Builder);
		Into.Set(RHICmdList, Builder);
		return &Into.UniformBuffer;
	}

	/** What rays meet of it, made anew from its points as they are. */
	void MakeTraced(FRHICommandListBase& RHICmdList, FSection& Of) const
	{
#if RHI_RAYTRACING
		if (IsRayTracingEnabled())
		{
			Of.Traced.ReleaseResource();
			FRayTracingGeometryInitializer Made;
			Made.DebugName = Name;
			Made.IndexBuffer = Of.Corners.IndexBufferRHI;
			Made.TotalPrimitiveCount = Of.Corners.Indices.Num() / 3;
			Made.GeometryType = RTGT_Triangles;
			Made.bFastBuild = true;
			Made.bAllowUpdate = false;
			FRayTracingGeometrySegment Segment;
			Segment.VertexBuffer = Of.Points.PositionVertexBuffer.VertexBufferRHI;
			Segment.MaxVertices = Of.Points.PositionVertexBuffer.GetNumVertices();
			Segment.NumPrimitives = Made.TotalPrimitiveCount;
			Made.Segments.Add(Segment);
			Of.Traced.SetInitializer(Made);
			Of.Traced.InitResource(RHICmdList);
		}
#endif
	}

	TArray<TUniquePtr<FSection>> Sections;
	FMaterialRelevance MaterialRelevance;
	TUniquePtr<FCardRepresentationData> Cards;
	FVector Middle;
	FName Name;
};

USomaLiquidCardMeshComponent::USomaLiquidCardMeshComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void USomaLiquidCardMeshComponent::OnRegister()
{
	Super::OnRegister();
	PrecachePSOs();
}

void USomaLiquidCardMeshComponent::CollectPSOPrecacheData(const FPSOPrecacheParams& How, FMaterialInterfacePSOPrecacheParamsList& Into)
{
	SomaLiquidPipelines::Says(*this, How, Into);
}

FBox USomaLiquidCardMeshComponent::Box() const
{
	FBox Round(ForceInit);
	USomaLiquidCardMeshComponent* Me = const_cast<USomaLiquidCardMeshComponent*>(this);
	for (int32 i = 0; i < GetNumSections(); ++i)
	{
		if (const FProcMeshSection* Each = Me->GetProcMeshSection(i))
		{
			Round += Each->SectionLocalBox;
		}
	}
	return Round;
}

FBoxSphereBounds USomaLiquidCardMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	const FBox Round = Box();
	FBoxSphereBounds Bounds(Round.IsValid ? FBoxSphereBounds(Round).TransformBy(LocalToWorld) : FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.0));
	Bounds.BoxExtent *= BoundsScale;
	Bounds.SphereRadius *= BoundsScale;
	return Bounds;
}

FPrimitiveSceneProxy* USomaLiquidCardMeshComponent::CreateSceneProxy()
{
	if (SomaLiquidPipelines::Waits(*this))
	{
		return nullptr;
	}
	const FBox Round = Box();
	if (!Round.IsValid)
	{
		return nullptr;
	}
	CardsHalf = Round.GetExtent() * 1.3 + 3.0;
	return new FSomaLiquidCardMeshProxy(this, Round.GetCenter(), CardsHalf);
}

void USomaLiquidCardMeshComponent::UpdateMeshSection(int32 SectionIndex, const TArray<FVector>& Vertices, const TArray<FVector>& Normals, const TArray<FVector2D>& UV0,
	const TArray<FColor>& VertexColors, const TArray<FProcMeshTangent>& Tangents)
{
	FProcMeshSection* Section = GetProcMeshSection(SectionIndex);
	const int32 Num = Section ? Section->ProcVertexBuffer.Num() : 0;
	if (Num == 0 || (Vertices.Num() > 0 && Vertices.Num() != Num))
	{
		return;
	}
	const bool bAt = Vertices.Num() == Num, bOut = Normals.Num() == Num, bPattern = UV0.Num() == Num, bColours = VertexColors.Num() == Num, bAlong = Tangents.Num() == Num;
	FSomaLiquidCardMeshChange Change;
	Change.Section = SectionIndex;
	Change.At.SetNumUninitialized(Num);
	Change.Ways.SetNumUninitialized(2 * Num);
	Change.Colours.SetNumUninitialized(bColours ? Num : 0);
	Change.Pattern.SetNumUninitialized(bPattern ? Num : 0);
	FBox Round(ForceInit);
	for (int32 v = 0; v < Num; ++v)
	{
		FProcMeshVertex& Point = Section->ProcVertexBuffer[v];
		if (bAt)
		{
			Point.Position = Vertices[v];
		}
		if (bOut)
		{
			Point.Normal = Normals[v];
		}
		if (bAlong)
		{
			Point.Tangent = Tangents[v];
		}
		if (bColours)
		{
			Change.Colours[v] = Point.Color = VertexColors[v];
		}
		if (bPattern)
		{
			Point.UV0 = UV0[v];
			Change.Pattern[v] = FVector2f(UV0[v]);
		}
		Round += Point.Position;
		Change.At[v] = FVector3f(Point.Position);
		PackLiquidWays(Point, Change.Ways[2 * v], Change.Ways[2 * v + 1]);
	}
	Section->SectionLocalBox = Round;
	const FBox All = Box();
	Change.Middle = All.GetCenter();
	if (SceneProxy && !IsRenderStateDirty())
	{
		if (HasOutgrownCards(All))
		{
			MarkRenderStateDirty();
		}
		else
		{
			FSomaLiquidCardMeshProxy* Drawn = static_cast<FSomaLiquidCardMeshProxy*>(SceneProxy);
			ENQUEUE_RENDER_COMMAND(SomaDrawnMeshChange)([Drawn, Change = MoveTemp(Change)](FRHICommandListImmediate& RHICmdList)
			{
				Drawn->Change_RenderThread(RHICmdList, Change);
			});
		}
	}
	UpdateBounds();
	MarkRenderTransformDirty();
}

bool USomaLiquidCardMeshComponent::HasOutgrownCards(const FBox& All) const
{
	const FVector Half = All.GetExtent();
	const FVector Lost = Half * 2.6 + 6.0;
	return Half.X > CardsHalf.X || Half.Y > CardsHalf.Y || Half.Z > CardsHalf.Z || CardsHalf.X > Lost.X || CardsHalf.Y > Lost.Y || CardsHalf.Z > Lost.Z;
}

void USomaLiquidCardMeshComponent::SetMeshSectionVisible(int32 SectionIndex, bool bNewVisibility)
{
	FProcMeshSection* Section = GetProcMeshSection(SectionIndex);
	if (Section && Section->bSectionVisible != bNewVisibility)
	{
		Section->bSectionVisible = bNewVisibility;
		MarkRenderStateDirty();
	}
}

