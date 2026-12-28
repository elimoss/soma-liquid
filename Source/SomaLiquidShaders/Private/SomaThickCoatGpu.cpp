#include "SomaThickCoatGpu.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "RHIStaticStates.h"
#include "ShaderParameterStruct.h"
#include "SomaLiquidBuffers.h"
#include "SomaThickCoatLay.h"

DECLARE_GPU_STAT_NAMED(SomaThickCoat, TEXT("SomaThickCoat"));

BEGIN_SHADER_PARAMETER_STRUCT(FSomaThickCoatParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, CellAt)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, CellOf)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CellNext)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CellTexels)
	SHADER_PARAMETER(uint32, NumCells)
	SHADER_PARAMETER(float, Apart)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Downs)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Film)
	SHADER_PARAMETER(FVector4f, Thick)
	SHADER_PARAMETER(float, DeltaTime)
	SHADER_PARAMETER(float, Runs)
	SHADER_PARAMETER(float, RunsMost)
	SHADER_PARAMETER(float, Rests)
	SHADER_PARAMETER(float, Levels)
	SHADER_PARAMETER(float, Gathers)
	SHADER_PARAMETER(float, Piles)
	SHADER_PARAMETER(float, Hangs)
	SHADER_PARAMETER(float, Collars)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Had)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Has)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Touched)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, VoxelOf)
	SHADER_PARAMETER(uint32, NumVoxels)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RunIs)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, RunCells)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, RunHas)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RunHad)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, RunAt)
	SHADER_PARAMETER(uint32, NumRuns)
	SHADER_PARAMETER(float, Fronts)
	SHADER_PARAMETER(float, Proud)
	SHADER_PARAMETER(FUintVector3, VolumeSize)
	SHADER_PARAMETER(FVector3f, VolumeFrom)
	SHADER_PARAMETER(float, VoxelWide)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float2>, Volume)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float2>, VolumeWas)
	SHADER_PARAMETER_SAMPLER(SamplerState, VolumeSampler)
	SHADER_PARAMETER(uint32, GroupsAcross)
END_SHADER_PARAMETER_STRUCT()

