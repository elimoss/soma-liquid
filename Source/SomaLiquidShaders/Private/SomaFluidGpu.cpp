#include "SomaFluidGpu.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "HAL/IConsoleManager.h"
#include "GlobalShader.h"
#include "GPUProfiler.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "PipelineStateCache.h"
#include "RenderCommandFence.h"
#include "Tasks/Task.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "SomaLiquidBuffers.h"
#include "RHIResourceUtils.h"
#include "ShaderParameterStruct.h"

// The structures the chip is handed have to lie in memory as SomaFluidStep.usf reads them.
static_assert(sizeof(FSomaFluidGpuStuff) == 48);
static_assert(sizeof(FSomaFluidGpuCloud) == 64);
static_assert(sizeof(FSomaFluidGpuSurface) == 112);
static_assert(sizeof(FSomaFluidGpuShape) == 112);

/**
 * All that any pass of the step takes. Each pass is bound what its shader has of these. The step's own arrays are
 * unordered-access buffers from beginning to end, so that all passes go one after the other in one pass of the
 * render graph, with a barrier between.
 */
BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidParameters, )
	SHADER_PARAMETER(uint32, Count)
	SHADER_PARAMETER(uint32, BucketMask)
	SHADER_PARAMETER(uint32, WaysMask)
	SHADER_PARAMETER(float, Dt)
	SHADER_PARAMETER(float, Spacing)
	SHADER_PARAMETER(float, Far)
	SHADER_PARAMETER(float, Per)
	SHADER_PARAMETER(float, RestCrowd)
	SHADER_PARAMETER(float, Rubs)
	SHADER_PARAMETER(float, TopSpeed)
	SHADER_PARAMETER(FVector3f, Gravity)
	SHADER_PARAMETER(float, Lays)
	SHADER_PARAMETER(float, PressLonger)
	SHADER_PARAMETER(float, StepWas)
	SHADER_PARAMETER(float, LeftFrom)
	SHADER_PARAMETER(float, LeftTo)
	SHADER_PARAMETER(uint32, bStrands)
	SHADER_PARAMETER(float, StrandsShut)
	SHADER_PARAMETER(uint32, ScanCount)
	SHADER_PARAMETER(float, Enough)
	SHADER_PARAMETER(float, LeastDoes)
	SHADER_PARAMETER(uint32, bFirstRound)
	SHADER_PARAMETER(uint32, RoundAt)
	SHADER_PARAMETER(uint32, ArgsAt)
	SHADER_PARAMETER(uint32, PatchesAt)
	SHADER_PARAMETER(uint32, NextPatchesAt)
	SHADER_PARAMETER(float, Rests)
	SHADER_PARAMETER(uint32, NumClouds)
	SHADER_PARAMETER(uint32, NumSurfaces)
	SHADER_PARAMETER(FVector3f, ShapesLow)
	SHADER_PARAMETER(float, ShapesPer)
	SHADER_PARAMETER(FIntVector3, ShapesCells)
	SHADER_PARAMETER(uint32, bWeight)
	SHADER_PARAMETER_ARRAY(FVector4f, WaysOut, [24])
	SHADER_PARAMETER_SRV(StructuredBuffer<FSomaFluidStuffHere>, Stuffs)
	SHADER_PARAMETER_SRV(StructuredBuffer<FSomaFluidCloudHere>, Clouds)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, CloudStart)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, CloudAt)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, CloudFaces)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, CloudGoing)
	SHADER_PARAMETER_SRV(StructuredBuffer<FSomaFluidSurfaceHere>, Surfaces)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, SurfaceStart)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, SurfaceList)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, SurfaceCorners)
	SHADER_PARAMETER_SRV(StructuredBuffer<FSomaFluidShapeHere>, Shapes)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, ShapesNear)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, Planes)
	SHADER_PARAMETER(uint32, NumPulls)
	SHADER_PARAMETER(float, PullsFrom)
	SHADER_PARAMETER(float, PullsStep)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, Pulls)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, Middles)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, AtNow)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Going)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Sheared)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Carried)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, CarriedOn)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, TouchFaces)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, TouchGoing)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, TouchPart)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, WasGoing)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Evened)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LeftOver)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LeftDoes)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, WayNow)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, WayDoes)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, Near)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, NearNum)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float>, NearReach)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, NearWays)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float2>, AirWays)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, NextFrom)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, NextTo)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float2>, Crowding)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Where)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BucketCount)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BucketStart)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint2>, BucketSlot)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BucketList)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, BucketAt)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, ScanIn)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, ScanSums)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, ScanStarts)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, ScanOut)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Partial)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Rounds)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, RoundArgs)
	SHADER_PARAMETER(uint32, CrammedAt)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, AlsoFaces)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, AlsoGoing)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, WallShares)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float2>, PressHas)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, PressDrive)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, PressSet)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float>, PressLeft)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, PressWays)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float>, PressMakes)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Mended)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, HoldBack)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, PressWith)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint2>, HoldWith)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, MovedTo)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<FIntVector4>, WaysRound)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Ran)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Strands)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, StrandsNow)
	SHADER_PARAMETER(uint32, NumPushed)
	SHADER_PARAMETER(float, CoatWeighs)
	SHADER_PARAMETER(FVector3f, PushPer)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, PushParts)
	SHADER_PARAMETER(uint32, PartsAfter)
	SHADER_PARAMETER_SRV(StructuredBuffer<float>, PushMasses)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Lost)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float2>, LeansFrom)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float2>, LeansTo)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, PushSums)
END_SHADER_PARAMETER_STRUCT()

/** What the passes that shape the liquid take (SomaFluidShape.usf). */
BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidShapeParameters, )
	SHADER_PARAMETER(uint32, Count)
	SHADER_PARAMETER(float, Spacing)
	SHADER_PARAMETER(float, Far)
	SHADER_PARAMETER(float, Per)
	SHADER_PARAMETER(FVector3f, Upward)
	SHADER_PARAMETER(uint32, NumClouds)
	SHADER_PARAMETER_SRV(StructuredBuffer<FSomaFluidStuffHere>, Stuffs)
	SHADER_PARAMETER_SRV(StructuredBuffer<FSomaFluidCloudHere>, Clouds)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, CloudStart)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, CloudAt)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, AtNow)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, Going)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, CarriedOn)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, TouchFaces)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, TouchGoing)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, TouchPart)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, Near)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, NearNum)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LieFrom)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LieGoesFrom)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint2>, LieOnFrom)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LieTo)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LieGoesTo)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint2>, LieOnTo)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, DeepFrom)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, DeepTo)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, BlobAt)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, BlobWide)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, BlobSkew)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LayerOn)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LayerFaces)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LayerDeep)
END_SHADER_PARAMETER_STRUCT()

/** What the passes that make a liquid's skin take (SomaFluidSkin.usf). */
BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidSkinParameters, )
	SHADER_PARAMETER(uint32, Count)
	SHADER_PARAMETER(uint32, Which)
	SHADER_PARAMETER(float, Cell)
	SHADER_PARAMETER(float, OverCell)
	SHADER_PARAMETER(FIntVector3, BlockBase)
	SHADER_PARAMETER(uint32, TableMask)
	SHADER_PARAMETER(uint32, MostBlocks)
	SHADER_PARAMETER(uint32, MostPairs)
	SHADER_PARAMETER(uint32, MostCorners)
	SHADER_PARAMETER(uint32, MostSquares)
	SHADER_PARAMETER(uint32, bEvenLayers)
	SHADER_PARAMETER(uint32, bFaceLast)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, KindLooks)
	SHADER_PARAMETER(uint32, NumKinds)
	SHADER_PARAMETER(uint32, EachBehind)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, CutFrom)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, CutAt)
	SHADER_PARAMETER(uint32, bCut)
	SHADER_PARAMETER(float, CutFirm)
	SHADER_PARAMETER(uint32, bCold)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, BlobAt)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, BlobWide)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, BlobSkew)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LayerOn)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LayerFaces)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, LayerDeep)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, Goes)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, TableKey)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, TableCount)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, TableDone)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, TableFirst)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, TableBlock)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BlockSlot)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BlockPart)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BlockSpan)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, Tally)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, BlockArgs)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float>, Field)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float>, Over)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint2>, CornerBits)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint2>, SquareBits)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BlockCorners)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, BlockSquares)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, CornerFirst)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, SquareFirst)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, CornerCell)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<uint>, SquareEdge)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, FaceFrom)
	SHADER_PARAMETER_UAV(RWStructuredBuffer<float4>, FaceTo)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, OutPlace)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, OutWays)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, OutBehind)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, OutTint)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, OutIndex)
	SHADER_PARAMETER_UAV(RWBuffer<uint>, OutArgs)
END_SHADER_PARAMETER_STRUCT()

#define SOMA_FLUID_PASS_OF(Name, File, Takes) \
	class FSomaFluid##Name##CS final : public FGlobalShader \
	{ \
	public: \
		DECLARE_GLOBAL_SHADER(FSomaFluid##Name##CS); \
		SHADER_USE_PARAMETER_STRUCT(FSomaFluid##Name##CS, FGlobalShader); \
		using FParameters = Takes; \
		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) \
		{ \
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6); \
		} \
	}; \
	IMPLEMENT_GLOBAL_SHADER(FSomaFluid##Name##CS, "/Plugin/SomaLiquid/Private/" File, #Name "CS", SF_Compute)
#define SOMA_FLUID_PASS(Name) SOMA_FLUID_PASS_OF(Name, "SomaFluidStep.usf", FSomaFluidParameters)
#define SOMA_FLUID_SHAPE_PASS(Name) SOMA_FLUID_PASS_OF(Name, "SomaFluidShape.usf", FSomaFluidShapeParameters)
#define SOMA_FLUID_SKIN_PASS(Name) SOMA_FLUID_PASS_OF(Name, "SomaFluidSkin.usf", FSomaFluidSkinParameters)

SOMA_FLUID_PASS(BucketClear);
SOMA_FLUID_PASS(BucketCount);
SOMA_FLUID_PASS(BucketFill);
SOMA_FLUID_PASS(BucketRank);
SOMA_FLUID_PASS(ScanSum);
SOMA_FLUID_PASS(ScanTop);
SOMA_FLUID_PASS(ScanDown);
SOMA_FLUID_PASS(Near);
SOMA_FLUID_PASS(NearMost);
SOMA_FLUID_PASS(NearBoth);
SOMA_FLUID_PASS(Sum);
SOMA_FLUID_PASS(Middles);
SOMA_FLUID_PASS(AirWays);
SOMA_FLUID_PASS(SetOut);
SOMA_FLUID_PASS(Strands);
SOMA_FLUID_PASS(PressAsk);
SOMA_FLUID_PASS(Press);
SOMA_FLUID_PASS(PressGoes);
SOMA_FLUID_PASS(PressTold);
SOMA_FLUID_PASS(PressDoes);
SOMA_FLUID_PASS(HoldSet);
SOMA_FLUID_PASS(Hold);
SOMA_FLUID_PASS(HoldGoes);
SOMA_FLUID_PASS(HoldTold);
SOMA_FLUID_PASS(WaysClear);
SOMA_FLUID_PASS(WaysRound);
SOMA_FLUID_PASS(Walk);
SOMA_FLUID_PASS(WalkMeets);
SOMA_FLUID_PASS(Look);
SOMA_FLUID_PASS(Crowded);
SOMA_FLUID_PASS(Part);
SOMA_FLUID_PASS(Spread);
SOMA_FLUID_PASS(Went);
SOMA_FLUID_PASS(Leans);
SOMA_FLUID_PASS(Pushes);
SOMA_FLUID_SHAPE_PASS(LieBegins);
SOMA_FLUID_SHAPE_PASS(Lies);
SOMA_FLUID_SHAPE_PASS(DeepBegins);
SOMA_FLUID_SHAPE_PASS(DeepEvens);
SOMA_FLUID_SHAPE_PASS(Shape);
SOMA_FLUID_SKIN_PASS(SkinClear);
SOMA_FLUID_SKIN_PASS(SkinBlocks);
SOMA_FLUID_SKIN_PASS(SkinFill);
SOMA_FLUID_SKIN_PASS(SkinTell);
SOMA_FLUID_SKIN_PASS(SkinField);
SOMA_FLUID_SKIN_PASS(SkinFaces);
SOMA_FLUID_SKIN_PASS(SkinCells);
SOMA_FLUID_SKIN_PASS(SkinList);
SOMA_FLUID_SKIN_PASS(SkinCorners);
SOMA_FLUID_SKIN_PASS(SkinLooks);
SOMA_FLUID_SKIN_PASS(SkinEvens);
SOMA_FLUID_SKIN_PASS(SkinSquares);
SOMA_FLUID_SKIN_PASS(SkinArgs);

/** The step's arrays, as the pass of the render graph is told of them: by number. */
namespace ESomaFluidArray
{
	enum Type : int32
	{
		AtNow, Going, Sheared, Carried, CarriedOn, TouchFaces, TouchGoing, TouchPart, WasGoing, Evened, LeftOver, LeftDoes, WayNow, WayDoes, Near, NearNum, NearReach, NearWays, AirWays,
		NextA, NextB, Crowding, BucketCount, BucketStart, BucketSlot, BucketList, BucketAt, ScanA, ScanB, ScanC, ScanD, Partial, Rounds,
		AlsoFaces, AlsoGoing, WallShares, PressHas, PressDrive, PressSet, PressLeft, PressWays, PressMakes, Mended, HoldBack, PressWith, HoldWith, MovedTo, WaysRound, Lost, LeansA, LeansB, PushSums, Ran, Strands, StrandsNow, Middles, Num
	};
}
namespace ESomaFluidGiven
{
	enum Type : int32
	{
		Stuffs, Clouds, CloudStart, CloudAt, CloudFaces, CloudGoing, Surfaces, SurfaceStart, SurfaceList, SurfaceCorners, Shapes, ShapesNear, Planes, PushParts, PushMasses, Pulls, Num
	};
}

BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWStructuredBuffer<uint>, Arrays, [ESomaFluidArray::Num])
	SHADER_PARAMETER_RDG_BUFFER_SRV_ARRAY(StructuredBuffer<uint>, Given, [ESomaFluidGiven::Num])
	SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWBuffer<uint>, Args, [2])
END_SHADER_PARAMETER_STRUCT()

/** As SomaFluidStep.usf has it: how many particles there are to a patch, which a group of a round's first pass works on (FSomaFluidSolver::PatchOf). */
static constexpr int32 SomaFluidPatch = 128;
/** From which round on a patch may rest (FSomaFluidSolver::RestsFrom). */
static constexpr int32 SomaFluidRestsFrom = 2;
/** How many counts a group of the sums of what comes before runs over: 256 threads, four to each. */
static constexpr int32 SomaFluidScanGroup = 1024;
/** Up to so many particles each group of a round's second pass adds the rounds' sums up for itself; with more, a pass between does. */
static constexpr int32 SomaFluidSumsItself = 65536;
/** The group counts of a round's two passes, in bytes: the first's at the beginning, the second's at 16, the next round's at 32. */
static constexpr uint32 SomaFluidArgsEach = 32;

/**
 * For how many of so many bytes each a buffer is made that is to hold Num: in steps of an eighth to a fourth of that. The engine's pool hands a buffer on only to whoever wants one of just that size, in whole
 * 64 kB, and lets go of it when nobody has for 30 frames: as drops come or go in every frame, there would be up to 30 sizes of each of these at once, some 250 MB for 15,000 drops, and new ones made all the time.
 */
static uint32 SomaFluidRoomFor(uint32 Each, int32 Num)
{
	const uint64 Bytes = uint64(Each) * uint64(FMath::Max(Num, 1)), Step = FMath::RoundUpToPowerOfTwo64(Bytes) / 8;
	return uint32((Step > 65536 ? FMath::DivideAndRoundUp(Bytes, Step) * Step : Bytes) / Each);
}

