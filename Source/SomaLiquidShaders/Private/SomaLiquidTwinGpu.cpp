#include "SomaLiquidTwinGpu.h"

#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderResource.h"
#include "RHIGPUReadback.h"
#include "ShaderParameterStruct.h"
#include "SomaFluidGpu.h"

class FSomaLiquidTwinCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSomaLiquidTwinCS);
	SHADER_USE_PARAMETER_STRUCT(FSomaLiquidTwinCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, Index)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, Args)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float2>, Behind)
		SHADER_PARAMETER(uint32, PairsEach)
		SHADER_PARAMETER(uint32, MostTriangles)
		SHADER_PARAMETER(FVector4f, Stops)
		SHADER_PARAMETER(FVector2f, Film)
		SHADER_PARAMETER(float, SeenThrough)
		SHADER_PARAMETER(uint32, Several)
		SHADER_PARAMETER_TEXTURE(Texture2D<float4>, Looks)
		SHADER_PARAMETER(FUintVector4, Places)
		SHADER_PARAMETER(uint32, FilmPlace)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Shown)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};
IMPLEMENT_GLOBAL_SHADER(FSomaLiquidTwinCS, "/Plugin/SomaLiquid/Private/SomaLiquidTwin.usf", "LiquidTwinCS", SF_Compute);

FSomaLiquidTwinIndex::FSomaLiquidTwinIndex() = default;
FSomaLiquidTwinIndex::~FSomaLiquidTwinIndex() = default;

bool FSomaLiquidTwinIndex::Fits_RenderThread(const FSomaFluidGpuSkin& Of)
{
	for (; Heard < Asks && Asked[Heard % MostAsked]->IsReady(); ++Heard)
	{
		FRHIGPUBufferReadback& Back = *Asked[Heard % MostAsked];
		if (const uint32* Said = static_cast<const uint32*>(Back.Lock(sizeof(uint32))))
		{
			Has = *Said / 3;
		}
		Back.Unlock();
	}
	// (before anything was heard: what a splash has)
	const uint32 Most = FMath::Max(2 * Of.MostSquares, 1u), Needs = Heard > 0 ? Has : 40000u;
	const bool bShort = uint64(Needs) * 10 > uint64(Triangles) * 9 && Triangles < Most, bLong = Triangles > 16384u && uint64(Needs) * 4 < uint64(Triangles);
	if (Index.IsValid() && !bShort && !bLong && Triangles <= Most)
	{
		return false;
	}
	Triangles = FMath::Clamp(Align(Needs + Needs / 2, 4096u), 4096u, FMath::Max(Most, 4096u));
	FRDGBufferDesc Desc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 3 * Triangles);
	Desc.Usage = (Desc.Usage & ~EBufferUsageFlags::VertexBuffer) | EBufferUsageFlags::IndexBuffer;
	Index = AllocatePooledBuffer(Desc, TEXT("SomaLiquidTwin.Index"));
	return true;
}

void FSomaLiquidTwinIndex::Write_RenderThread(FRHICommandListImmediate& RHICmdList, const FSomaFluidGpuSkin& Of)
{
	FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaLiquidTwin"));
	FRDGBufferRef Skin = GraphBuilder.RegisterExternalBuffer(Of.Index), Args = GraphBuilder.RegisterExternalBuffer(Of.Args),
		Behind = GraphBuilder.RegisterExternalBuffer(Of.Behind), Shown = GraphBuilder.RegisterExternalBuffer(Index);
	for (FRDGBufferRef Each : { Skin, Args, Behind, Shown })
	{
		GraphBuilder.UseInternalAccessMode(Each);
	}
	FSomaLiquidTwinCS::FParameters* Pass = GraphBuilder.AllocParameters<FSomaLiquidTwinCS::FParameters>();
	Pass->Index = GraphBuilder.CreateSRV(Skin, PF_R32_UINT);
	Pass->Args = GraphBuilder.CreateSRV(Args, PF_R32_UINT);
	Pass->Behind = GraphBuilder.CreateSRV(Behind, PF_G32R32F);
	Pass->PairsEach = Of.EachBehind / 2;
	Pass->MostTriangles = Triangles;
	FRHITexture* Table = Look.Table ? Look.Table->TextureRHI.GetReference() : nullptr;
	Pass->Stops = Look.Stops;
	Pass->Film = Look.Film;
	Pass->SeenThrough = SeenThrough;
	Pass->Several = Table ? 1u : 0u;
	Pass->Looks = Table ? Table : GBlackTexture->TextureRHI.GetReference();
	Pass->Places = Look.Places;
	Pass->FilmPlace = Look.FilmPlace;
	Pass->Shown = GraphBuilder.CreateUAV(Shown, PF_R32_UINT);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaLiquidTwin %u", Triangles), ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
		TShaderMapRef<FSomaLiquidTwinCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Pass, FIntVector(int32(FMath::DivideAndRoundUp(Triangles, 64u)), 1, 1));
	if (Asks - Heard < MostAsked)
	{
		TUniquePtr<FRHIGPUBufferReadback>& Back = Asked[Asks % MostAsked];
		if (!Back)
		{
			Back = MakeUnique<FRHIGPUBufferReadback>(TEXT("SomaLiquidTwin.Has"));
		}
		AddEnqueueCopyPass(GraphBuilder, Back.Get(), Args, sizeof(uint32));
		++Asks;
	}
	// (left as the liquid leaves them for the renderer, which knows nothing of this graph)
	FRDGExternalAccessQueue Read;
	for (FRDGBufferRef Each : { Skin, Behind, Shown })
	{
		Read.Add(Each, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask);
	}
	Read.Add(Args, ERHIAccess::IndirectArgs);
	Read.Submit(GraphBuilder);
	GraphBuilder.Execute();
}