#define SOMA_THICK_PASS(Name) \
	class FSomaThick##Name##CS final : public FGlobalShader \
	{ \
	public: \
		DECLARE_GLOBAL_SHADER(FSomaThick##Name##CS); \
		SHADER_USE_PARAMETER_STRUCT(FSomaThick##Name##CS, FGlobalShader); \
		using FParameters = FSomaThickCoatParameters; \
		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) \
		{ \
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5); \
		} \
	}; \
	IMPLEMENT_GLOBAL_SHADER(FSomaThick##Name##CS, "/Plugin/SomaLiquid/Private/SomaThickCoat.usf", "Thick" #Name "CS", SF_Compute)

SOMA_THICK_PASS(Flow);
SOMA_THICK_PASS(Runs);
SOMA_THICK_PASS(Take);
SOMA_THICK_PASS(Fill);

FSomaThickCoatGpu::FSomaThickCoatGpu(const TSharedRef<const FSomaThickCoatLay, ESPMode::ThreadSafe>& InLay) : Lay(InLay) {}

FSomaThickCoatGpu::~FSomaThickCoatGpu()
{
	if (AtThere.IsValid() && !IsInRenderingThread())
	{
		ENQUEUE_RENDER_COMMAND(SomaThickCoatGone)([A = MoveTemp(AtThere), B = MoveTemp(OfThere), C = MoveTemp(NextThere), D = MoveTemp(TexelsThere), E = MoveTemp(VoxelsThere), F = MoveTemp(OnThere), G = MoveTemp(HasThere), H = MoveTemp(TouchedThere), I = MoveTemp(RunsThere), J = MoveTemp(RunCellsThere),
			K = MoveTemp(RunsAtThere), L = MoveTemp(RunHasThere)](FRHICommandListImmediate&) {});
	}
}

/** What every pass over a coat has: its lay, what it is now, and what touches it. */
struct FSomaThickCoatGpu::FPass
{
	FRDGBuilder& GraphBuilder;
	FSomaThickCoatGpu& Mine;
	FSomaThickCoatParameters By;
	FRDGTextureRef Film = nullptr;
	FRDGTextureRef Volume = nullptr;
	FRDGBufferRef Has = nullptr;
	FRDGBufferRef Touched = nullptr;
	FRDGBufferRef RunHas = nullptr;

	FPass(FRDGBuilder& InGraphBuilder, FSomaThickCoatGpu& InMine, FRHITexture* InFilm, FRHITexture* InVolume, const FVector4f& Thick)
		: GraphBuilder(InGraphBuilder), Mine(InMine)
	{
		FMemory::Memzero(By);
		const FSomaThickCoatLay& Its = Mine.GetLay();
		const int32 Num = Its.At.Num();
		By.CellAt = GraphBuilder.CreateSRV(There(Mine.AtThere, TEXT("SomaThickCoat.At"), 16, Num, Its.At.GetData()));
		By.CellOf = GraphBuilder.CreateSRV(There(Mine.OfThere, TEXT("SomaThickCoat.Of"), 16, Num, Its.Of.GetData()));
		By.CellNext = GraphBuilder.CreateSRV(There(Mine.NextThere, TEXT("SomaThickCoat.Next"), 4, Its.Next.Num(), Its.Next.GetData()));
		By.CellTexels = GraphBuilder.CreateSRV(There(Mine.TexelsThere, TEXT("SomaThickCoat.Texels"), 4, Its.TexelsIn.Num(), Its.TexelsIn.GetData()));
		By.VoxelOf = GraphBuilder.CreateSRV(There(Mine.VoxelsThere, TEXT("SomaThickCoat.Voxels"), 16, Its.Voxels.Num(), Its.Voxels.GetData()));
		By.RunIs = GraphBuilder.CreateSRV(There(Mine.RunsThere, TEXT("SomaThickCoat.Runs"), 16, Its.Runs.Num(), Its.Runs.GetData()));
		By.RunCells = GraphBuilder.CreateSRV(There(Mine.RunCellsThere, TEXT("SomaThickCoat.RunCells"), 4, Its.RunCells.Num(), Its.RunCells.GetData()));
		By.RunAt = GraphBuilder.CreateSRV(There(Mine.RunsAtThere, TEXT("SomaThickCoat.RunsAt"), 8, Its.RunsAt.Num(), Its.RunsAt.GetData()));
		By.NumRuns = uint32(Its.Runs.Num());
		By.NumCells = uint32(Num);
		By.NumVoxels = uint32(Its.Voxels.Num());
		By.Apart = Its.Apart;
		By.Thick = Thick;
		By.VolumeSize = FUintVector3(uint32(Its.Across.X), uint32(Its.Across.Y), uint32(Its.Across.Z));
		By.VolumeFrom = Its.Corner;
		By.VoxelWide = Its.Wide;
		By.Proud = FSomaThickCoatStep().Proud;
		By.GroupsAcross = 1024;
		Has = There(Mine.HasThere, TEXT("SomaThickCoat.Has"), 16, Num, nullptr);
		Touched = There(Mine.TouchedThere, TEXT("SomaThickCoat.Touched"), 4, Num, nullptr);
		RunHas = There(Mine.RunHasThere, TEXT("SomaThickCoat.RunHas"), 16, Its.Runs.Num(), nullptr);
		Film = RegisterExternalTexture(GraphBuilder, InFilm, TEXT("SomaWetMap"));
		Volume = RegisterExternalTexture(GraphBuilder, InVolume, TEXT("SomaThickCoat.Volume"));
	}

	FRDGBufferRef There(TRefCountPtr<FRDGPooledBuffer>& Buffer, const TCHAR* Name, uint32 Each, int32 Num, const void* From)
	{
		if (Buffer.IsValid())
		{
			return GraphBuilder.RegisterExternalBuffer(Buffer);
		}
		const bool bUploads = From && Num > 0;
		FRDGBufferRef Fresh = GraphBuilder.CreateBuffer(bUploads ? SomaLiquidBuffers::Uploaded(Each, Num) : SomaLiquidBuffers::Written(Each, Num), Name);
		if (bUploads)
		{
			GraphBuilder.QueueBufferUpload(Fresh, From, uint64(Each) * uint64(Num), ERDGInitialDataFlags::NoCopy);
		}
		else
		{
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Fresh), 0u);
		}
		Buffer = GraphBuilder.ConvertToExternalBuffer(Fresh);
		return Fresh;
	}

	static FIntVector Groups(int32 Num)
	{
		const int32 All = FMath::DivideAndRoundUp(Num, 64);
		return All <= 1024 ? FIntVector(FMath::Max(All, 1), 1, 1) : FIntVector(1024, FMath::DivideAndRoundUp(All, 1024), 1);
	}

	/** A buffer for what the cells have after a pass. It is what they have from then on. */
	FRDGBufferRef Fresh()
	{
		FRDGBufferRef Made = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Written(16, Mine.Lay->At.Num()), TEXT("SomaThickCoat.Has"));
		Mine.HasThere = GraphBuilder.ConvertToExternalBuffer(Made);
		return Made;
	}

	/** Writes what the cells have into the volume, and runs it all. */
	void Done()
	{
		FSomaThickCoatParameters* Pass = GraphBuilder.AllocParameters<FSomaThickCoatParameters>(&By);
		Pass->Had = GraphBuilder.CreateSRV(Has);
		Pass->RunHad = GraphBuilder.CreateSRV(RunHas);
		Pass->Volume = GraphBuilder.CreateUAV(Volume);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaThickFill"), TShaderMapRef<FSomaThickFillCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Pass, Groups(Mine.Lay->Voxels.Num()));
		GraphBuilder.SetTextureAccessFinal(Film, ERHIAccess::SRVMask);
		GraphBuilder.SetTextureAccessFinal(Volume, ERHIAccess::SRVMask);
	}
};