/** How many rounds of its sets of equations there is room for in a step: those of the pressure, of the evening out of speeds, and of the pressure again, each and one too many. */
static int32 SomaFluidRoundsAStep(const FSomaFluidGpuFrame& Frame, int32& OutMost, int32& OutMostPress)
{
	OutMost = FMath::Clamp(Frame.MostRounds, 1, 400);
	OutMostPress = FMath::Clamp(Frame.MostPressRounds, 1, 400);
	return OutMost + 1 + 2 * (OutMostPress + 1);
}

/**
 * What is asked of the chip for one thing, one pass after another, written down before it is asked: so that what is wanted for several (two liquids' steps, two skins) can be asked side by side. A
 * pass takes the chip as long as its longest single thread, and hardly longer for the threads of another beside it (8,000 threads of 40 reads one after another: 10 microseconds; twice as many,
 * 11.6; an M2 Max), as long as neither waits for the other.
 */
class FSomaFluidTape
{
public:
	/** One pass of so many groups. */
	template <typename ShaderType>
	void Dispatch(const TShaderMapRef<ShaderType>& Shader, const typename ShaderType::FParameters& With, int32 Groups)
	{
		Add([Shader, With, Groups](FRHIComputeCommandList& Cmd) { FComputeShaderUtils::Dispatch(Cmd, Shader, With, FIntVector(Groups, 1, 1)); });
	}
	/** One of as many as the chip itself has written down. */
	template <typename ShaderType>
	void DispatchIndirect(const TShaderMapRef<ShaderType>& Shader, const typename ShaderType::FParameters& With, FRHIBuffer* Args, uint32 At)
	{
		Add([Shader, With, Args, At](FRHIComputeCommandList& Cmd) { FComputeShaderUtils::DispatchIndirect(Cmd, Shader, With, Args, At); });
	}
	/** What comes after the last pass waits for this of it. */
	void Transition(TConstArrayView<FRHITransitionInfo> After)
	{
		if (Passes.Num() == 0 || Passes.Last().Place != Place)
		{
			Add(nullptr);
		}
		Passes.Last().Waits.Emplace(After);
	}
	void Transition(const FRHITransitionInfo& After) { Transition(MakeArrayView(&After, 1)); }
	/** What follows is of such a part of the work, one beyond the last: no other's part beyond it is begun before all of this part are through. */
	void Meets(int32 At)
	{
		check(At >= Place);
		Place = At;
	}

	/** Asks it all of the chip: each one's passes in their order, and at any time those of all that are in the same part side by side. */
	static void Plays(FRHIComputeCommandList& Cmd, TConstArrayView<FSomaFluidTape> Tapes)
	{
		TArray<int32, TInlineAllocator<8>> At;
		At.SetNumZeroed(Tapes.Num());
		TArray<const FPass*, TInlineAllocator<8>> Here;
		TArray<FRHITransitionInfo, TInlineAllocator<64>> After;
		for (;;)
		{
			int32 Least = MAX_int32;
			for (int32 n = 0; n < Tapes.Num(); ++n)
			{
				Least = At[n] < Tapes[n].Passes.Num() ? FMath::Min(Least, Tapes[n].Passes[At[n]].Place) : Least;
			}
			if (Least == MAX_int32)
			{
				return;
			}
			Here.Reset();
			int32 MostWaits = 0;
			for (int32 n = 0; n < Tapes.Num(); ++n)
			{
				if (At[n] < Tapes[n].Passes.Num() && Tapes[n].Passes[At[n]].Place == Least)
				{
					const FPass& Pass = Tapes[n].Passes[At[n]++];
					if (Pass.Does)
					{
						Pass.Does(Cmd);
					}
					Here.Add(&Pass);
					MostWaits = FMath::Max(MostWaits, Pass.Waits.Num());
				}
			}
			for (int32 k = 0; k < MostWaits; ++k)
			{
				After.Reset();
				for (const FPass* Pass : Here)
				{
					if (k < Pass->Waits.Num())
					{
						After.Append(Pass->Waits[k]);
					}
				}
				Cmd.Transition(After);
			}
		}
	}

private:
	struct FPass
	{
		TFunction<void(FRHIComputeCommandList&)> Does;
		TArray<TArray<FRHITransitionInfo, TInlineAllocator<8>>, TInlineAllocator<1>> Waits;
		int32 Place = 0;
	};
	void Add(TFunction<void(FRHIComputeCommandList&)>&& Does)
	{
		FPass& Pass = Passes.AddDefaulted_GetRef();
		Pass.Does = MoveTemp(Does);
		Pass.Place = Place;
	}
	TArray<FPass> Passes;
	int32 Place = 0;
};

/** One dispatch, and a barrier on what it wrote: what comes after it reads that. */
template <typename ShaderType>
static void SomaFluidGo(FSomaFluidTape& Cmd, FGlobalShaderMap* Map, const typename ShaderType::FParameters& With, int32 Groups, std::initializer_list<FRHIUnorderedAccessView*> Wrote)
{
	// (none at all would be made one by the chip's driver)
	if (Groups <= 0)
	{
		return;
	}
	const TShaderMapRef<ShaderType> Shader(Map);
	Cmd.Dispatch(Shader, With, Groups);
	TArray<FRHITransitionInfo, TInlineAllocator<8>> Barriers;
	for (FRHIUnorderedAccessView* Each : Wrote)
	{
		Barriers.Emplace(Each, ERHIAccess::UAVCompute, ERHIAccess::UAVCompute);
	}
	Cmd.Transition(Barriers);
}

/** What comes before each of Num numbers, summed: In to Out. Room: four buffers of at least as many numbers as there are thousands (a scan group each) of these, and no fewer than one group. */
static void SomaFluidScan(FSomaFluidTape& Cmd, FGlobalShaderMap* Map, FRHIUnorderedAccessView* In, FRHIUnorderedAccessView* Out, int32 Num, FRHIUnorderedAccessView* const Room[4])
{
	FSomaFluidParameters With;
	FMemory::Memzero(With);
	const int32 Blocks = FMath::DivideAndRoundUp(Num, SomaFluidScanGroup), Tops = FMath::DivideAndRoundUp(Blocks, SomaFluidScanGroup);
	check(Tops <= SomaFluidScanGroup);
	const auto Sum = [&](FRHIUnorderedAccessView* From, FRHIUnorderedAccessView* To, int32 Count)
	{
		With.ScanCount = uint32(Count);
		With.ScanIn = From;
		With.ScanSums = To;
		SomaFluidGo<FSomaFluidScanSumCS>(Cmd, Map, With, FMath::DivideAndRoundUp(Count, SomaFluidScanGroup), { To });
	};
	const auto Top = [&](FRHIUnorderedAccessView* From, FRHIUnorderedAccessView* To, int32 Count)
	{
		With.ScanCount = uint32(Count);
		With.ScanIn = From;
		With.ScanOut = To;
		SomaFluidGo<FSomaFluidScanTopCS>(Cmd, Map, With, 1, { To });
	};
	const auto Down = [&](FRHIUnorderedAccessView* From, FRHIUnorderedAccessView* Starts, FRHIUnorderedAccessView* To, int32 Count)
	{
		With.ScanCount = uint32(Count);
		With.ScanIn = From;
		With.ScanStarts = Starts;
		With.ScanOut = To;
		SomaFluidGo<FSomaFluidScanDownCS>(Cmd, Map, With, FMath::DivideAndRoundUp(Count, SomaFluidScanGroup), { To });
	};
	if (Blocks <= 1)
	{
		Top(In, Out, Num);
		return;
	}
	Sum(In, Room[0], Num);
	if (Tops <= 1)
	{
		Top(Room[0], Room[1], Blocks);
	}
	else
	{
		Sum(Room[0], Room[2], Blocks);
		Top(Room[2], Room[3], Tops);
		Down(Room[0], Room[3], Room[1], Blocks);
	}
	Down(In, Room[1], Out, Num);
}

/** A few bytes copied from one buffer to another. */
BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidBreakParameters, )
	RDG_BUFFER_ACCESS(From, ERHIAccess::CopySrc)
	RDG_BUFFER_ACCESS(To, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()


/** Writes down the passes of the frame's steps one after the other. */
class FSomaFluidRun
{
public:
	FSomaFluidRun(FSomaFluidTape& InCmd, const FSomaFluidPassParameters& InPass, const FSomaFluidParameters& InBy)
		: Cmd(InCmd), Pass(InPass), By(InBy), Map(GetGlobalShaderMap(GMaxRHIFeatureLevel))
	{
	}

	// Which of a step's parts are carried out (below 0: all of them), so that the engine's profiler can tell what each takes.
	int32 Only = INDEX_NONE;
	static constexpr int32 NumParts = 16;
	static const TCHAR* PartName(int32 Which)
	{
		static const TCHAR* const Names[NumParts] = { TEXT("bucket"), TEXT("near"), TEXT("set out"), TEXT("press by weight"), TEXT("hold set"), TEXT("hold"), TEXT("press evened"), TEXT("walk"),
			TEXT("look"), TEXT("bucket again"), TEXT("near again"), TEXT("crowded"), TEXT("part"), TEXT("spread"), TEXT("went"), TEXT("pushes") };
		return Names[Which];
	}
	bool Skips() const { return Only >= 0 && Part != Only; }
	// What of the pressure's equations may be left over (FSomaFluidSolver::PressEnough), the share of it with which a patch may rest (LetsRest), and
	// how little may come of a round's way for its length before they go on in steady steps (LeastDoes).
	float PressEnough = 0.f, LetsRest = 0.f, LeastDoes = 0.f;
	// How many steps the frame has: what lies on a solid is taken along by it a step at a time (FSomaFluidSolver::Substep).
	int32 OfSteps = 1;
	// Whether any pull draws what it holds toward the middle of that (FSomaFluidPull::bToItsMiddle).
	bool bMiddles = false;

	FRHIUnorderedAccessView* Array(int32 Which) const { return Pass.Arrays[Which]->GetRHI(); }

	/** One dispatch, and a barrier on what it wrote: what comes after it reads that. */
	template <typename ShaderType>
	void Go(const FSomaFluidParameters& With, int32 Groups, std::initializer_list<int32> Wrote)
	{
		if (Groups <= 0 || Skips())
		{
			return;
		}
		const TShaderMapRef<ShaderType> Shader(Map);
		Cmd.Dispatch(Shader, With, Groups);
		TArray<FRHITransitionInfo, TInlineAllocator<8>> Barriers;
		for (const int32 Which : Wrote)
		{
			Barriers.Emplace(Array(Which), ERHIAccess::UAVCompute, ERHIAccess::UAVCompute);
		}
		Cmd.Transition(Barriers);
	}

	int32 Particles(int32 GroupSize = 64) const { return FMath::DivideAndRoundUp(int32(By.Count), GroupSize); }

	/** One dispatch of as many groups as the chip itself has written down, and barriers after it (none: what comes next needs nothing of it). */
	template <typename ShaderType>
	void GoAsTold(const FSomaFluidParameters& With, FRHIBuffer* Args, uint32 At, TConstArrayView<FRHITransitionInfo> After)
	{
		const TShaderMapRef<ShaderType> Shader(Map);
		Cmd.DispatchIndirect(Shader, With, Args, At);
		Cmd.Transition(After);
	}

	/**
	 * A set of equations solved by conjugate gradients: a pass that says what they make of what is left (Made), one that
	 * goes on by it (Gone; Told, where the sums over all particles are added up by a pass between). Every round there may be
	 * is asked for, from First on among all of the frame's; one that comes after enough has been mended works on nothing.
	 */
	template <typename MakesType, typename GoesType, typename ToldType>
	void Evens(FSomaFluidParameters With, int32 First, int32 MostRounds, std::initializer_list<int32> Made, std::initializer_list<int32> Gone)
	{
		using namespace ESomaFluidArray;
		if (Skips())
		{
			return;
		}
		FRHIUnorderedAccessView* const ArgsView[2] = { Pass.Args[0]->GetRHI(), Pass.Args[1]->GetRHI() };
		FRHIBuffer* const Args[2] = { ArgsView[0]->GetBuffer(), ArgsView[1]->GetBuffer() };
		const auto Again = [this](int32 Which) { return FRHITransitionInfo(Array(Which), ERHIAccess::UAVCompute, ERHIAccess::UAVCompute); };
		const auto ToRead = [&Args](int32 Which) { return FRHITransitionInfo(Args[Which], ERHIAccess::UAVCompute, ERHIAccess::IndirectArgs); };
		const auto ToWrite = [&Args](int32 Which) { return FRHITransitionInfo(Args[Which], ERHIAccess::IndirectArgs, ERHIAccess::UAVCompute); };
		const bool bSumsItself = int32(By.Count) <= SomaFluidSumsItself;
		const uint32 Patches = uint32(Particles(SomaFluidPatch));
		// (what is left to mend is a speed squared in the one set of equations, and in the other as it is)
		const float LetRest = With.Rests;
		TArray<FRHITransitionInfo, TInlineAllocator<12>> AfterMade, AfterGone[2];
		for (const int32 Which : Made)
		{
			AfterMade.Add(Again(Which));
		}
		AfterMade.Add(Again(Partial));
		for (int32 Mine = 0; Mine < 2; ++Mine)
		{
			for (const int32 Which : Gone)
			{
				AfterGone[Mine].Add(Again(Which));
			}
			AfterGone[Mine].Add(Again(Partial));
			if (bSumsItself)
			{
				AfterGone[Mine].Add(Again(Rounds));
			}
			AfterGone[Mine].Add(ToRead(Mine ^ 1));
			AfterGone[Mine].Add(ToWrite(Mine));
		}
		Cmd.Transition(ToRead(0));
		for (int32 r = 0; r < MostRounds; ++r)
		{
			// (a round reads its group counts from one of the two buffers and writes the next one's into the other)
			const int32 Mine = r & 1, Other = Mine ^ 1;
			const uint32 At = uint32(First + r);
			With.bFirstRound = r == 0 ? 1 : 0;
			With.RoundAt = At;
			With.ArgsAt = (At + 1) * SomaFluidArgsEach / 4;
			With.PatchesAt = Mine * Patches;
			With.NextPatchesAt = Other * Patches;
			With.Rests = r >= SomaFluidRestsFrom ? LetRest : -1.f;
			With.RoundArgs = ArgsView[Other];
			GoAsTold<MakesType>(With, Args[Mine], At * SomaFluidArgsEach, AfterMade);
			if (bSumsItself)
			{
				GoAsTold<GoesType>(With, Args[Mine], At * SomaFluidArgsEach + 16, AfterGone[Mine]);
			}
			else
			{
				// (the pass that adds the sums up is one group whatever the round before said: it then finds nothing new and tells nothing)
				const TShaderMapRef<FSomaFluidSumCS> Sum(Map);
				Cmd.Dispatch(Sum, With, 1);
				const FRHITransitionInfo AfterSum[] = { Again(Rounds), Again(Partial) };
				Cmd.Transition(AfterSum);
				GoAsTold<ToldType>(With, Args[Mine], At * SomaFluidArgsEach + 16, AfterGone[Mine]);
			}
		}
		Cmd.Transition(ToWrite(MostRounds & 1));
	}

	/** What comes before each of Num numbers, summed: In to Out. */
	void Scan(int32 In, int32 Out, int32 Num)
	{
		using namespace ESomaFluidArray;
		if (Skips())
		{
			return;
		}
		FRHIUnorderedAccessView* const Room[4] = { Array(ScanA), Array(ScanB), Array(ScanC), Array(ScanD) };
		SomaFluidScan(Cmd, Map, Array(In), Array(Out), Num, Room);
	}

	/** The particles sorted into the buckets of the grid, by where each is in Where. */
	void Bucket(int32 Where)
	{
		using namespace ESomaFluidArray;
		FSomaFluidParameters With = By;
		With.Where = Array(Where);
		const int32 Buckets = int32(By.BucketMask) + 1;
		Go<FSomaFluidBucketClearCS>(With, FMath::DivideAndRoundUp(Buckets, 256), { BucketCount });
		ArgsWritten();
		Go<FSomaFluidBucketCountCS>(With, Particles(), { BucketCount, BucketSlot });
		Scan(BucketCount, BucketStart, Buckets);
		Go<FSomaFluidBucketFillCS>(With, Particles(), { BucketList });
		Go<FSomaFluidBucketRankCS>(With, Particles(), { BucketAt });
	}

	/** Which lie near each, by where each is in Where, the buckets sorted so. */
	void FindNear(int32 Where)
	{
		using namespace ESomaFluidArray;
		FSomaFluidParameters With = By;
		With.Where = Array(Where);
		if (Skips())
		{
			return;
		}
		Go<FSomaFluidNearCS>(With, Particles(), { Near, NearNum, NearReach, NearWays, BucketSlot });
		// (where any has more round it than is kept, and only then: a group for each of those, and then all once more)
		FRHIBuffer* const Args = Pass.Args[0]->GetRHI()->GetBuffer();
		const uint32 At = By.CrammedAt * 4;
		const auto Again = [this](int32 Which) { return FRHITransitionInfo(Array(Which), ERHIAccess::UAVCompute, ERHIAccess::UAVCompute); };
		const FRHITransitionInfo AfterMost[] = { Again(Near), Again(NearNum), Again(NearReach), Again(NearWays) }, AfterBoth[] = { Again(Near), Again(NearNum) };
		Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::UAVCompute, ERHIAccess::IndirectArgs));
		GoAsTold<FSomaFluidNearMostCS>(With, Args, At, AfterMost);
		GoAsTold<FSomaFluidNearBothCS>(With, Args, At + 16, AfterBoth);
		Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::IndirectArgs, ERHIAccess::UAVCompute));
	}

	/** Each goes its way: those with nothing on it first, and then a group of threads to each that may meet others. */
	void Walks()
	{
		using namespace ESomaFluidArray;
		FSomaFluidParameters With = By;
		With.NextTo = Array(NextA);
		if (Skips())
		{
			return;
		}
		Go<FSomaFluidWaysClearCS>(By, FMath::DivideAndRoundUp(int32(By.WaysMask) + 1, 64), { WaysRound });
		ArgsWritten();
		Go<FSomaFluidWaysRoundCS>(By, Particles(), { WaysRound });
		Go<FSomaFluidWalkCS>(With, Particles(), { NextA, MovedTo, TouchFaces, TouchGoing, TouchPart, BucketSlot });
		FRHIBuffer* const Args = Pass.Args[0]->GetRHI()->GetBuffer();
		const auto Again = [this](int32 Which) { return FRHITransitionInfo(Array(Which), ERHIAccess::UAVCompute, ERHIAccess::UAVCompute); };
		const FRHITransitionInfo After[] = { Again(NextA), Again(MovedTo), Again(TouchFaces), Again(TouchGoing), Again(TouchPart) };
		Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::UAVCompute, ERHIAccess::IndirectArgs));
		GoAsTold<FSomaFluidWalkMeetsCS>(With, Args, By.CrammedAt * 4 + 32, After);
		Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::IndirectArgs, ERHIAccess::UAVCompute));
	}

	/** What a pass has written of how many groups others work on is read by the next. */
	void ArgsWritten()
	{
		if (!Skips())
		{
			FRHIUnorderedAccessView* const View = Pass.Args[0]->GetRHI();
			Cmd.Transition(FRHITransitionInfo(View, ERHIAccess::UAVCompute, ERHIAccess::UAVCompute));
		}
	}

	/** A step's part begins. */
	void Comes(int32 Step, int32 To)
	{
		Part = To;
		Cmd.Meets(Step * NumParts + To);
	}

	/** One step: FSomaFluidSolver::Substep. */
	void Step(int32 Which, int32 MostRounds, int32 MostPress)
	{
		using namespace ESomaFluidArray;
		By.PullsStep = float(Which);
		// (what lies in the way of each on its way is found by where the others are at the step's beginning)
		By.LeftFrom = 1.f - float(Which) / float(OfSteps);
		By.LeftTo = 1.f - float(Which + 1) / float(OfSteps);
		// (the steps of a frame are all as long; the one before them may not have been)
		By.StepWas = Which > 0 ? By.Dt : By.StepWas;
		Comes(Which, 0);
		Bucket(AtNow);
		Comes(Which, 1);
		if (Which == 0)
		{
			FindNear(AtNow);
		}
		Comes(Which, 2);
		FSomaFluidParameters Sets = By;
		// (the steps of a frame are all as long; the one before them may not have been)
		Sets.PressLonger = Which == 0 ? By.PressLonger : 1.f;
		if (bMiddles)
		{
			Go<FSomaFluidMiddlesCS>(By, Particles(), { Middles });
		}
		Go<FSomaFluidAirWaysCS>(By, Particles(), { AirWays });
		Go<FSomaFluidSetOutCS>(Sets, Particles(), { WallShares, WasGoing, Evened, PressSet, PressHas, PressDrive, PressWith, StrandsNow });
		if (By.bStrands != 0)
		{
			Go<FSomaFluidStrandsCS>(By, Particles(), { StrandsNow, Strands });
		}
		const int32 First = Which * (2 * (MostPress + 1) + MostRounds + 1);
		const auto Presses = [this, MostPress](int32 From, bool bWeight)
		{
			FSomaFluidParameters With = By;
			With.bWeight = bWeight ? 1 : 0;
			// (until what flows out of each and into it is even to so much of what a step's fall would carry through the side of it that faces a solid)
			With.Enough = PressEnough;
			With.Rests = LetsRest * PressEnough;
			With.LeastDoes = LeastDoes;
			Go<FSomaFluidPressAskCS>(With, Particles(), { PressLeft, PressWays, Sheared });
			Evens<FSomaFluidPressCS, FSomaFluidPressGoesCS, FSomaFluidPressToldCS>(With, From, MostPress, { PressMakes }, { PressWays, PressHas, PressLeft });
			Go<FSomaFluidPressDoesCS>(With, Particles(), { PressDrive, Evened, WasGoing });
		};
		Comes(Which, 3);
		Presses(First, true);
		Comes(Which, 4);
		Go<FSomaFluidHoldSetCS>(By, Particles(), { WayNow, WayDoes, HoldWith, LeftOver, Mended, HoldBack });
		Comes(Which, 5);
		Evens<FSomaFluidHoldCS, FSomaFluidHoldGoesCS, FSomaFluidHoldToldCS>(By, First + MostPress + 1, MostRounds, { LeftDoes }, { WayNow, WayDoes, Evened, LeftOver, Mended });
		Comes(Which, 6);
		Presses(First + MostPress + 1 + MostRounds + 1, false);
		Comes(Which, 7);
		Walks();
		FSomaFluidParameters Moves = By;
		Moves.NextTo = Array(NextA);
		Moves.NextFrom = Array(NextA);
		Comes(Which, 8);
		Go<FSomaFluidLookCS>(Moves, Particles(), { AlsoFaces, AlsoGoing });
		Comes(Which, 9);
		Bucket(NextA);
		Comes(Which, 10);
		FindNear(NextA);
		Comes(Which, 11);
		Go<FSomaFluidCrowdedCS>(Moves, Particles(), { Crowding });
		Comes(Which, 12);
		Moves.NextTo = Array(NextB);
		Go<FSomaFluidPartCS>(Moves, Particles(), { NextB, TouchFaces, AlsoFaces });
		Comes(Which, 13);
		Moves.NextFrom = Array(NextB);
		Moves.NextTo = Array(NextA);
		Go<FSomaFluidSpreadCS>(Moves, Particles(), { NextA, TouchFaces, AlsoFaces, MovedTo });
		Comes(Which, 14);
		Moves.NextFrom = Array(NextA);
		Go<FSomaFluidWentCS>(Moves, Particles(), { Going, Carried, AtNow, Ran, Strands, Lost });
		if (By.NumPushed != 0)
		{
			// (an even number of rounds: what they come to is in the first of the two again. FSomaFluidSolver::LeanRounds)
			Comes(Which, 15);
			for (int32 Round = 0; Round < 4; ++Round)
			{
				const bool bBack = (Round & 1) != 0;
				Moves.LeansFrom = Array(bBack ? LeansB : LeansA);
				Moves.LeansTo = Array(bBack ? LeansA : LeansB);
				Go<FSomaFluidLeansCS>(Moves, Particles(), { bBack ? LeansA : LeansB });
			}
			Moves.LeansFrom = Array(LeansA);
			Go<FSomaFluidPushesCS>(Moves, Particles(), { PushSums });
		}
	}

private:
	FSomaFluidTape& Cmd;
	const FSomaFluidPassParameters& Pass;
	FSomaFluidParameters By;
	FGlobalShaderMap* Map;
	int32 Part = 0;
};

// ---- Shaping, and the skin

/** The arrays of the shaping, as its pass of the render graph is told of them. */
namespace ESomaFluidShaped
{
	enum Type : int32
	{
		LieA, LieGoesA, LieOnA, LieB, LieGoesB, LieOnB, DeepA, DeepB, BlobAt, BlobWide, BlobSkew, LayerOn, LayerFaces, LayerDeep, Num
	};
}

BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidShapePassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWStructuredBuffer<uint>, Arrays, [ESomaFluidArray::Num])
	SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWStructuredBuffer<uint>, Shaped, [ESomaFluidShaped::Num])
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Stuffs)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Clouds)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CloudStart)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CloudAt)
END_SHADER_PARAMETER_STRUCT()

/** What a skin is worked out in, and what of it is drawn. */
namespace ESomaFluidSkinned
{
	enum Type : int32
	{
		TableKey, TableCount, TableDone, TableFirst, TableBlock, BlockSlot, BlockPart, Tally, Field, Over, CornerBits, SquareBits, BlockCorners, BlockSquares, CornerFirst, SquareFirst,
		RoomA, RoomB, RoomC, RoomD, FaceA, FaceB, BlockSpan, CornerCell, SquareEdge, Num
	};
}

BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidSkinPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, KindLooks)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, CutFrom)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, CutAt)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Goes)
	SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWStructuredBuffer<uint>, Shaped, [6])
	SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWStructuredBuffer<uint>, Arrays, [ESomaFluidSkinned::Num])
	SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWBuffer<uint>, Outs, [6])
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, BlockArgs)
END_SHADER_PARAMETER_STRUCT()

FSomaFluidGpuSkin::FSomaFluidGpuSkin(uint32 InBlocks, uint32 InPairs, uint32 InCorners, uint32 InSquares, bool bInOfEvery, bool bInVeined, bool bInCut)
	: MostBlocks(InBlocks), MostPairs(InPairs), MostCorners(InCorners), MostSquares(InSquares), bOfEvery(bInOfEvery), bVeined(bInVeined), bCut(bInCut)
	, EachBehind(2u + (bInOfEvery ? MostLooks : 0u) + (bInVeined ? 2u : 0u) + (bInCut ? 4u : 0u))
{
}

FSomaFluidGpuSkin::~FSomaFluidGpuSkin()
{
	// (the buffers are the drawing thread's to let go of)
	if (Place.IsValid() && !IsInRenderingThread())
	{
		ENQUEUE_RENDER_COMMAND(SomaFluidSkinGone)([A = MoveTemp(Place), B = MoveTemp(Ways), C = MoveTemp(Behind), D = MoveTemp(Index), E = MoveTemp(Args), F = MoveTemp(Tint)](FRHICommandListImmediate&) {});
	}
}

void FSomaFluidGpuSkin::Make_RenderThread()
{
	if (Place.IsValid())
	{
		return;
	}
	const auto Words = [](uint32 Count) { return FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), FMath::Max(Count, 4u)); };
	FRDGBufferDesc Turns = Words(6 * MostSquares);
	Turns.Usage = (Turns.Usage & ~EBufferUsageFlags::VertexBuffer) | EBufferUsageFlags::IndexBuffer;
	Place = AllocatePooledBuffer(Words(3 * MostCorners), TEXT("SomaFluidSkin.Place"));
	Ways = AllocatePooledBuffer(Words(2 * MostCorners), TEXT("SomaFluidSkin.Ways"));
	Behind = AllocatePooledBuffer(Words(EachBehind * MostCorners), TEXT("SomaFluidSkin.Behind"));
	Tint = AllocatePooledBuffer(Words(2 * MostCorners), TEXT("SomaFluidSkin.Tint"));
	Index = AllocatePooledBuffer(Turns, TEXT("SomaFluidSkin.Index"));
	Args = AllocatePooledBuffer(FRDGBufferDesc::CreateIndirectDesc(4, 5), TEXT("SomaFluidSkin.Args"));
}

void FSomaFluidGpuSkin::MakeEmpty_RenderThread(FRHICommandListImmediate& RHICmdList)
{
	Make_RenderThread();
	FRDGBuilder GraphBuilder(RHICmdList);
	FRDGExternalAccessQueue Read;
	for (const TRefCountPtr<FRDGPooledBuffer>* const Each : { &Place, &Ways, &Behind, &Tint, &Index, &Args })
	{
		const FRDGBufferRef Is = GraphBuilder.RegisterExternalBuffer(*Each);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Is, PF_R32_UINT), 0u);
		Read.Add(Is, Each == &Args ? ERHIAccess::IndirectArgs : ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask);
	}
	Read.Submit(GraphBuilder);
	GraphBuilder.Execute();
	bWritten = true;
}

/** Shapes the liquid as the steps have left it. */
static void SomaFluidShapes(FSomaFluidTape& Cmd, const FSomaFluidShapePassParameters& Pass, FSomaFluidShapeParameters By)
{
	using namespace ESomaFluidShaped;
	FGlobalShaderMap* const Map = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	const auto View = [&Pass](int32 Which) { return Pass.Shaped[Which]->GetRHI(); };
	const auto Own = [&Pass](int32 Which) { return Pass.Arrays[Which]->GetRHI(); };
	By.Stuffs = Pass.Stuffs->GetRHI();
	By.Clouds = Pass.Clouds->GetRHI();
	By.CloudStart = Pass.CloudStart->GetRHI();
	By.CloudAt = Pass.CloudAt->GetRHI();
	By.AtNow = Own(ESomaFluidArray::AtNow);
	By.Going = Own(ESomaFluidArray::Going);
	By.CarriedOn = Own(ESomaFluidArray::CarriedOn);
	By.TouchFaces = Own(ESomaFluidArray::TouchFaces);
	By.TouchGoing = Own(ESomaFluidArray::TouchGoing);
	By.TouchPart = Own(ESomaFluidArray::TouchPart);
	By.Near = Own(ESomaFluidArray::Near);
	By.NearNum = Own(ESomaFluidArray::NearNum);
	By.BlobAt = View(BlobAt);
	By.BlobWide = View(BlobWide);
	By.BlobSkew = View(BlobSkew);
	By.LayerOn = View(LayerOn);
	By.LayerFaces = View(LayerFaces);
	By.LayerDeep = View(LayerDeep);
	const int32 Groups = FMath::DivideAndRoundUp(int32(By.Count), 64);
	const auto Lie = [&](bool bToA)
	{
		By.LieFrom = View(bToA ? LieB : LieA);
		By.LieGoesFrom = View(bToA ? LieGoesB : LieGoesA);
		By.LieOnFrom = View(bToA ? LieOnB : LieOnA);
		By.LieTo = View(bToA ? LieA : LieB);
		By.LieGoesTo = View(bToA ? LieGoesA : LieGoesB);
		By.LieOnTo = View(bToA ? LieOnA : LieOnB);
	};
	Lie(true);
	SomaFluidGo<FSomaFluidLieBeginsCS>(Cmd, Map, By, Groups, { By.LieTo, By.LieGoesTo, By.LieOnTo });
	for (uint32 Round = 0; Round < 6; ++Round)
	{
		Lie((Round & 1) != 0);
		SomaFluidGo<FSomaFluidLiesCS>(Cmd, Map, By, Groups, { By.LieTo, By.LieGoesTo, By.LieOnTo });
	}
	// (six rounds: what they came to is in the first of the two again)
	Lie(false);
	By.DeepTo = View(DeepA);
	SomaFluidGo<FSomaFluidDeepBeginsCS>(Cmd, Map, By, Groups, { By.DeepTo });
	for (uint32 Round = 0; Round < 4; ++Round)
	{
		By.DeepFrom = View((Round & 1) != 0 ? DeepB : DeepA);
		By.DeepTo = View((Round & 1) != 0 ? DeepA : DeepB);
		SomaFluidGo<FSomaFluidDeepEvensCS>(Cmd, Map, By, Groups, { By.DeepTo });
	}
	By.DeepFrom = View(DeepA);
	SomaFluidGo<FSomaFluidShapeCS>(Cmd, Map, By, Groups, { By.BlobAt, By.BlobWide, By.BlobSkew, By.LayerOn, By.LayerFaces, By.LayerDeep });
}