void FSomaThickCoatGpu::Steps(TFunction<FRHITexture*()>&& Film, TFunction<FRHITexture*()>&& Volume, FSomaThickCoatStep&& By)
{
	check(IsInGameThread());
	if (By.Downs.Num() != Lay->Bones.Num() || By.DeltaTime <= 0.f)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(SomaThickCoatSteps)([Mine = AsShared(), Film = MoveTemp(Film), Volume = MoveTemp(Volume), By = MoveTemp(By)](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture *const FilmIs = Film(), *const VolumeIs = Volume();
		if (!FilmIs || !VolumeIs)
		{
			return;
		}
		TUniquePtr<FRHIGPUBufferReadback> HasBack, TouchedBack;
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaThickCoat"));
		{
			RDG_EVENT_SCOPE_STAT(GraphBuilder, SomaThickCoat, "SomaThickCoat");
			FPass Now(GraphBuilder, *Mine, FilmIs, VolumeIs, By.Thick);
			FRDGBufferRef Downs = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Uploaded(16, By.Downs.Num()), TEXT("SomaThickCoat.Downs"));
			GraphBuilder.QueueBufferUpload(Downs, By.Downs.GetData(), 16 * uint64(By.Downs.Num()), ERDGInitialDataFlags::NoCopy);
			Now.By.Downs = GraphBuilder.CreateSRV(Downs);
			Now.By.Runs = By.Runs;
			Now.By.RunsMost = By.RunsMost;
			Now.By.Rests = By.Rests;
			Now.By.Levels = By.Levels;
			Now.By.Gathers = By.Gathers;
			Now.By.Piles = By.Piles;
			Now.By.Hangs = By.Hangs;
			Now.By.Collars = By.Collars;
			Now.By.Fronts = By.Fronts;
			Now.By.Proud = By.Proud;
			// (a long frame in steps of a thirtieth of a second at the most: a coat that runs further than from one cell to the next in a step would be torn up)
			const int32 Turns = FMath::Clamp(FMath::CeilToInt32(30.f * By.DeltaTime - 0.01f), 1, 3);
			Now.By.DeltaTime = FMath::Min(By.DeltaTime / float(Turns), 0.034f);
			if (By.Told)
			{
				TouchedBack = MakeUnique<FRHIGPUBufferReadback>(TEXT("SomaThickCoat.Touched"));
				AddEnqueueCopyPass(GraphBuilder, TouchedBack.Get(), Now.Touched, 4u * uint32(Mine->Lay->At.Num()));
			}
			for (int32 k = 0; k < Turns; ++k)
			{
				FSomaThickCoatParameters* Pass = GraphBuilder.AllocParameters<FSomaThickCoatParameters>(&Now.By);
				Pass->Film = Now.Film;
				Pass->Had = GraphBuilder.CreateSRV(Now.Has);
				Now.Has = Now.Fresh();
				Pass->Has = GraphBuilder.CreateUAV(Now.Has);
				Pass->Touched = GraphBuilder.CreateUAV(Now.Touched);
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaThickFlow"), TShaderMapRef<FSomaThickFlowCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Pass, FPass::Groups(Mine->Lay->At.Num()));
			}
			if (Mine->Lay->Runs.Num() > 0)
			{
				FSomaThickCoatParameters* Pass = GraphBuilder.AllocParameters<FSomaThickCoatParameters>(&Now.By);
				Pass->DeltaTime = FMath::Min(By.DeltaTime, 0.1f);
				Pass->Had = GraphBuilder.CreateSRV(Now.Has);
				Pass->RunHas = GraphBuilder.CreateUAV(Now.RunHas);
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaThickRuns"), TShaderMapRef<FSomaThickRunsCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Pass, FPass::Groups(Mine->Lay->Runs.Num()));
			}
			Now.Done();
			if (By.Told)
			{
				HasBack = MakeUnique<FRHIGPUBufferReadback>(TEXT("SomaThickCoat.Has"));
				AddEnqueueCopyPass(GraphBuilder, HasBack.Get(), Now.Has, 16u * uint32(Mine->Lay->At.Num()));
			}
		}
		GraphBuilder.Execute();
		if (HasBack.IsValid() && TouchedBack.IsValid())
		{
			const int32 Num = Mine->Lay->At.Num();
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			const FVector4f* const Has = static_cast<const FVector4f*>(HasBack->Lock(16u * uint32(Num)));
			const float* const Touched = static_cast<const float*>(TouchedBack->Lock(4u * uint32(Num)));
			if (Has && Touched)
			{
				By.Told(MakeArrayView(Has, Num), MakeArrayView(Touched, Num));
			}
			TouchedBack->Unlock();
			HasBack->Unlock();
		}
	});
}