/** What a skin is made in, for timing one of them by itself. */
static const TCHAR* const SomaFluidSkinParts[] = { TEXT("skin blocks"), TEXT("skin field"), TEXT("skin cells"), TEXT("skin corners"), TEXT("skin looks"), TEXT("skin evens"), TEXT("skin squares") };

/** Makes one liquid's skin of what its particles are drawn as (Only: only that part of it, INDEX_NONE: all). */
static void SomaFluidSkins(FSomaFluidTape& Cmd, const FSomaFluidSkinPassParameters& Pass, FSomaFluidSkinParameters By, int32 Only)
{
	using namespace ESomaFluidSkinned;
	const auto Does = [Only, &Cmd](int32 Part)
	{
		Cmd.Meets(Part);
		return Only == INDEX_NONE || Only == Part;
	};
	FGlobalShaderMap* const Map = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	const auto View = [&Pass](int32 Which) { return Pass.Arrays[Which]->GetRHI(); };
	By.BlobAt = Pass.Shaped[0]->GetRHI();
	By.BlobWide = Pass.Shaped[1]->GetRHI();
	By.BlobSkew = Pass.Shaped[2]->GetRHI();
	By.LayerOn = Pass.Shaped[3]->GetRHI();
	By.LayerFaces = Pass.Shaped[4]->GetRHI();
	By.LayerDeep = Pass.Shaped[5]->GetRHI();
	By.TableKey = View(TableKey);
	By.TableCount = View(TableCount);
	By.TableDone = View(TableDone);
	By.TableFirst = View(TableFirst);
	By.TableBlock = View(TableBlock);
	By.BlockSlot = View(BlockSlot);
	By.BlockPart = View(BlockPart);
	By.BlockSpan = View(BlockSpan);
	By.Tally = View(Tally);
	By.BlockArgs = Pass.BlockArgs->GetRHI();
	By.Field = View(Field);
	By.Over = View(Over);
	By.CornerBits = View(CornerBits);
	By.SquareBits = View(SquareBits);
	By.BlockCorners = View(BlockCorners);
	By.BlockSquares = View(BlockSquares);
	By.CornerFirst = View(CornerFirst);
	By.SquareFirst = View(SquareFirst);
	By.CornerCell = View(CornerCell);
	By.SquareEdge = View(SquareEdge);
	By.KindLooks = Pass.KindLooks->GetRHI();
	By.CutFrom = Pass.CutFrom->GetRHI();
	By.CutAt = Pass.CutAt->GetRHI();
	By.Goes = Pass.Goes->GetRHI();
	By.OutPlace = Pass.Outs[0]->GetRHI();
	By.OutWays = Pass.Outs[1]->GetRHI();
	By.OutBehind = Pass.Outs[2]->GetRHI();
	By.OutIndex = Pass.Outs[3]->GetRHI();
	By.OutArgs = Pass.Outs[4]->GetRHI();
	By.OutTint = Pass.Outs[5]->GetRHI();
	FRHIUnorderedAccessView* const Room[4] = { View(RoomA), View(RoomB), View(RoomC), View(RoomD) };
	const int32 Particles = FMath::DivideAndRoundUp(int32(By.Count), 64), Table = int32(By.TableMask) + 1;
	if (Does(0))
	{
		SomaFluidGo<FSomaFluidSkinClearCS>(Cmd, Map, By, FMath::DivideAndRoundUp(FMath::Max(Table, int32(By.MostBlocks)), 256), { By.TableKey, By.TableCount, By.TableDone, By.BlockCorners, By.BlockSquares, By.Tally });
		SomaFluidGo<FSomaFluidSkinBlocksCS>(Cmd, Map, By, Particles, { By.TableKey, By.TableCount, By.TableBlock, By.BlockSlot, By.Tally });
		SomaFluidScan(Cmd, Map, By.TableCount, By.TableFirst, Table, Room);
		SomaFluidGo<FSomaFluidSkinFillCS>(Cmd, Map, By, Particles, { By.TableDone, By.BlockPart, By.BlockSpan, By.Tally });
		SomaFluidGo<FSomaFluidSkinTellCS>(Cmd, Map, By, 1, { By.BlockArgs, By.Tally });
		if (Only == 0)
		{
			return;
		}
	}
	FRHIBuffer* const Args = By.BlockArgs->GetBuffer();
	Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::UAVCompute, ERHIAccess::IndirectArgs));
	const auto Blocks = [&](const auto& Shader, uint32 At, std::initializer_list<FRHIUnorderedAccessView*> Wrote)
	{
		Cmd.DispatchIndirect(Shader, By, Args, At);
		TArray<FRHITransitionInfo, TInlineAllocator<8>> Barriers;
		for (FRHIUnorderedAccessView* Each : Wrote)
		{
			Barriers.Emplace(Each, ERHIAccess::UAVCompute, ERHIAccess::UAVCompute);
		}
		Cmd.Transition(Barriers);
	};
	if (Does(1))
	{
		Blocks(TShaderMapRef<FSomaFluidSkinFieldCS>(Map), 0, { By.Field, By.Over });
		Blocks(TShaderMapRef<FSomaFluidSkinFacesCS>(Map), 16, { By.Field, By.Over });
	}
	if (Does(2))
	{
		Blocks(TShaderMapRef<FSomaFluidSkinCellsCS>(Map), 16, { By.CornerBits, By.SquareBits, By.BlockCorners, By.BlockSquares });
		SomaFluidScan(Cmd, Map, By.BlockCorners, By.CornerFirst, int32(By.MostBlocks), Room);
		SomaFluidScan(Cmd, Map, By.BlockSquares, By.SquareFirst, int32(By.MostBlocks), Room);
		// (from here on by corners and by squares, not by cells: how many there are of each, and which)
		Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::IndirectArgs, ERHIAccess::UAVCompute));
		SomaFluidGo<FSomaFluidSkinArgsCS>(Cmd, Map, By, 1, { By.OutArgs, By.Tally });
		Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::UAVCompute, ERHIAccess::IndirectArgs));
		Blocks(TShaderMapRef<FSomaFluidSkinListCS>(Map), 16, { By.CornerCell, By.SquareEdge });
	}
	if (Does(3))
	{
		By.FaceTo = View(FaceA);
		Blocks(TShaderMapRef<FSomaFluidSkinCornersCS>(Map), 32, { By.OutPlace, By.FaceTo, By.OutBehind, By.OutTint });
	}
	if (Does(4) && (By.EachBehind > 2 || By.bCold != 0))
	{
		Blocks(TShaderMapRef<FSomaFluidSkinLooksCS>(Map), 32, { By.OutBehind, By.OutTint });
	}
	if (Does(5))
	{
		// (twice: FSomaFluidSurface::EvenFacing)
		By.FaceFrom = View(FaceA);
		By.FaceTo = View(FaceB);
		Blocks(TShaderMapRef<FSomaFluidSkinEvensCS>(Map), 32, { By.FaceTo });
		By.FaceFrom = View(FaceB);
		By.FaceTo = View(FaceA);
		By.bFaceLast = 1;
		Blocks(TShaderMapRef<FSomaFluidSkinEvensCS>(Map), 32, { By.OutWays });
	}
	if (Does(6))
	{
		Blocks(TShaderMapRef<FSomaFluidSkinSquaresCS>(Map), 48, { By.OutIndex });
	}
	Cmd.Transition(FRHITransitionInfo(Args, ERHIAccess::IndirectArgs, ERHIAccess::UAVCompute));
}

bool FSomaFluidGpu::CanRun(FString* OutWhy)
{
	const auto No = [OutWhy](const TCHAR* Why)
	{
		if (OutWhy)
		{
			*OutWhy = Why;
		}
		return false;
	};
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		return No(TEXT("nothing is drawn here: there is no graphics chip to ask"));
	}
	if (GMaxRHIFeatureLevel < ERHIFeatureLevel::SM6)
	{
		return No(TEXT("the project does not draw with shader model 6, which the liquid's shaders need (some of its passes have more buffers to write than less is sure to take)"));
	}
	// (a run that was told to go on past shaders that do not compile is without them)
	if (const FGlobalShaderMap* Map = GetGlobalShaderMap(GMaxRHIFeatureLevel); !Map || !Map->HasShader(&FSomaFluidWalkCS::GetStaticType(), 0)
		|| !Map->HasShader(&FSomaFluidHoldSetCS::GetStaticType(), 0) || !Map->HasShader(&FSomaFluidSkinFieldCS::GetStaticType(), 0))
	{
		return No(TEXT("its shaders are not there: they did not compile"));
	}
	return true;
}

DEFINE_LOG_CATEGORY_STATIC(LogSomaLiquid, Log, All);

static TAutoConsoleVariable<int32> CVarSomaFluidMakesReady(TEXT("soma.FluidMakesReady"), 1,
	TEXT("1: what the liquid runs on a Mac's graphics chip is made ready there as the first component of the liquid comes into a level that is played. 0: as the first drops ask for it, which can hold the game up for most of a second."));

void FSomaFluidGpu::MakesReady()
{
	check(IsInGameThread());
	static bool bAsked = false;
	if (bAsked || CVarSomaFluidMakesReady.GetValueOnGameThread() == 0 || RHIGetInterfaceType() != ERHIInterfaceType::Metal || !CanRun())
	{
		return;
	}
	bAsked = true;
	ENQUEUE_RENDER_COMMAND(SomaFluidMakesReady)([](FRHICommandListImmediate& Cmd)
	{
		const FGlobalShaderMap* Map = GetGlobalShaderMap(GMaxRHIFeatureLevel);
		int32 Num = 0;
		const TSharedRef<double, ESPMode::ThreadSafe> Began = MakeShared<double, ESPMode::ThreadSafe>(0.0);
		Cmd.EnqueueLambda([Began](FRHICommandListBase&) { *Began = FPlatformTime::Seconds(); });
		// (The engine's way there makes a compute program at its first dispatch, not when it is set, let alone when it is asked for ahead. So each is dispatched, by a count of groups that is none.)
		const uint32 None[4] = { 0, 0, 0, 0 };
		const FBufferRHIRef Groups = UE::RHIResourceUtils::CreateBufferFromArray<uint32>(Cmd, TEXT("SomaFluid.NoGroups"), EBufferUsageFlags::Static | EBufferUsageFlags::DrawIndirect, sizeof(uint32),
			ERHIAccess::IndirectArgs, MakeArrayView(None));
		for (TLinkedList<FShaderType*>::TIterator It(FShaderType::GetTypeList()); Map && It; It.Next())
		{
			FGlobalShaderType* Type = It->GetGlobalShaderType();
			if (!Type || Type->GetFrequency() != SF_Compute || !FStringView(Type->GetShaderFilename()).StartsWith(TEXTVIEW("/Plugin/SomaLiquid/")))
			{
				continue;
			}
			for (int32 Each = 0; Each < Type->GetPermutationCount(); ++Each)
			{
				const TShaderRef<FShader> Shader = Map->GetShader(Type, Each);
				if (FRHIComputeShader* Program = Shader.IsValid() ? Shader.GetComputeShader() : nullptr)
				{
					SetComputePipelineState(Cmd, Program);
					Cmd.DispatchIndirectComputeShader(Groups, 0);
					++Num;
				}
			}
		}
		Cmd.EnqueueLambda([Began, Num](FRHICommandListBase&)
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("the %d programs of the liquid were made ready on the graphics chip in %.0f ms"), Num, 1000.0 * (FPlatformTime::Seconds() - *Began));
		});
	});
}

/** What the chip spent on the liquid, as the engine's own profiler has it: summed until it is asked for (soma.FluidTrace). */
static std::atomic<double> GSomaFluidChipMs{ 0.0 };
static std::atomic<int32> GSomaFluidChipFrames{ 0 };

#if HAS_GPU_STATS
/** Told once a frame, a few frames late, on a thread of the engine's; a row in "stat gpu" as well. */
struct FSomaFluidGpuStat final : UE::RHI::GPUProfiler::FGPUStat
{
	FSomaFluidGpuStat() : FGPUStat(TEXT("SomaFluid"), TEXT("Soma fluid"), nullptr) {}
	virtual EOnTimingResultsAction OnTimingResults(UE::RHI::GPUProfiler::FQueue, double BusyMs, double, double) override
	{
		double Had = GSomaFluidChipMs.load(std::memory_order_relaxed);
		while (!GSomaFluidChipMs.compare_exchange_weak(Had, Had + BusyMs, std::memory_order_relaxed))
		{
		}
		GSomaFluidChipFrames.fetch_add(1, std::memory_order_relaxed);
		return EOnTimingResultsAction::Keep;
	}
};
static FSomaFluidGpuStat GPUStat_SomaFluid;
#endif

double FSomaFluidGpu::TakeChipMs(int32& OutFrames)
{
	OutFrames = GSomaFluidChipFrames.exchange(0, std::memory_order_relaxed);
	return GSomaFluidChipMs.exchange(0.0, std::memory_order_relaxed);
}

/**
 * What a frame's steps were given, and the memory that what they leave is copied to: the chip writes to it, and it is
 * read where it is.
 */
class FSomaFluidGpuRun
{
public:
	~FSomaFluidGpuRun()
	{
		for (FBack& One : Back)
		{
			if (One.bSeen)
			{
				One.To->Unlock();
			}
		}
	}

	struct FBack
	{
		FStagingBufferRHIRef To;
		/** Which array it is of (of the shaping: 1000 and which; of the skins: 2000 and which). */
		int32 Which = 0;
		uint32 Bytes = 0;
		bool bSeen = false;
	};
	/** So many of what an array holds, where the chip has put them. */
	template <typename Type>
	static TConstArrayView<Type> See(FBack& One, int32 Num)
	{
		check(uint64(Num) * sizeof(Type) <= One.Bytes);
		const void* Has = One.bSeen ? nullptr : One.To->Lock(0, One.Bytes);
		One.bSeen = true;
		return TConstArrayView<Type>(static_cast<const Type*>(Has), Has ? Num : 0);
	}

	FSomaFluidGpuFrame Frame;
	FSomaFluidGpuSolids Solids;
	FSomaFluidGpuLiquid Liquid;
	TArray<FBack> Back;
	/** Told by the chip when all of that is there. */
	FGPUFenceRHIRef Fence;
	/** The drawing thread has set them out and sent them; asked for as soon as it has gone (FSomaFluidGpu::Goes). */
	FRenderCommandFence Sent;
	bool bGone = false;
	/** As the game thread has seen it (FSomaFluidGpu::IsSent, Waits): they have been sent off; and they are done, so nobody needs to ask the chip any more. */
	bool bSentOff = false;
	bool bWaitedFor = false;
	/** When the game thread first waited for them, and for how long (s). */
	double WantedAt = 0.0;
	double WaitedFor = 0.0;
	double SentIn = 0.0;
	/** With FSomaFluidGpuFrame::bTimes: told by the chip when it is done with what came before; and when all that was (FSomaFluidGpuLeft). */
	FGPUFenceRHIRef Before;
	double AskedAt = 0.0, SetOutAt = 0.0, SentAt = 0.0;
	std::atomic<double> ClearAt{ 0.0 }, ThereAt{ 0.0 };
};

BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidBackPassParameters, )
	RDG_BUFFER_ACCESS_ARRAY(From)
END_SHADER_PARAMETER_STRUCT()

/** So many liquids, and so many skins, are worked out side by side at the most; those beyond that, after them. */
static constexpr int32 SomaFluidMostBeside = 4;

BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidPassesParameters, )
	SHADER_PARAMETER_STRUCT_ARRAY(FSomaFluidPassParameters, Of, [SomaFluidMostBeside])
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidShapePassesParameters, )
	SHADER_PARAMETER_STRUCT_ARRAY(FSomaFluidShapePassParameters, Of, [SomaFluidMostBeside])
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FSomaFluidSkinPassesParameters, )
	SHADER_PARAMETER_STRUCT_ARRAY(FSomaFluidSkinPassParameters, Of, [SomaFluidMostBeside])
END_SHADER_PARAMETER_STRUCT()

/** What one liquid was sent with, as it is set out for the chip: a part of it at a time, so that others' of the same sort can go beside it. On the drawing thread, but for what writes down passes. */
class FSomaFluidSetOut
{
public:
	explicit FSomaFluidSetOut(const TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>& InRun)
		: Run(InRun), Frame(InRun->Frame), Solids(InRun->Solids), Liquid(InRun->Liquid), Count(InRun->Liquid.At.Num())
	{
	}

	/** A skin of it, being made. */
	struct FSkinOut
	{
		int32 Index = 0;
		FSomaFluidSkinParameters By;
		FRDGBufferRef Outs[6] = {};
	};