void FSomaThickCoatGpu::TakesOver(TFunction<FRHITexture*()>&& Film, TFunction<FRHITexture*()>&& Volume, TFunction<FRHITexture*()>&& Was, const FVector4f& Thick)
{
	check(IsInGameThread());
	ENQUEUE_RENDER_COMMAND(SomaThickCoatTakesOver)([Mine = AsShared(), Film = MoveTemp(Film), Volume = MoveTemp(Volume), Was = MoveTemp(Was), Thick](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture *const FilmIs = Film(), *const VolumeIs = Volume(), *const WasIs = Was();
		if (!FilmIs || !VolumeIs || !WasIs || WasIs->GetDesc().Extent != VolumeIs->GetDesc().Extent || WasIs->GetDesc().Depth != VolumeIs->GetDesc().Depth)
		{
			return;
		}
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaThickCoatTakesOver"));
		FPass Now(GraphBuilder, *Mine, FilmIs, VolumeIs, Thick);
		const FRDGTextureRef Copied = RegisterExternalTexture(GraphBuilder, WasIs, TEXT("SomaThickCoat.Was"));
		FSomaThickCoatParameters* Pass = GraphBuilder.AllocParameters<FSomaThickCoatParameters>(&Now.By);
		Pass->Film = Now.Film;
		Pass->VolumeWas = Copied;
		Pass->VolumeSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Now.Has = Now.Fresh();
		Pass->Has = GraphBuilder.CreateUAV(Now.Has);
		Pass->RunHas = GraphBuilder.CreateUAV(Now.RunHas);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaThickTake"), TShaderMapRef<FSomaThickTakeCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Pass, FPass::Groups(Mine->Lay->At.Num()));
		GraphBuilder.SetTextureAccessFinal(Copied, ERHIAccess::SRVMask);
		Now.Done();
		GraphBuilder.Execute();
	});
}

void FSomaThickCoatGpu::Empties(TFunction<FRHITexture*()>&& Volume)
{
	check(IsInGameThread());
	ENQUEUE_RENDER_COMMAND(SomaThickCoatEmpties)([Volume = MoveTemp(Volume)](FRHICommandListImmediate& RHICmdList)
	{
		if (FRHITexture* const Has = Volume())
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaThickCoatEmpties"));
			const FRDGTextureRef Is = RegisterExternalTexture(GraphBuilder, Has, TEXT("SomaThickCoat.Volume"));
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Is), FLinearColor(0.f, 0.f, 0.f, 0.f));
			GraphBuilder.SetTextureAccessFinal(Is, ERHIAccess::SRVMask);
			GraphBuilder.Execute();
		}
	});
}

void FSomaThickCoatGpu::Copies(TFunction<FRHITexture*()>&& From, TFunction<FRHITexture*()>&& To)
{
	check(IsInGameThread());
	ENQUEUE_RENDER_COMMAND(SomaThickCoatCopies)([From = MoveTemp(From), To = MoveTemp(To)](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture *const Has = From(), *const Gets = To();
		if (Has && Gets && Has->GetDesc().Extent == Gets->GetDesc().Extent && Has->GetDesc().Depth == Gets->GetDesc().Depth && Has->GetFormat() == Gets->GetFormat())
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaThickCoatCopies"));
			const FRDGTextureRef Is = RegisterExternalTexture(GraphBuilder, Has, TEXT("SomaThickCoat.Volume")), Made = RegisterExternalTexture(GraphBuilder, Gets, TEXT("SomaThickCoat.Copy"));
			AddCopyTexturePass(GraphBuilder, Is, Made);
			GraphBuilder.SetTextureAccessFinal(Is, ERHIAccess::SRVMask);
			GraphBuilder.SetTextureAccessFinal(Made, ERHIAccess::SRVMask);
			GraphBuilder.Execute();
		}
	});
}