	/** What its steps are worked out in, and what they are given. */
	void Begins(FRDGBuilder& GraphBuilder, FSomaFluidPassParameters& InPass)
	{
		Pass = &InPass;
		constexpr int32 MostNear = FSomaFluidGpuLiquid::MostNear;
		const int32 Buckets = int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Count, 1024))));
		// (a place for each block of cells that something is in, found the quicker the more of them are free: there are never more such blocks than particles)
		const int32 WaysNum = int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Count, 4096))));
		const int32 Blocks = FMath::DivideAndRoundUp(Buckets, SomaFluidScanGroup);
		const int32 InSlices = FMath::DivideAndRoundUp(Count, 32) * 32 * MostNear;
		const int32 RoundsAStep = SomaFluidRoundsAStep(Frame, MostRounds, MostPress), AllRounds = FMath::Max(Frame.Steps, 1) * RoundsAStep;
		const auto Own = [&GraphBuilder, this](int32 Which, const TCHAR* Name, uint32 Each, int32 Num, const void* From = nullptr)
		{
			const uint32 Room = SomaFluidRoomFor(Each, Num);
			FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(From ? SomaLiquidBuffers::WorkedOn(FRDGBufferDesc::CreateStructuredDesc(Each, Room)) : SomaLiquidBuffers::Written(Each, int32(Room)), Name);
			if (From)
			{
				GraphBuilder.QueueBufferUpload(Buffer, From, uint64(Each) * uint64(Num), ERDGInitialDataFlags::NoCopy);
			}
			Has[Which] = Buffer;
			Pass->Arrays[Which] = GraphBuilder.CreateUAV(Buffer);
		};
		using namespace ESomaFluidArray;
		Own(AtNow, TEXT("SomaFluid.At"), 16, Count, Liquid.At.GetData());
		Own(Going, TEXT("SomaFluid.Going"), 16, Count, Liquid.Going.GetData());
		Own(Sheared, TEXT("SomaFluid.Sheared"), 16, Count, Liquid.Sheared.GetData());
		Own(Carried, TEXT("SomaFluid.Carried"), 16, Count, Liquid.Carried.GetData());
		Own(CarriedOn, TEXT("SomaFluid.CarriedOn"), 16, Count, Liquid.CarriedOn.GetData());
		Own(TouchFaces, TEXT("SomaFluid.TouchFaces"), 16, Count, Liquid.TouchFaces.GetData());
		Own(TouchGoing, TEXT("SomaFluid.TouchGoing"), 16, Count, Liquid.TouchGoing.GetData());
		Own(TouchPart, TEXT("SomaFluid.TouchPart"), 4, Count);
		Own(WasGoing, TEXT("SomaFluid.WasGoing"), 16, Count);
		Own(Evened, TEXT("SomaFluid.Evened"), 16, Count);
		Own(LeftOver, TEXT("SomaFluid.LeftOver"), 16, Count);
		Own(LeftDoes, TEXT("SomaFluid.LeftDoes"), 16, Count);
		Own(WayNow, TEXT("SomaFluid.WayNow"), 16, Count);
		Own(WayDoes, TEXT("SomaFluid.WayDoes"), 16, Count);
		Own(Near, TEXT("SomaFluid.Near"), 4, InSlices);
		Own(NearNum, TEXT("SomaFluid.NearNum"), 4, Count);
		Own(NearReach, TEXT("SomaFluid.NearReach"), 4, Count);
		Own(NearWays, TEXT("SomaFluid.NearWays"), 4, Count);
		Own(AirWays, TEXT("SomaFluid.AirWays"), 8, Count);
		Own(NextA, TEXT("SomaFluid.NextA"), 16, Count);
		Own(NextB, TEXT("SomaFluid.NextB"), 16, Count);
		Own(Crowding, TEXT("SomaFluid.Crowding"), 8, Count, Liquid.Crowding.GetData());
		Own(AlsoFaces, TEXT("SomaFluid.AlsoFaces"), 16, 2 * Count, Liquid.AlsoFaces.GetData());
		Own(AlsoGoing, TEXT("SomaFluid.AlsoGoing"), 16, 2 * Count, Liquid.AlsoGoing.GetData());
		Own(PressHas, TEXT("SomaFluid.PressHas"), 8, Count, Liquid.PressHas.GetData());
		Own(PressDrive, TEXT("SomaFluid.PressDrive"), 16, 2 * Count, Liquid.PressDrive.GetData());
		Own(WallShares, TEXT("SomaFluid.WallShares"), 16, Count);
		Own(PressSet, TEXT("SomaFluid.PressSet"), 16, 6 * Count);
		Own(PressLeft, TEXT("SomaFluid.PressLeft"), 4, Count);
		Own(PressWays, TEXT("SomaFluid.PressWays"), 16, Count);
		Own(PressMakes, TEXT("SomaFluid.PressMakes"), 4, Count);
		Own(Mended, TEXT("SomaFluid.Mended"), 16, Count);
		Own(HoldBack, TEXT("SomaFluid.HoldBack"), 16, 2 * Count);
		Own(PressWith, TEXT("SomaFluid.PressWith"), 4, InSlices);
		Own(HoldWith, TEXT("SomaFluid.HoldWith"), 8, InSlices);
		Own(MovedTo, TEXT("SomaFluid.MovedTo"), 16, Count);
		Own(WaysRound, TEXT("SomaFluid.WaysRound"), 16, 2 * WaysNum);
		// (where none has strands these are there in name alone: no pass reads them or writes to them)
		const int32 Stranded = Frame.bStrands ? Count : 0;
		Own(Ran, TEXT("SomaFluid.Ran"), 16, Stranded, Frame.bStrands ? Liquid.Ran.GetData() : nullptr);
		Own(Strands, TEXT("SomaFluid.Strands"), 16, 3 * Stranded, Frame.bStrands ? Liquid.Strands.GetData() : nullptr);
		Own(StrandsNow, TEXT("SomaFluid.StrandsNow"), 16, 2 * Stranded);
		// (where nobody is to be told of a push these are there in name alone: no pass reads them or writes to them)
		const int32 Told = Frame.NumPushed > 0 ? Count : 0;
		NoPushes.SetNumZeroed(2 * 7 * Frame.NumPushed);
		Own(Lost, TEXT("SomaFluid.Lost"), 16, 2 * Told);
		Own(LeansA, TEXT("SomaFluid.LeansA"), 8, Told, Told > 0 ? Liquid.Leans.GetData() : nullptr);
		Own(LeansB, TEXT("SomaFluid.LeansB"), 8, Told);
		Own(PushSums, TEXT("SomaFluid.PushSums"), 4, NoPushes.Num(), Told > 0 ? NoPushes.GetData() : nullptr);
		// (nothing in them yet: each of the frame's steps has its own)
		NoMiddles.SetNumZeroed(Frame.bMiddles ? 8 * Frame.NumPulls * Frame.Steps : 0);
		Own(Middles, TEXT("SomaFluid.Middles"), 4, NoMiddles.Num(), NoMiddles.Num() > 0 ? NoMiddles.GetData() : nullptr);
		Own(BucketCount, TEXT("SomaFluid.BucketCount"), 4, Buckets);
		Own(BucketStart, TEXT("SomaFluid.BucketStart"), 4, Buckets);
		Own(BucketSlot, TEXT("SomaFluid.BucketSlot"), 8, Count);
		Own(BucketList, TEXT("SomaFluid.BucketList"), 4, Count);
		Own(BucketAt, TEXT("SomaFluid.BucketAt"), 16, Count);
		Own(ScanA, TEXT("SomaFluid.ScanA"), 4, Blocks);
		Own(ScanB, TEXT("SomaFluid.ScanB"), 4, Blocks);
		Own(ScanC, TEXT("SomaFluid.ScanC"), 4, SomaFluidScanGroup);
		Own(ScanD, TEXT("SomaFluid.ScanD"), 4, SomaFluidScanGroup);
		Own(Partial, TEXT("SomaFluid.Partial"), 16, 2 * FMath::DivideAndRoundUp(Count, SomaFluidPatch));
		// (rounds that are never gone stay as they are put there: one too many)
		NoRounds.Init(FVector4f(0.f, 0.f, 1.f, 0.f), 2 * AllRounds);
		for (int32 Round = 0; Round < AllRounds; ++Round)
		{
			NoRounds[2 * Round + 1] = FVector4f(0.f, 0.f, 0.f, 0.f);
		}
		Own(ESomaFluidArray::Rounds, TEXT("SomaFluid.Rounds"), 16, 2 * AllRounds, NoRounds.GetData());
		// (no groups for any round but the first of each set of equations)
		TArray<uint32> NoArgs;
		// (and after all rounds' those of what has more round it than is kept, and of what may meet others on its way: CrammedAt)
		NoArgs.SetNumZeroed(AllRounds * SomaFluidArgsEach / 4 + 12);
		for (int32 Which = 0; Which < 2; ++Which)
		{
			if (Which == 0)
			{
				const auto Begins = [&NoArgs, this](int32 Round)
				{
					uint32* First = &NoArgs[Round * SomaFluidArgsEach / 4];
					First[0] = uint32(FMath::DivideAndRoundUp(Count, SomaFluidPatch));
					First[4] = 2 * First[0];
					First[1] = First[2] = First[5] = First[6] = 1;
				};
				for (int32 Each = 0; Each < Frame.Steps; ++Each)
				{
					Begins(Each * RoundsAStep);
					Begins(Each * RoundsAStep + MostPress + 1);
					Begins(Each * RoundsAStep + MostPress + 1 + MostRounds + 1);
				}
			}
			else
			{
				NoArgs.Init(0, NoArgs.Num());
			}
			FRDGBufferRef Args = GraphBuilder.CreateBuffer(SomaLiquidBuffers::WorkedOn(FRDGBufferDesc::CreateIndirectDesc(4, uint32(NoArgs.Num()))), TEXT("SomaFluid.RoundArgs"));
			// (copied: the array is changed for the other)
			GraphBuilder.QueueBufferUpload(Args, NoArgs.GetData(), NoArgs.Num() * 4);
			Pass->Args[Which] = GraphBuilder.CreateUAV(Args, PF_R32_UINT);
		}
		const auto Given = [&GraphBuilder, this](int32 Which, const TCHAR* Name, uint32 Each, int32 Num, const void* From)
		{
			static const float Nothing[64] = {};
			check(Each <= sizeof(Nothing));
			FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Uploaded(Each, int32(SomaFluidRoomFor(Each, Num))), Name);
			GraphBuilder.QueueBufferUpload(Buffer, Num > 0 ? From : Nothing, uint64(Each) * uint64(FMath::Max(Num, 1)), ERDGInitialDataFlags::NoCopy);
			Pass->Given[Which] = GraphBuilder.CreateSRV(Buffer);
		};
		Given(ESomaFluidGiven::Stuffs, TEXT("SomaFluid.Stuffs"), sizeof(FSomaFluidGpuStuff), Frame.Stuffs.Num(), Frame.Stuffs.GetData());
		Given(ESomaFluidGiven::Clouds, TEXT("SomaFluid.Clouds"), sizeof(FSomaFluidGpuCloud), Solids.Clouds.Num(), Solids.Clouds.GetData());
		Given(ESomaFluidGiven::CloudStart, TEXT("SomaFluid.CloudStart"), 4, Solids.CloudStart.Num(), Solids.CloudStart.GetData());
		Given(ESomaFluidGiven::CloudAt, TEXT("SomaFluid.CloudAt"), 16, Solids.CloudAt.Num(), Solids.CloudAt.GetData());
		Given(ESomaFluidGiven::CloudFaces, TEXT("SomaFluid.CloudFaces"), 16, Solids.CloudFaces.Num(), Solids.CloudFaces.GetData());
		Given(ESomaFluidGiven::CloudGoing, TEXT("SomaFluid.CloudGoing"), 16, Solids.CloudGoing.Num(), Solids.CloudGoing.GetData());
		Given(ESomaFluidGiven::Surfaces, TEXT("SomaFluid.Surfaces"), sizeof(FSomaFluidGpuSurface), Solids.Surfaces.Num(), Solids.Surfaces.GetData());
		Given(ESomaFluidGiven::SurfaceStart, TEXT("SomaFluid.SurfaceStart"), 4, Solids.SurfaceStart.Num(), Solids.SurfaceStart.GetData());
		Given(ESomaFluidGiven::SurfaceList, TEXT("SomaFluid.SurfaceList"), 4, Solids.SurfaceList.Num(), Solids.SurfaceList.GetData());
		Given(ESomaFluidGiven::SurfaceCorners, TEXT("SomaFluid.SurfaceCorners"), 16, Solids.SurfaceCorners.Num(), Solids.SurfaceCorners.GetData());
		Given(ESomaFluidGiven::Shapes, TEXT("SomaFluid.Shapes"), sizeof(FSomaFluidGpuShape), Solids.Shapes.Num(), Solids.Shapes.GetData());
		Given(ESomaFluidGiven::ShapesNear, TEXT("SomaFluid.ShapesNear"), 4, Solids.ShapesNear.Num(), Solids.ShapesNear.GetData());
		Given(ESomaFluidGiven::Planes, TEXT("SomaFluid.Planes"), 16, Solids.Planes.Num(), Solids.Planes.GetData());
		Given(ESomaFluidGiven::PushParts, TEXT("SomaFluid.PushParts"), 4, Solids.Parts.Num(), Solids.Parts.GetData());
		Given(ESomaFluidGiven::PushMasses, TEXT("SomaFluid.PushMasses"), 4, Frame.PushMasses.Num(), Frame.PushMasses.GetData());
		Given(ESomaFluidGiven::Pulls, TEXT("SomaFluid.Pulls"), 16, Frame.Pulls.Num(), Frame.Pulls.GetData());

		FMemory::Memzero(By);
		By.Count = uint32(Count);
		By.BucketMask = uint32(Buckets - 1);
		By.WaysMask = uint32(WaysNum - 1);
		By.Dt = Frame.Dt;
		By.Spacing = Frame.Spacing;
		By.Far = Frame.Spacing / 0.6f;
		By.Per = 0.6f / Frame.Spacing;
		By.RestCrowd = Frame.RestCrowd;
		By.Rubs = Frame.Rubs;
		By.TopSpeed = Frame.TopSpeed;
		By.Gravity = Frame.Gravity;
		By.NumPulls = uint32(Frame.NumPulls);
		By.PullsFrom = Frame.PullsFrom;
		By.Lays = 1.1f * Frame.Gravity.Size() * Frame.Dt;
		By.PressLonger = Frame.LastDt > 0.f ? Frame.Dt / Frame.LastDt : 1.f;
		By.StepWas = Frame.StepWas;
		By.bStrands = Frame.bStrands ? 1 : 0;
		By.StrandsShut = Frame.StrandsShut;
		By.Enough = FMath::Max(FMath::Square(Frame.HoldEnough * Frame.Gravity.Size() * Frame.Dt), 1.e-8f);
		By.Rests = Frame.LetsRest * Frame.LetsRest * By.Enough;
		By.LeastDoes = 0.f;
		By.CrammedAt = uint32(AllRounds) * SomaFluidArgsEach / 4;
		PressEnough = FMath::Max(Frame.PressEnough * 0.25f * 11.f * Frame.Gravity.Size() * Frame.Dt, 1.e-5f);
		By.NumClouds = uint32(Solids.Clouds.Num());
		By.NumSurfaces = uint32(Solids.Surfaces.Num());
		By.ShapesLow = Solids.ShapesLow;
		By.ShapesPer = Solids.ShapesPer;
		By.ShapesCells = Solids.ShapesCells;
		By.NumPushed = uint32(Frame.NumPushed);
		By.CoatWeighs = Frame.CoatWeighs;
		By.PushPer = Frame.PushPer;
		By.PartsAfter = Solids.PartsAfter;
		for (int32 n = 0; n < 24; ++n)
		{
			By.WaysOut[n] = Frame.Ways[n];
		}
	}

	/** Its steps (OnlyStep, OnlyPart: only that step, that part; INDEX_NONE: all). */
	void Steps(FSomaFluidTape& Cmd, const FSomaFluidPassParameters& Of, int32 OnlyStep, int32 OnlyPart) const
	{
		using namespace ESomaFluidArray;
		FSomaFluidParameters All = By;
		const auto Seen = [&Of](int32 Which) { return Of.Given[Which]->GetRHI(); };
		All.Stuffs = Seen(ESomaFluidGiven::Stuffs);
		All.Clouds = Seen(ESomaFluidGiven::Clouds);
		All.CloudStart = Seen(ESomaFluidGiven::CloudStart);
		All.CloudAt = Seen(ESomaFluidGiven::CloudAt);
		All.CloudFaces = Seen(ESomaFluidGiven::CloudFaces);
		All.CloudGoing = Seen(ESomaFluidGiven::CloudGoing);
		All.Surfaces = Seen(ESomaFluidGiven::Surfaces);
		All.SurfaceStart = Seen(ESomaFluidGiven::SurfaceStart);
		All.SurfaceList = Seen(ESomaFluidGiven::SurfaceList);
		All.SurfaceCorners = Seen(ESomaFluidGiven::SurfaceCorners);
		All.Shapes = Seen(ESomaFluidGiven::Shapes);
		All.ShapesNear = Seen(ESomaFluidGiven::ShapesNear);
		All.Planes = Seen(ESomaFluidGiven::Planes);
		All.PushParts = Seen(ESomaFluidGiven::PushParts);
		All.PushMasses = Seen(ESomaFluidGiven::PushMasses);
		All.Pulls = Seen(ESomaFluidGiven::Pulls);
		const auto Array = [&Of](int32 Which) { return Of.Arrays[Which]->GetRHI(); };
		All.AtNow = Array(AtNow);
		All.Going = Array(Going);
		All.Sheared = Array(Sheared);
		All.Carried = Array(Carried);
		All.CarriedOn = Array(CarriedOn);
		All.TouchFaces = Array(TouchFaces);
		All.TouchGoing = Array(TouchGoing);
		All.TouchPart = Array(TouchPart);
		All.WasGoing = Array(WasGoing);
		All.Evened = Array(Evened);
		All.LeftOver = Array(LeftOver);
		All.LeftDoes = Array(LeftDoes);
		All.WayNow = Array(WayNow);
		All.WayDoes = Array(WayDoes);
		All.Near = Array(Near);
		All.NearNum = Array(NearNum);
		All.NearReach = Array(NearReach);
		All.NearWays = Array(NearWays);
		All.AirWays = Array(AirWays);
		All.Crowding = Array(Crowding);
		All.BucketCount = Array(BucketCount);
		All.BucketStart = Array(BucketStart);
		All.BucketSlot = Array(BucketSlot);
		All.BucketList = Array(BucketList);
		All.BucketAt = Array(BucketAt);
		All.Partial = Array(Partial);
		All.Rounds = Array(ESomaFluidArray::Rounds);
		All.RoundArgs = Of.Args[0]->GetRHI();
		All.AlsoFaces = Array(AlsoFaces);
		All.AlsoGoing = Array(AlsoGoing);
		All.WallShares = Array(WallShares);
		All.PressHas = Array(PressHas);
		All.PressDrive = Array(PressDrive);
		All.PressSet = Array(PressSet);
		All.PressLeft = Array(PressLeft);
		All.PressWays = Array(PressWays);
		All.PressMakes = Array(PressMakes);
		All.Mended = Array(Mended);
		All.HoldBack = Array(HoldBack);
		All.PressWith = Array(PressWith);
		All.HoldWith = Array(HoldWith);
		All.MovedTo = Array(MovedTo);
		All.WaysRound = Array(WaysRound);
		All.Ran = Array(Ran);
		All.Strands = Array(Strands);
		All.StrandsNow = Array(StrandsNow);
		All.Lost = Array(Lost);
		All.PushSums = Array(PushSums);
		All.Middles = Array(Middles);
		FSomaFluidRun Does(Cmd, Of, All);
		Does.Only = OnlyPart;
		Does.PressEnough = PressEnough;
		Does.LetsRest = Frame.LetsRest;
		Does.LeastDoes = Frame.LeastDoes;
		Does.OfSteps = FMath::Max3(Frame.OfSteps, Frame.Steps, 1);
		Does.bMiddles = Frame.bMiddles;
		if (Frame.Steps == 0)
		{
			// (only to be shaped: which lie near each is all that is needed)
			Does.Bucket(AtNow);
			Does.FindNear(AtNow);
		}
		for (int32 s = 0; s < Frame.Steps; ++s)
		{
			if (OnlyStep >= 0 && s != OnlyStep)
			{
				continue;
			}
			Does.Step(s, MostRounds, MostPress);
		}
	}

	/** What each of its particles is drawn as. */
	void Shapes(FRDGBuilder& GraphBuilder, FSomaFluidShapePassParameters& InShaping)
	{
		using namespace ESomaFluidArray;
		static const TCHAR* const Names[ESomaFluidShaped::Num] = { TEXT("SomaFluid.LieA"), TEXT("SomaFluid.LieGoesA"), TEXT("SomaFluid.LieOnA"), TEXT("SomaFluid.LieB"), TEXT("SomaFluid.LieGoesB"), TEXT("SomaFluid.LieOnB"),
			TEXT("SomaFluid.DeepA"), TEXT("SomaFluid.DeepB"), TEXT("SomaFluid.BlobAt"), TEXT("SomaFluid.BlobWide"), TEXT("SomaFluid.BlobSkew"), TEXT("SomaFluid.LayerOn"), TEXT("SomaFluid.LayerFaces"), TEXT("SomaFluid.LayerDeep") };
		Shaping = &InShaping;
		for (int32 Which = 0; Which < ESomaFluidShaped::Num; ++Which)
		{
			const uint32 Each = Which == ESomaFluidShaped::LieOnA || Which == ESomaFluidShaped::LieOnB ? 8 : 16;
			HasShaped[Which] = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Written(Each, int32(SomaFluidRoomFor(Each, Count))), Names[Which]);
			Shaping->Shaped[Which] = GraphBuilder.CreateUAV(HasShaped[Which]);
		}
		for (const int32 Which : { int32(AtNow), int32(Going), int32(CarriedOn), int32(TouchFaces), int32(TouchGoing), int32(TouchPart), int32(Near), int32(NearNum) })
		{
			Shaping->Arrays[Which] = Pass->Arrays[Which];
		}
		Shaping->Stuffs = Pass->Given[ESomaFluidGiven::Stuffs];
		Shaping->Clouds = Pass->Given[ESomaFluidGiven::Clouds];
		Shaping->CloudStart = Pass->Given[ESomaFluidGiven::CloudStart];
		Shaping->CloudAt = Pass->Given[ESomaFluidGiven::CloudAt];
		FMemory::Memzero(ShapeBy);
		ShapeBy.Count = uint32(Count);
		ShapeBy.Spacing = Frame.Spacing;
		ShapeBy.Far = Frame.Spacing / 0.6f;
		ShapeBy.Per = 0.6f / Frame.Spacing;
		ShapeBy.Upward = (-Frame.Gravity).GetSafeNormal(1.e-6f, FVector3f::UpVector);
		ShapeBy.NumClouds = By.NumClouds;
	}
	void Shape(FSomaFluidTape& Cmd) const { SomaFluidShapes(Cmd, *Shaping, ShapeBy); }

	/** Whether that skin of those it was sent with can be made. */
	bool Makes(int32 Index) const
	{
		const FSomaFluidGpuFrame::FSkin& Asked = Frame.Skins[Index];
		return Frame.bShapes && Asked.To.IsValid() && !(Asked.To->bOfEvery && Frame.KindLooks.Num() < 2);
	}
	void Skins(FRDGBuilder& GraphBuilder, int32 Index, FSomaFluidSkinPassParameters& InSkinning, FSkinOut& Out)
	{
		const FSomaFluidGpuFrame::FSkin& Asked = Frame.Skins[Index];
		Out.Index = Index;
		Tallies.SetNumZeroed(Frame.Skins.Num());
		FSomaFluidGpuSkin& To = *Asked.To;
		To.Make_RenderThread();
		const int32 Table = int32(FMath::RoundUpToPowerOfTwo(FMath::Max(2 * To.MostBlocks, 4096u)));
		const int32 InRoom = FMath::Max(FMath::DivideAndRoundUp(FMath::Max(Table, int32(To.MostBlocks)), SomaFluidScanGroup), SomaFluidScanGroup);
		FSomaFluidSkinPassParameters* const Skinning = &InSkinning;
		for (int32 Which = 0; Which < 6; ++Which)
		{
			Skinning->Shaped[Which] = GraphBuilder.CreateUAV(HasShaped[ESomaFluidShaped::BlobAt + Which]);
		}
		const auto Work = [&](int32 Which, const TCHAR* Name, uint32 Each, int32 Num)
		{
			FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Written(Each, int32(SomaFluidRoomFor(Each, Num))), Name);
			Skinning->Arrays[Which] = GraphBuilder.CreateUAV(Buffer);
			return Buffer;
		};
		const int32 Blocks_ = int32(To.MostBlocks);
		Work(ESomaFluidSkinned::TableKey, TEXT("SomaFluidSkin.TableKey"), 4, Table);
		Work(ESomaFluidSkinned::TableCount, TEXT("SomaFluidSkin.TableCount"), 4, Table);
		Work(ESomaFluidSkinned::TableDone, TEXT("SomaFluidSkin.TableDone"), 4, Table);
		Work(ESomaFluidSkinned::TableFirst, TEXT("SomaFluidSkin.TableFirst"), 4, Table);
		Work(ESomaFluidSkinned::TableBlock, TEXT("SomaFluidSkin.TableBlock"), 4, Table);
		Work(ESomaFluidSkinned::BlockSlot, TEXT("SomaFluidSkin.BlockSlot"), 4, Blocks_);
		Work(ESomaFluidSkinned::BlockPart, TEXT("SomaFluidSkin.BlockPart"), 4, int32(To.MostPairs));
		Work(ESomaFluidSkinned::BlockSpan, TEXT("SomaFluidSkin.BlockSpan"), 4, int32(To.MostPairs));
		Tallies[Index] = Work(ESomaFluidSkinned::Tally, TEXT("SomaFluidSkin.Tally"), 4, 8);
		Work(ESomaFluidSkinned::Field, TEXT("SomaFluidSkin.Field"), 4, Blocks_ * 729);
		Work(ESomaFluidSkinned::Over, TEXT("SomaFluidSkin.Over"), 4, Blocks_ * 729);
		Work(ESomaFluidSkinned::CornerBits, TEXT("SomaFluidSkin.CornerBits"), 8, Blocks_ * 16);
		Work(ESomaFluidSkinned::SquareBits, TEXT("SomaFluidSkin.SquareBits"), 8, Blocks_ * 48);
		Work(ESomaFluidSkinned::BlockCorners, TEXT("SomaFluidSkin.BlockCorners"), 4, Blocks_);
		Work(ESomaFluidSkinned::BlockSquares, TEXT("SomaFluidSkin.BlockSquares"), 4, Blocks_);
		Work(ESomaFluidSkinned::CornerFirst, TEXT("SomaFluidSkin.CornerFirst"), 4, Blocks_);
		Work(ESomaFluidSkinned::SquareFirst, TEXT("SomaFluidSkin.SquareFirst"), 4, Blocks_);
		Work(ESomaFluidSkinned::CornerCell, TEXT("SomaFluidSkin.CornerCell"), 4, int32(To.MostCorners));
		Work(ESomaFluidSkinned::SquareEdge, TEXT("SomaFluidSkin.SquareEdge"), 4, int32(To.MostSquares));
		Work(ESomaFluidSkinned::RoomA, TEXT("SomaFluidSkin.RoomA"), 4, InRoom);
		Work(ESomaFluidSkinned::RoomB, TEXT("SomaFluidSkin.RoomB"), 4, InRoom);
		Work(ESomaFluidSkinned::RoomC, TEXT("SomaFluidSkin.RoomC"), 4, SomaFluidScanGroup);
		Work(ESomaFluidSkinned::RoomD, TEXT("SomaFluidSkin.RoomD"), 4, SomaFluidScanGroup);
		Work(ESomaFluidSkinned::FaceA, TEXT("SomaFluidSkin.FaceA"), 16, int32(To.MostCorners));
		Work(ESomaFluidSkinned::FaceB, TEXT("SomaFluidSkin.FaceB"), 16, int32(To.MostCorners));
		// (only shaders write these, so they are of another kind than the arguments that are uploaded)
		FRDGBufferDesc BlockArgs = FRDGBufferDesc::CreateIndirectDesc(4, 16);
		BlockArgs.Usage |= EBufferUsageFlags::SourceCopy;
		Skinning->BlockArgs = GraphBuilder.CreateUAV(GraphBuilder.CreateBuffer(BlockArgs, TEXT("SomaFluidSkin.BlockArgs")), PF_R32_UINT);
		FRDGBufferRef* const Outs = Out.Outs;
		const TRefCountPtr<FRDGPooledBuffer>* const Kept[6] = { &To.Place, &To.Ways, &To.Behind, &To.Index, &To.Args, &To.Tint };
		for (int32 Which = 0; Which < 6; ++Which)
		{
			Outs[Which] = GraphBuilder.RegisterExternalBuffer(*Kept[Which]);
			GraphBuilder.UseInternalAccessMode(Outs[Which]);
			Skinning->Outs[Which] = GraphBuilder.CreateUAV(Outs[Which], PF_R32_UINT);
		}
		static const FVector4f None[2] = { FVector4f(1.f, 0.f, 0.f, 0.f), FVector4f(0.f, 0.f, 0.f, 0.f) };
		const TConstArrayView<FVector4f> Looks = To.bOfEvery ? TConstArrayView<FVector4f>(Frame.KindLooks) : TConstArrayView<FVector4f>(None, 2);
		// (not by the engine's CreateStructuredBuffer, which makes them of the kind that shaders write into, too)
		const auto Small = [&GraphBuilder](const TCHAR* Name, TConstArrayView<FVector4f> What)
		{
			const FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Uploaded(16, What.Num()), Name);
			GraphBuilder.QueueBufferUpload(Buffer, What.GetData(), 16 * uint64(What.Num()));
			return Buffer;
		};
		Skinning->KindLooks = GraphBuilder.CreateSRV(Small(TEXT("SomaFluidSkin.KindLooks"), Looks));
		// (where each particle was in what the liquid was cut out of, the same for all of its skins that say so; and where it is, which isn't the middle of what it is drawn as)
		const bool bCut = To.bCut && Liquid.CutFrom.Num() == Count;
		if (bCut && !Cuts)
		{
			Cuts = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Uploaded(16, int32(SomaFluidRoomFor(16, Count))), TEXT("SomaFluidSkin.CutFrom"));
			GraphBuilder.QueueBufferUpload(Cuts, Liquid.CutFrom.GetData(), 16 * uint64(Count), ERDGInitialDataFlags::NoCopy);
		}
		const FRDGBufferRef NoCut = bCut ? nullptr : Small(TEXT("SomaFluidSkin.CutFromNone"), TConstArrayView<FVector4f>(None, 1));
		Skinning->CutFrom = GraphBuilder.CreateSRV(bCut ? Cuts : NoCut);
		Skinning->CutAt = GraphBuilder.CreateSRV(bCut ? Has[ESomaFluidArray::AtNow] : NoCut);
		Skinning->Goes = GraphBuilder.CreateSRV(Has[ESomaFluidArray::Going]);
		FSomaFluidSkinParameters& SkinBy = Out.By;
		FMemory::Memzero(SkinBy);
		SkinBy.Count = uint32(Count);
		SkinBy.Which = To.bOfEvery ? 255u : uint32(Asked.Which);
		SkinBy.NumKinds = uint32(Looks.Num() / 2);
		SkinBy.EachBehind = To.EachBehind;
		SkinBy.bCut = !To.bCut ? 0u : bCut ? 1u : 2u;
		SkinBy.CutFirm = 0.0225f * Frame.Spacing * Frame.Spacing;
		SkinBy.bCold = Frame.bCold ? 1 : 0;
		SkinBy.Cell = Frame.Cell;
		SkinBy.OverCell = 1.f / Frame.Cell;
		SkinBy.BlockBase = Frame.BlockBase;
		SkinBy.TableMask = uint32(Table - 1);
		SkinBy.MostBlocks = To.MostBlocks;
		SkinBy.MostPairs = To.MostPairs;
		SkinBy.MostCorners = To.MostCorners;
		SkinBy.MostSquares = To.MostSquares;
		SkinBy.bEvenLayers = Frame.bEvenLayers ? 1 : 0;
	}
	/** After it is made. */
	void SkinIsMade(FRDGBuilder& GraphBuilder, const FSkinOut& Out)
	{
		// (from here on they are the renderer's to read, which knows nothing of this graph)
		FRDGExternalAccessQueue Read;
		for (const int32 Which : { 0, 1, 2, 3, 5 })
		{
			Read.Add(Out.Outs[Which], ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask);
		}
		Read.Add(Out.Outs[4], ERHIAccess::IndirectArgs);
		Read.Submit(GraphBuilder);
		Frame.Skins[Out.Index].To->bWritten = true;
	}

	/** What is wanted back of it all. */
	void Back(FRDGBuilder& GraphBuilder)
	{
		using namespace ESomaFluidArray;
		// (what is wanted back of it all; those of the shaping are told by numbers past the step's own)
		FSomaFluidBackPassParameters* Copying = GraphBuilder.AllocParameters<FSomaFluidBackPassParameters>();
		TArray<FRDGBufferRef> Wanted;
		const auto WantBack = [Copying, &Wanted, this](int32 Which, FRDGBufferRef Of)
		{
			FSomaFluidGpuRun::FBack& One = Run->Back.AddDefaulted_GetRef();
			One.To = RHICreateStagingBuffer();
			One.Which = Which;
			One.Bytes = uint32(Of->Desc.GetSize());
			Copying->From.Emplace(Of, ERHIAccess::CopySrc);
			Wanted.Add(Of);
		};
		if (Frame.bShapes)
		{
			for (const int32 Which : { int32(ESomaFluidShaped::LieA), int32(ESomaFluidShaped::LieGoesA), int32(ESomaFluidShaped::LieOnA), int32(ESomaFluidShaped::DeepA) })
			{
				WantBack(1000 + Which, HasShaped[Which]);
			}
			for (int32 Which = ESomaFluidShaped::BlobAt; Frame.bShapesBack && Which < ESomaFluidShaped::Num; ++Which)
			{
				WantBack(1000 + Which, HasShaped[Which]);
			}
			for (int32 Which = 0; Which < Tallies.Num(); ++Which)
			{
				if (Tallies[Which])
				{
					WantBack(2000 + Which, Tallies[Which]);
				}
			}
		}
		for (const int32 Which : { int32(AtNow), int32(Going), int32(Sheared), int32(Carried), int32(TouchFaces), int32(TouchGoing), int32(TouchPart), int32(NearNum), int32(Crowding), int32(WasGoing), int32(ESomaFluidArray::Rounds),
			int32(AlsoFaces), int32(AlsoGoing), int32(PressHas), int32(PressDrive) })
		{
			WantBack(Which, Has[Which]);
		}
		if (Frame.bNearBack)
		{
			WantBack(int32(Near), Has[Near]);
		}
		if (Frame.bStrands)
		{
			WantBack(int32(Ran), Has[Ran]);
			WantBack(int32(Strands), Has[Strands]);
		}
		if (Frame.NumPushed > 0)
		{
			WantBack(int32(LeansA), Has[LeansA]);
			WantBack(int32(PushSums), Has[PushSums]);
		}
		// (all in one go, and one word from the chip when they are there)
		GraphBuilder.AddPass(RDG_EVENT_NAME("SomaFluidBack"), Copying, ERDGPassFlags::Readback | ERDGPassFlags::NeverCull, [Wanted = MoveTemp(Wanted), Run = Run](FRHICommandList& Cmd)
		{
			for (int32 n = 0; n < Wanted.Num(); ++n)
			{
				Cmd.CopyToStagingBuffer(Wanted[n]->GetRHI(), Run->Back[n].To, 0, Run->Back[n].Bytes);
			}
			Cmd.WriteGPUFence(Run->Fence);
		});
	}

	const TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe> Run;
	const FSomaFluidGpuFrame& Frame;
	const FSomaFluidGpuSolids& Solids;
	const FSomaFluidGpuLiquid& Liquid;
	const int32 Count;

private:
	FSomaFluidPassParameters* Pass = nullptr;
	FSomaFluidShapePassParameters* Shaping = nullptr;
	FRDGBufferRef Has[ESomaFluidArray::Num] = {};
	FRDGBufferRef HasShaped[ESomaFluidShaped::Num] = {};
	TArray<FRDGBufferRef> Tallies;
	FRDGBufferRef Cuts = nullptr;
	// (what its arrays begin with is read from where it is, as the graph is carried out)
	TArray<uint32> NoPushes;
	TArray<uint32> NoMiddles;
	TArray<FVector4f> NoRounds;
	FSomaFluidParameters By;
	FSomaFluidShapeParameters ShapeBy;
	float PressEnough = 0.f;
	int32 MostRounds = 0, MostPress = 0;
};

/** Sets out what was sent, all of it together, and sends it off. On the drawing thread. */
static void SomaFluidSetsOut(FRHICommandListImmediate& RHICmdList, TConstArrayView<TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>> Runs)
{
	check(Runs.Num() <= SomaFluidMostBeside);
	const double From = FPlatformTime::Seconds();
	for (const TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>& Run : Runs)
	{
		Run->Fence = RHICreateGPUFence(TEXT("SomaFluidBack"));
		Run->SetOutAt = From;
		if (Run->Frame.bTimes)
		{
			Run->Before = RHICreateGPUFence(TEXT("SomaFluidBefore"));
			RHICmdList.WriteGPUFence(Run->Before);
		}
	}
	// (a batch of its own on the chip: what was asked of it before goes first)
	RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
	{
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaFluid"));
		TArray<FSomaFluidSetOut*, TInlineAllocator<SomaFluidMostBeside>> All;
		FSomaFluidPassesParameters* const Passes = GraphBuilder.AllocParameters<FSomaFluidPassesParameters>();
		FString Named;
		for (const TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>& Run : Runs)
		{
			FSomaFluidSetOut* const Each = GraphBuilder.AllocObject<FSomaFluidSetOut>(Run);
			Each->Begins(GraphBuilder, Passes->Of[All.Num()]);
			Named += FString::Printf(TEXT("%s%d x %d"), All.Num() > 0 ? TEXT(", ") : TEXT(""), Each->Count, Each->Frame.Steps);
			All.Add(Each);
		}
		// (for timing them part by part, each liquid alone then: a copy between each and the next, as the chip's clock is read only where work of one sort gives way to another's)
		const bool bPartByPart = Runs.Num() == 1 && Runs[0]->Frame.bPartByPart;
		FRDGBufferRef BreakAt[2] = {};
		const auto Breaks = [&GraphBuilder, &BreakAt]()
		{
			if (!BreakAt[0])
			{
				BreakAt[0] = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 4), TEXT("SomaFluid.BreakA"));
				BreakAt[1] = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 4), TEXT("SomaFluid.BreakB"));
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(BreakAt[0]), 0u);
			}
			FSomaFluidBreakParameters* Break = GraphBuilder.AllocParameters<FSomaFluidBreakParameters>();
			Break->From = BreakAt[0];
			Break->To = BreakAt[1];
			GraphBuilder.AddPass(RDG_EVENT_NAME("SomaFluidBreak"), Break, ERDGPassFlags::Copy | ERDGPassFlags::NeverCull, [Break](FRHICommandList& Cmd)
			{
				Cmd.CopyBufferRegion(Break->To->GetRHI(), 0, Break->From->GetRHI(), 0, 16);
			});
		};
		{
			// (what the chip spends on it is told by the engine's profiler: only of what is asked for in this scope, which has to be closed before the graph is carried out)
			RDG_EVENT_SCOPE_STAT(GraphBuilder, SomaFluid, "SomaFluid");
			// (all of it in one; or each part of each step by itself, for the profiler to tell them apart)
			if (bPartByPart && All[0]->Frame.Steps > 0)
			{
				for (int32 s = 0; s < All[0]->Frame.Steps; ++s)
				{
					for (int32 Part = 0; Part < FSomaFluidRun::NumParts; ++Part)
					{
						FSomaFluidPassParameters* Again = GraphBuilder.AllocParameters<FSomaFluidPassParameters>();
						*Again = Passes->Of[0];
						GraphBuilder.AddPass(RDG_EVENT_NAME("SomaFluidPart %s (%d)", FSomaFluidRun::PartName(Part), All[0]->Count), Again, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
							[Again, Of = All[0], s, Part](FRHIComputeCommandList& Cmd)
						{
							FSomaFluidTape Tape;
							Of->Steps(Tape, *Again, s, Part);
							FSomaFluidTape::Plays(Cmd, MakeArrayView(&Tape, 1));
						});
						Breaks();
					}
				}
			}
			else
			{
				GraphBuilder.AddPass(RDG_EVENT_NAME("SomaFluidSteps %s", *Named), Passes, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, [Passes, All](FRHIComputeCommandList& Cmd)
				{
					TArray<FSomaFluidTape, TInlineAllocator<SomaFluidMostBeside>> Tapes;
					for (int32 n = 0; n < All.Num(); ++n)
					{
						All[n]->Steps(Tapes.AddDefaulted_GetRef(), Passes->Of[n], INDEX_NONE, INDEX_NONE);
					}
					FSomaFluidTape::Plays(Cmd, Tapes);
				});
			}
		}
		// ---- What each is drawn as
		TArray<const FSomaFluidSetOut*, TInlineAllocator<SomaFluidMostBeside>> Shaped;
		FSomaFluidShapePassesParameters* const Shapings = GraphBuilder.AllocParameters<FSomaFluidShapePassesParameters>();
		for (FSomaFluidSetOut* Each : All)
		{
			if (Each->Frame.bShapes)
			{
				Each->Shapes(GraphBuilder, Shapings->Of[Shaped.Num()]);
				Shaped.Add(Each);
			}
		}
		if (Shaped.Num() > 0)
		{
			RDG_EVENT_SCOPE_STAT(GraphBuilder, SomaFluid, "SomaFluid");
			GraphBuilder.AddPass(RDG_EVENT_NAME("SomaFluidShape %s", *Named), Shapings, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, [Shaped](FRHIComputeCommandList& Cmd)
			{
				TArray<FSomaFluidTape, TInlineAllocator<SomaFluidMostBeside>> Tapes;
				for (const FSomaFluidSetOut* Each : Shaped)
				{
					Each->Shape(Tapes.AddDefaulted_GetRef());
				}
				FSomaFluidTape::Plays(Cmd, Tapes);
			});
		}
		// ---- The skins
		struct FAsked
		{
			FSomaFluidSetOut* Of = nullptr;
			int32 Index = 0;
		};
		TArray<FAsked> Asked;
		for (FSomaFluidSetOut* Each : All)
		{
			for (int32 Index = 0; Index < Each->Frame.Skins.Num(); ++Index)
			{
				if (Each->Makes(Index))
				{
					Asked.Add({ Each, Index });
				}
			}
		}
		for (int32 First = 0; First < Asked.Num(); First += SomaFluidMostBeside)
		{
			const int32 Num = FMath::Min(Asked.Num() - First, SomaFluidMostBeside);
			FSomaFluidSkinPassesParameters* const Skinnings = GraphBuilder.AllocParameters<FSomaFluidSkinPassesParameters>();
			TArray<FSomaFluidSetOut::FSkinOut>& Outs = *GraphBuilder.AllocObject<TArray<FSomaFluidSetOut::FSkinOut>>();
			Outs.SetNum(Num);
			for (int32 n = 0; n < Num; ++n)
			{
				Asked[First + n].Of->Skins(GraphBuilder, Asked[First + n].Index, Skinnings->Of[n], Outs[n]);
			}
			{
				RDG_EVENT_SCOPE_STAT(GraphBuilder, SomaFluid, "SomaFluid");
				for (int32 n = 0; bPartByPart && n < Num; ++n)
				{
					for (int32 Part = 0; Part < UE_ARRAY_COUNT(SomaFluidSkinParts); ++Part)
					{
						FSomaFluidSkinPassParameters* Again = GraphBuilder.AllocParameters<FSomaFluidSkinPassParameters>();
						*Again = Skinnings->Of[n];
						Breaks();
						GraphBuilder.AddPass(RDG_EVENT_NAME("SomaFluidPart %s (%d)", SomaFluidSkinParts[Part], All[0]->Count), Again, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
							[Again, &SkinBy = Outs[n].By, Part](FRHIComputeCommandList& Cmd)
						{
							FSomaFluidTape Tape;
							SomaFluidSkins(Tape, *Again, SkinBy, Part);
							FSomaFluidTape::Plays(Cmd, MakeArrayView(&Tape, 1));
						});
					}
				}
				if (!bPartByPart)
				{
					GraphBuilder.AddPass(RDG_EVENT_NAME("SomaFluidSkin %d", Num), Skinnings, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, [Skinnings, &Outs](FRHIComputeCommandList& Cmd)
					{
						TArray<FSomaFluidTape, TInlineAllocator<SomaFluidMostBeside>> Tapes;
						for (int32 n = 0; n < Outs.Num(); ++n)
						{
							SomaFluidSkins(Tapes.AddDefaulted_GetRef(), Skinnings->Of[n], Outs[n].By, INDEX_NONE);
						}
						FSomaFluidTape::Plays(Cmd, Tapes);
					});
				}
			}
			for (int32 n = 0; n < Num; ++n)
			{
				Asked[First + n].Of->SkinIsMade(GraphBuilder, Outs[n]);
			}
		}
		for (FSomaFluidSetOut* Each : All)
		{
			Each->Back(GraphBuilder);
		}
		GraphBuilder.Execute();
		// (only now is it sent)
		RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
	}
	const double At = FPlatformTime::Seconds();
	for (const TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>& Run : Runs)
	{
		Run->SentAt = At;
		Run->SentIn = (At - From) / double(Runs.Num());
		if (Run->Frame.bTimes)
		{
			UE::Tasks::Launch(UE_SOURCE_LOCATION, [Run]()
			{
				const auto IsDone = [](const FGPUFenceRHIRef& Fence) { return Fence->NumPendingWriteCommands.GetValue() == 0 && Fence->Poll(); };
				for (const double Until = Run->SentAt + 0.5; FPlatformTime::Seconds() < Until; FPlatformProcess::SleepNoStats(0.0001f))
				{
					if (Run->ClearAt == 0.0 && IsDone(Run->Before))
					{
						Run->ClearAt = FPlatformTime::Seconds();
					}
					if (IsDone(Run->Fence))
					{
						Run->ThereAt = FPlatformTime::Seconds();
						break;
					}
				}
			});
		}
	}
}

static TAutoConsoleVariable<int32> CVarSomaFluidGpuBeside(TEXT("soma.FluidGpuBeside"), 1,
	TEXT("Whether what several liquids want of the graphics chip in the same frame is worked out side by side there (1), in about the time of the one that takes longest, or one after the other (0). It comes to the same either way."), ECVF_Default);

/** What was sent and has not gone to the chip yet (FSomaFluidGpu::Goes). The game's thread's. */
static TArray<TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>> GSomaFluidWaiting;

TSharedPtr<FSomaFluidGpuRun, ESPMode::ThreadSafe> FSomaFluidGpu::Send(FSomaFluidGpuFrame& InFrame, FSomaFluidGpuSolids& InSolids, FSomaFluidGpuLiquid& InLiquid)
{
	check(IsInGameThread());
	const int32 Count = InLiquid.At.Num();
	if (!CanRun() || Count == 0 || InFrame.Steps < 0 || (InFrame.Steps == 0 && !InFrame.bShapes) || InFrame.Stuffs.Num() == 0 || InLiquid.Going.Num() != Count || InLiquid.Sheared.Num() != Count
		|| InLiquid.Carried.Num() != Count || InLiquid.CarriedOn.Num() != Count || InLiquid.TouchFaces.Num() != Count || InLiquid.TouchGoing.Num() != Count)
	{
		return nullptr;
	}
	if (InLiquid.AlsoFaces.Num() != 2 * Count || InLiquid.AlsoGoing.Num() != 2 * Count || InLiquid.PressHas.Num() != Count || InLiquid.PressDrive.Num() != 2 * Count || InLiquid.Crowding.Num() != Count)
	{
		return nullptr;
	}
	if (InFrame.NumPushed > 0 && (InLiquid.Leans.Num() != Count || InFrame.PushMasses.Num() != InFrame.Stuffs.Num() || InSolids.Parts.Num() == 0))
	{
		return nullptr;
	}
	if (InFrame.bStrands && (InLiquid.Strands.Num() != 3 * Count || InLiquid.Ran.Num() != Count))
	{
		return nullptr;
	}
	TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe> Run = MakeShared<FSomaFluidGpuRun, ESPMode::ThreadSafe>();
	Run->Frame = MoveTemp(InFrame);
	Run->Solids = MoveTemp(InSolids);
	Run->Liquid = MoveTemp(InLiquid);
	Run->AskedAt = FPlatformTime::Seconds();
	// (what it was given is held on to until all of this is done, and is read from where it is)
	GSomaFluidWaiting.Add(Run);
	if (CVarSomaFluidGpuBeside.GetValueOnGameThread() == 0 || Run->Frame.bPartByPart)
	{
		Goes();
	}
	return Run;
}

void FSomaFluidGpu::Goes()
{
	check(IsInGameThread());
	for (int32 First = 0; First < GSomaFluidWaiting.Num();)
	{
		// (one that is timed part by part goes alone)
		int32 Num = 1;
		while (Num < SomaFluidMostBeside && First + Num < GSomaFluidWaiting.Num() && !GSomaFluidWaiting[First]->Frame.bPartByPart && !GSomaFluidWaiting[First + Num]->Frame.bPartByPart)
		{
			++Num;
		}
		const TArray<TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>> Runs(&GSomaFluidWaiting[First], Num);
		ENQUEUE_RENDER_COMMAND(SomaFluidSteps)([Runs](FRHICommandListImmediate& RHICmdList) { SomaFluidSetsOut(RHICmdList, Runs); });
		for (const TSharedRef<FSomaFluidGpuRun, ESPMode::ThreadSafe>& Run : Runs)
		{
			Run->bGone = true;
			Run->Sent.BeginFence();
		}
		First += Num;
	}
	GSomaFluidWaiting.Reset();
}

bool FSomaFluidGpu::IsSent(FSomaFluidGpuRun& Run)
{
	check(IsInGameThread());
	Run.bSentOff = Run.bSentOff || (Run.bGone && Run.Sent.IsFenceComplete() && Run.Fence.IsValid() && Run.Back.Num() > 0);
	return Run.bSentOff;
}

bool FSomaFluidGpu::IsDone(const FSomaFluidGpuRun& Run)
{
	return Run.bWaitedFor || (Run.bSentOff && Run.Fence->NumPendingWriteCommands.GetValue() == 0 && Run.Fence->Poll());
}

void FSomaFluidGpu::Waits(FSomaFluidGpuRun& Run)
{
	check(IsInGameThread());
	if (Run.bWaitedFor)
	{
		return;
	}
	const double From = FPlatformTime::Seconds();
	Run.WantedAt = From;
	if (!Run.bGone)
	{
		Goes();
	}
	Run.Sent.Wait();
	if (!Run.Fence.IsValid() || Run.Back.Num() == 0)
	{
		return;
	}
	Run.bSentOff = true;
	// The chip says itself when they are there: asked from here, so that the drawing thread, which has gone on to draw
	// the frame they belong to, is not held up. (Where the chip is only told to get on with it by that thread, this
	// would never come: after a while it is asked for there. So it is with Vulkan on a processor of up to eight threads,
	// a handheld's among them, where the engine has no thread of its own that listens to the chip. If they were there
	// all along twice running, it is asked for there straight away from then on, or each frame would wait out the while.)
	static int32 Unheard = 0;
	const auto IsThere = [&Run]() { return IsDone(Run); };
	while (!IsThere() && Unheard < 2 && FPlatformTime::Seconds() - From < 2.0)
	{
		FPlatformProcess::SleepNoStats(0.0001f);
	}
	if (!IsThere())
	{
		const double Asked = FPlatformTime::Seconds();
		ENQUEUE_RENDER_COMMAND(SomaFluidWait)([&Run](FRHICommandListImmediate& RHICmdList)
		{
			RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
			Run.Fence->Wait(RHICmdList, RHICmdList.GetGPUMask());
		});
		FRenderCommandFence Waits;
		Waits.BeginFence();
		Waits.Wait();
		if (Unheard < 2)
		{
			Unheard = FPlatformTime::Seconds() - Asked < 0.05 ? Unheard + 1 : 0;
		}
	}
	else if (Unheard < 2)
	{
		Unheard = 0;
	}
	Run.bWaitedFor = true;
	Run.WaitedFor = FPlatformTime::Seconds() - From;
}

bool FSomaFluidGpu::Take(FSomaFluidGpuRun& Run, FSomaFluidGpuLeft& Left)
{
	const double From = FPlatformTime::Seconds();
	if (IsInGameThread())
	{
		Waits(Run);
	}
	if (!IsDone(Run))
	{
		return false;
	}
	Left = FSomaFluidGpuLeft();
	Left.SentIn = Run.SentIn;
	Left.AskedAt = Run.AskedAt;
	Left.SetOutAt = Run.SetOutAt;
	Left.SentAt = Run.SentAt;
	Left.ThereAt = Run.ThereAt > 0.0 ? Run.ThereAt.load() : FPlatformTime::Seconds();
	Left.ClearAt = Run.ClearAt > 0.0 ? Run.ClearAt.load() : Left.ThereAt;
	Left.WantedAt = Run.WantedAt > 0.0 ? Run.WantedAt : From;
	Left.WaitedFor = Run.WaitedFor;
	const int32 Count = Run.Liquid.At.Num(), Steps = Run.Frame.Steps;
	const int32 InSlices = FMath::DivideAndRoundUp(Count, 32) * 32 * FSomaFluidGpuLiquid::MostNear;
	int32 MostRounds = 0, MostPress = 0;
	const int32 RoundsAStep = SomaFluidRoundsAStep(Run.Frame, MostRounds, MostPress), AllRounds = FMath::Max(Steps, 1) * RoundsAStep;
	using namespace ESomaFluidArray;
	Left.SkinsSaid.SetNum(Run.Frame.Skins.Num());
	for (FSomaFluidGpuRun::FBack& One : Run.Back)
	{
		const auto Four = [&One, Count]() { return FSomaFluidGpuRun::See<FVector4f>(One, Count); };
		switch (One.Which)
		{
		case 1000 + ESomaFluidShaped::LieA: Left.Lies = Four(); break;
		case 1000 + ESomaFluidShaped::LieGoesA: Left.LiesGoing = Four(); break;
		case 1000 + ESomaFluidShaped::LieOnA: Left.LiesOn = FSomaFluidGpuRun::See<FIntVector2>(One, Count); break;
		case 1000 + ESomaFluidShaped::DeepA: Left.Deep = Four(); break;
		case 1000 + ESomaFluidShaped::BlobAt: Left.BlobAt = Four(); break;
		case 1000 + ESomaFluidShaped::BlobWide: Left.BlobWide = Four(); break;
		case 1000 + ESomaFluidShaped::BlobSkew: Left.BlobSkew = Four(); break;
		case 1000 + ESomaFluidShaped::LayerOn: Left.LayerOn = Four(); break;
		case 1000 + ESomaFluidShaped::LayerFaces: Left.LayerFaces = Four(); break;
		case 1000 + ESomaFluidShaped::LayerDeep: Left.LayerDeep = Four(); break;
		case AtNow: Left.At = Four(); break;
		case Going: Left.Going = Four(); break;
		case Sheared: Left.Sheared = Four(); break;
		case Carried: Left.Carried = Four(); break;
		case TouchFaces: Left.TouchFaces = Four(); break;
		case TouchGoing: Left.TouchGoing = Four(); break;
		case TouchPart: Left.TouchPart = FSomaFluidGpuRun::See<uint32>(One, Count); break;
		case Near: Left.Near = FSomaFluidGpuRun::See<uint32>(One, InSlices); break;
		case NearNum: Left.NearNum = FSomaFluidGpuRun::See<uint32>(One, Count); break;
		case Crowding: Left.Crowding = FSomaFluidGpuRun::See<FVector2f>(One, Count); break;
		case WasGoing: Left.WasGoing = Four(); break;
		case AlsoFaces: Left.AlsoFaces = FSomaFluidGpuRun::See<FVector4f>(One, 2 * Count); break;
		case AlsoGoing: Left.AlsoGoing = FSomaFluidGpuRun::See<FVector4f>(One, 2 * Count); break;
		case PressHas: Left.PressHas = FSomaFluidGpuRun::See<FVector2f>(One, Count); break;
		case PressDrive: Left.PressDrive = FSomaFluidGpuRun::See<FVector4f>(One, 2 * Count); break;
		case Ran: Left.Ran = Four(); break;
		case Strands: Left.Strands = FSomaFluidGpuRun::See<FVector4f>(One, 3 * Count); break;
		case LeansA: Left.Leans = FSomaFluidGpuRun::See<FVector2f>(One, Count); break;
		case PushSums:
		{
			const TConstArrayView<uint32> Said = FSomaFluidGpuRun::See<uint32>(One, 2 * 7 * Run.Frame.NumPushed);
			const FVector3f& Per = Run.Frame.PushPer;
			Left.Pushed.SetNumUninitialized(Said.Num() / 2);
			for (int32 n = 0; n < Left.Pushed.Num(); ++n)
			{
				const int32 Which = n % 7;
				Left.Pushed[n] = double(int64(uint64(Said[2 * n]) | (uint64(Said[2 * n + 1]) << 32))) / double(Which < 3 ? Per.X : Which < 6 ? Per.Y : Per.Z);
			}
			break;
		}
		case ESomaFluidArray::Rounds:
		{
			// (two places a round)
			const TConstArrayView<FVector4f> Said = FSomaFluidGpuRun::See<FVector4f>(One, 2 * AllRounds);
			const auto Went = [&Said, &Left](int32 First, int32 Most, int32& OutMost, int32& OutAll)
			{
				int32 Gone = 0;
				while (Gone < Most && Said[2 * (First + Gone)].Z <= 0.f)
				{
					++Gone;
				}
				OutMost = FMath::Max(OutMost, Gone);
				OutAll += Gone;
				Left.PressSteady += Gone > 0 && Said[2 * (First + Gone) - 1].Y > 0.f ? 1 : 0;
			};
			for (int32 Each = 0; Each < Steps && Said.Num() == 2 * AllRounds; ++Each)
			{
				const int32 First = Each * RoundsAStep;
				Went(First, MostPress, Left.MostPressRoundsUsed, Left.PressRoundsUsed);
				Went(First + MostPress + 1, MostRounds, Left.MostRoundsUsed, Left.RoundsUsed);
				Went(First + MostPress + 1 + MostRounds + 1, MostPress, Left.MostPressRoundsUsed, Left.PressRoundsUsed);
			}
			break;
		}
		default:
			if (Left.SkinsSaid.IsValidIndex(One.Which - 2000))
			{
				const TConstArrayView<uint32> Said = FSomaFluidGpuRun::See<uint32>(One, 8);
				if (Said.Num() == 8)
				{
					FSomaFluidGpuSkinSaid& Skin = Left.SkinsSaid[One.Which - 2000];
					Skin.Blocks = Said[0];
					Skin.Pairs = Said[1];
					Skin.Corners = Said[2];
					Skin.Squares = Said[3];
					Skin.bShort = (Said[4] & 1u) != 0;
					Skin.bFar = (Said[4] & 2u) != 0;
				}
			}
			break;
		}
	}
	return Left.At.Num() == Count;
}
