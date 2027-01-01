#include "SomaFluidComponent.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Async/ParallelFor.h"
#include "Camera/PlayerCameraManager.h"
#include "ConvexVolume.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/OverlapResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProceduralMeshComponent.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "GameFramework/Character.h"
#include "SomaFluidHolds.h"
#include "SomaFluidPointGrid.h"
#include "SomaFluidState.h"
#include "SomaFluidSurfaceComponent.h"
#include "SomaFluidVeins.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquidLog.h"
#include "SomaLiquidPipelines.h"
#include "SomaLiquids.h"
#include "SomaMeltShape.h"
#include "Templates/Greater.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "SomaWetCoat.h"
#include "SomaWetMapGpu.h"
#include "DynamicRHI.h"
#include "RenderUtils.h"
#include "RenderTimer.h"
#include "SceneView.h"
#include "Templates/Greater.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"

#include <algorithm>
#include <atomic>
#if PLATFORM_APPLE
#include <time.h>
#endif

static TAutoConsoleVariable<int32> CVarSomaFluidTrace(TEXT("soma.FluidTrace"), 0,
	TEXT("1: the world's loose liquid writes once a second how much of it there is, where it lies and what its work took (LogSomaLiquid, 'fluid t=')."));

static TAutoConsoleVariable<int32> CVarSomaFluidBeads(TEXT("soma.FluidBeads"), 0,
	TEXT("How the world's loose liquid is drawn. 0: one smooth skin over each liquid. 1: a bead for each particle, for looking at the simulation itself. 2: both."));

static TAutoConsoleVariable<int32> CVarSomaFluidEven(
	TEXT("soma.FluidEven"),
	1,
	TEXT("1 (as it comes): loose liquid that lies on something is drawn at its thickness evened out over the particles round each place. 0: at what the particles' volumes add up to there, which shows how they happen to lie."));

static TAutoConsoleVariable<int32> CVarSomaFluidRoom(TEXT("soma.FluidRoom"), 1,
	TEXT("Which of a body's skin, of what it wears and of a drawn cloth the loose liquid looks at. 1: what is near any of its particles, and what none is near is not asked for. 0: all that is in one box round all of the liquid (for comparing: it is the same liquid, and costs more). 2: as 0, and soma.FluidTrace says what would have been missed with 1 (fault finding)."));

/** Places between a skin's vertices are for where those lie further apart than so many times what a point of it speaks for. */
static constexpr float SomaFluidApart = 1.15f;

static TAutoConsoleVariable<float> CVarSomaFluidSpeaks(TEXT("soma.FluidSpeaks"), 0.35f,
	TEXT("Where the points of a skin, of something worn or of a drawn surface lie closer together than a liquid can tell apart, a few of them speak for all: of those that face about the same way no two within so much of a point's reach (which is two of the liquid's spacings). A skin's are chosen as a liquid first comes to it, a drawn surface's again whenever this changes. 0, at any time: all of them speak, as until 2026-12-25 (for comparing: it costs the graphics chip more, the coarser the liquid is)."));

static TAutoConsoleVariable<int32> CVarSomaFluidUnder(TEXT("soma.FluidUnder"), 1,
	TEXT("What a drawn surface or a skin has under another surface that is solid to the loose liquid (the skin under a cloth, a cloth's own points where the skin is drawn as the cloth). 1: no solid itself, for the liquid never comes to it. 0: solid as well."));

static TAutoConsoleVariable<int32> CVarSomaFluidTogether(TEXT("soma.FluidTogether"), 1,
	TEXT("Where several components have loose liquid whose steps are on the graphics chip. 1: the first of them to tick in a frame has what is solid to each of them found, side by side on several threads. 0: each finds that for itself as it ticks, one after the other (for comparing: it comes to the same)."));

static TAutoConsoleVariable<int32> CVarSomaFluidBeside(TEXT("soma.FluidBeside"), 1,
	TEXT("Of a liquid whose steps are on the graphics chip. 1: what stands in the level is looked for along with the skins near it, what is solid is sorted and packed for the chip on other threads while the game's goes on, and skins that are only drawn (nobody waits for them) are begun when all that is solid has been found. 0: the game's thread waits for each of these before the next, and all skins are begun as soon as they are noted (for comparing: it comes to the same, to the last bit)."));

static TAutoConsoleVariable<int32> CVarSomaFluidFilmBeside(TEXT("soma.FluidFilmBeside"), 1,
	TEXT("1: where all of a skin is, for the film that a liquid leaves on it to be painted, is worked out on another thread while the game's goes on, and the drawing thread waits for it. 0: on the game's thread. The film is the same with either."));

static TAutoConsoleVariable<int32> CVarSomaFluidTakesBeside(TEXT("soma.FluidTakesBeside"), 1,
	TEXT("With soma.FluidBeside. 1: each liquid takes over what the graphics chip has left of its last steps as soon as it has gathered what is solid to the next ones, while others are gathering still, if the chip has done them by then; the rest of them take it over side by side afterwards. 0: one liquid after the other, on the game's thread, once all have gathered. The liquid is the same with either."));

static TAutoConsoleVariable<int32> CVarSomaFluidSkinWaits(TEXT("soma.FluidSkinWaits"), -1,
	TEXT("Whether the game's thread waits for this frame's skin of a body that loose liquid is on, and for what the body wears there. -1: as each component of the liquid's says (bWaitsForSkin). 1: it waits. 0: it goes by the last frame's, taken along by the bones. 2: as 0, and soma.FluidTrace says how far off that was (fault finding)."));

static TAutoConsoleVariable<int32> CVarSomaFluidParts(
	TEXT("soma.FluidParts"),
	0,
	TEXT("For looking at how the loose liquid's skin is made. 1: only the liquid that lies on something (the layers); 2: only the liquid in the air; else both."));

/** soma.Liquid: lists the world's liquids, or changes a number of one while the game runs. */
static void SomaFluidLiquidCommand(const TArray<FString>& Args, UWorld* World)
{
	USomaFluidComponent* Fluid = USomaFluidComponent::Of(World, false);
	if (!Fluid)
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("soma.Liquid: this world has no loose liquid yet"));
		return;
	}
	if (Args.Num() < 3)
	{
		for (int32 i = 0; i < Fluid->GetNumLiquids(); ++i)
		{
			FSomaLiquid Is;
			Fluid->GetLiquid(i, Is);
			const FSomaLiquidBehaviour& B = Is.Behaviour;
			UE_LOG(LogSomaLiquid, Display, TEXT("soma.Liquid: %d %s: Viscosity %.3g, Coheres %.2f, Clings %.2f, Drags %.1f, Pins %.0f, Wets %.2f, Stays %.2f, Density %.2f, Hits %.2f, Slips %.2f, Sticks %.3f; Iridescence %.2f; in the cold: Freezes %.2f, Hardens %.2f, SlipsCold %.2f"),
				i, *Is.Name.ToString(), B.Viscosity, B.Coheres, B.Clings, B.Drags, B.Pins, B.Wets, B.Stays, B.Density, B.Hits, B.Slips, B.Sticks, Is.Look.Iridescence, B.Freezes, B.Hardens, B.SlipsCold);
			if (B.Springs > 0.f)
			{
				UE_LOG(LogSomaLiquid, Display, TEXT("soma.Liquid: %d %s springs back: Springs %.0f, Remembers %.2f, Stretches %.1f, Tears %.1f, Knits %.2f"),
					i, *Is.Name.ToString(), B.Springs, B.Remembers, B.Stretches, B.Tears, B.Knits);
			}
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("soma.Liquid <name or number> <field> <value>: sets a number of that liquid's behaviour or look (USomaLiquids::SetByName; a colour as r/g/b; Tint <r/g/b> for a look in another colour)"));
		return;
	}
	const int32 Which = Args[0].IsNumeric() ? FCString::Atoi(*Args[0]) : Fluid->FindLiquid(FName(*Args[0]));
	FSomaLiquid Is;
	if (!Fluid->GetLiquid(Which, Is))
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("soma.Liquid: no liquid '%s' (soma.Liquid alone lists them)"), *Args[0]);
		return;
	}
	if (!USomaLiquids::SetByName(Is, Args[1], Args[2]))
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("soma.Liquid: a liquid has no number '%s', or '%s' is no value for it"), *Args[1], *Args[2]);
		return;
	}
	Fluid->SetLiquid(Which, Is);
	UE_LOG(LogSomaLiquid, Display, TEXT("soma.Liquid: %d %s: %s is %s"), Which, *Is.Name.ToString(), *Args[1], *Args[2]);
}

static FAutoConsoleCommandWithWorldAndArgs CmdSomaFluidLiquid(
	TEXT("soma.Liquid"),
	TEXT("soma.Liquid: lists the liquids of the world's loose liquid. soma.Liquid <name or number> <field> <value>: changes a number of one while the game runs, for all of it that is out."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SomaFluidLiquidCommand));

/** soma.LiquidThrows. */
static void SomaFluidThrowsCommand(const TArray<FString>& Args, UWorld* World)
{
	const APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	const APlayerCameraManager* Camera = Player ? Player->PlayerCameraManager.Get() : nullptr;
	FSomaLiquid Is;
	if (!Camera || !USomaLiquids::PresetByName(Args.Num() > 0 ? Args[0] : FString(TEXT("Honey")), Is))
	{
		UE_LOG(LogSomaLiquid, Display, TEXT("soma.LiquidThrows: %s"), Camera ? *FString::Printf(TEXT("there is no liquid '%s'"), *Args[0]) : TEXT("nobody looks at it"));
		return;
	}
	const auto Told = [&Args](int32 Which, double Else) { return Args.IsValidIndex(Which) ? FCString::Atod(*Args[Which]) : Else; };
	const double Far = Told(1, 400.0);
	const FRotationMatrix Eye(Camera->GetCameraRotation());
	const FVector Right = Eye.GetUnitAxis(EAxis::Y);
	const FVector From = Camera->GetCameraLocation() + Eye.GetUnitAxis(EAxis::X) * Far - Right * (0.45 * Far) + FVector(0.0, 0.0, 0.04 * Far);
	if (USomaFluidComponent* Fluid = USomaFluidComponent::Of(World))
	{
		Fluid->Throw(Fluid->AddLiquidOf(Is), From, (Right + FVector(0.0, 0.0, 0.12)).GetSafeNormal() * Told(2, 1200.0), float(Told(3, 1000.0)));
	}
}

static FAutoConsoleCommandWithWorldAndArgs CmdSomaFluidThrows(
	TEXT("soma.LiquidThrows"),
	TEXT("soma.LiquidThrows <liquid> <cm ahead> <cm a second> <cm3>: throws an orb of a liquid (Honey, Water, Oil, Pearl, Glue, ...) across the picture from left to right, to look at it (400 cm ahead, 1200 cm a second, 1000 cm3)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SomaFluidThrowsCommand));

static TAutoConsoleVariable<int32> CVarSomaFluidGpu(TEXT("soma.FluidGpu"), 1,
	TEXT("Where the loose liquid's steps are taken. 1: on the graphics chip, and where there is none that can (nothing is drawn, no shader model 6) on the processor. 0: on the processor, the same step, some five to ten times slower."));
static TAutoConsoleVariable<int32> CVarSomaFluidGpuWaits(TEXT("soma.FluidGpuWaits"), 0,
	TEXT("With soma.FluidGpu 1 and soma.FluidGpuSkin 1. 0: the game sends the loose liquid's steps to the graphics chip and goes on with its frame; the chip does them and draws that frame's liquid from them, and what they leave is taken up at the next frame: what the liquid wets, sticks and slips on is then a frame behind what is drawn of it. 1: the game stands still in the frame until they are done (for comparing: the chip has the last frame to draw first, so that costs most of a frame)."));
static TAutoConsoleVariable<int32> CVarSomaFluidGpuSkin(TEXT("soma.FluidGpuSkin"), 1,
	TEXT("With soma.FluidGpu 1. 1: the loose liquid's skin is made on the graphics chip too, and drawn from there. 0: it is made on the processor, of what the chip has shaped (for comparing)."));
static TAutoConsoleVariable<int32> CVarSomaFluidAway(TEXT("soma.FluidAway"), 1,
	TEXT("Loose liquid that nobody sees and nothing is near is put away and costs nothing (USomaFluidComponent::bRestsUnseen). 0: none is, nor any that lies still in sight. 1: as each component says. 2: the same as if no player ever saw any of it, for tests in which nothing is drawn."));
static TAutoConsoleVariable<int32> CVarSomaFluidStill(TEXT("soma.FluidStill"), 1,
	TEXT("Loose liquid that lies still in sight is only drawn, and not worked out until something comes to it (USomaFluidComponent::bRestsSeen). 0: all that is in sight is worked out. 1: as each component says."));

static TAutoConsoleVariable<int32> CVarSomaFluidSkinUnseen(TEXT("soma.FluidSkinUnseen"), 0,
	TEXT("0: loose liquid that is in no player's sight keeps the skin it has, but for one frame in sixteen, and so does what has been behind something for a quarter of a second, but for one in four; and where nothing is ever drawn (a server, a test with -nullrhi) it has none. 1: a new one is made each frame all the same (for comparing, and for tests that look at it)."));

/** Whether anybody can ever see what is drawn of it: not where the game has no renderer, unless a test asks for the picture all the same. Nothing but the picture goes by what is left out then. */
static bool SomaFluidShows()
{
	return FApp::CanEverRender() || CVarSomaFluidSkinUnseen.GetValueOnGameThread() != 0;
}

static TAutoConsoleVariable<int32> CVarSomaFluidGpuCheck(TEXT("soma.FluidGpuCheck"), 0,
	TEXT("Fault finding. Above 0: every so many frames one step of the loose liquid is taken both on the processor and on the graphics chip from the same liquid, and how far apart they come out is written to the log ('fluid check:')."));
static TAutoConsoleVariable<int32> CVarSomaFluidGpuParts(TEXT("soma.FluidGpuParts"), 0,
	TEXT("Fault finding. 1: each part of the loose liquid's steps on the graphics chip is asked for by itself, so that ProfileGPU tells what each takes (it takes somewhat longer on the whole)."));
static TAutoConsoleVariable<int32> CVarSomaFluidMostSteps(TEXT("soma.FluidMostSteps"), 0,
	TEXT("The most steps the loose liquid takes in a frame, whatever its component says (USomaFluidComponent::MostSteps). 0: as that says."));
static TAutoConsoleVariable<float> CVarSomaFluidMayBeQuick(TEXT("soma.FluidMayBeQuick"), -1.f,
	TEXT("While no more than so large a share of the loose liquid would go further than four of its particles are wide in one step, all of it takes no more than slow liquid does, whatever its component says (USomaFluidComponent::MayBeQuick). 0: the quickest decides. Under 0: as that says."));
static TAutoConsoleVariable<float> CVarSomaFluidMayLag(TEXT("soma.FluidMayLag"), -1.f,
	TEXT("By so large a share of a long frame slow loose liquid falls behind rather than take one step more in it, whatever its component says (USomaFluidComponent::MayLag). 0: it takes the step. -1: as the component says."));
static TAutoConsoleVariable<int32> CVarSomaFluidGpuTimes(TEXT("soma.FluidGpuTimes"), 0,
	TEXT("Fault finding. 1: with soma.FluidTrace, when the loose liquid's work for the graphics chip is sent, begun and done is written to the log once a second (a task looks every tenth of a millisecond)."));
static TAutoConsoleVariable<float> CVarSomaFluidStepRate(TEXT("soma.FluidStepRate"), 0.f,
	TEXT("For trying the loose liquid at other step lengths. Above 0: so many steps a second at the least, sixteen to a frame at the most (0: no step longer than a particle takes to fall half its own width from rest, and no more of them in a frame than USomaFluidComponent::MostSteps)."));

static TAutoConsoleVariable<float> CVarSomaFluidCell(TEXT("soma.FluidCell"), 1.f,
	TEXT("How fine the skin of the loose liquid is worked out: the size of a cell of its grid, as a share of the particles' spacing (0.25 to 2). At 0.75 it has about twice the triangles, and looks no better for it."));
static TAutoConsoleVariable<int32> CVarSomaFluidFilmCrosses(
	TEXT("soma.FluidFilmCrosses"), 1,
	TEXT("Whether the film that liquid leaves goes on from one mesh of somebody's skin to the next, as from the neck to a head that is a mesh of its own. 0: each is wetted by what lies on it alone, and the film ends in a line where they meet."));
float SomaFluidCellOf(float SkinCell, float Spacing)
{
	return FMath::Clamp(SkinCell * CVarSomaFluidCell.GetValueOnGameThread(), 0.25f, 2.f) * FMath::Max(Spacing, 0.02f);
}

const FName USomaFluidComponent::LiesOnTag(TEXT("SomaLiquidLiesOn"));
const FName USomaFluidComponent::PoursThroughTag(TEXT("SomaLiquidPoursThrough"));

void SomaFluidUnwet(FSomaFluidSkinned& Each, const void* Who, bool bButShared)
{
	Each.Tack.Reset();
	Each.Fresh.Reset();
	if (Each.Owner.IsValid())
	{
		Each.Owner->Unwets();
	}
	Each.WetKind.Reset();
	Each.Kinds.Reset();
	if (Each.Map.IsValid())
	{
		Each.Map->Dry(Who, INDEX_NONE, bButShared);
	}
	if (USkinnedMeshComponent* Mesh = Each.bOwn ? Each.Mesh.Get() : nullptr)
	{
		SomaWetCoat::Forget(Mesh, Who);
	}
	Each.Shown = 0.f;
	Each.Wet.Reset();
	Each.NumWet = 0;
	Each.WetBy = INDEX_NONE;
	Each.Washed.Reset();
	Each.bWashDue = false;
	Each.Drying = 0.f;
}

void FSomaFluidMarks::Find(const FSomaFluidSolver& Sim, const FSomaFluidSolids& Solids, uint32 Frame)
{
	const int32 Count = Sim.Num(), InEach = 256, NumBatches = (Count + InEach - 1) / InEach;
	// (a point is wet all through within a particle's own width of the place under the particle, and less and less
	// out to three spacings from it: the wet look then ends in a soft edge, not along the lines of the skin's mesh)
	const float Lies = Sim.Stands() + 0.5f * Sim.Spacing, Covers = 1.1f * Sim.Spacing, Wets = SomaFluidFilm::WetsTo * Sim.Spacing;
	// (which points lie round each is looked for of a third of the particles a frame, which is enough to know what is wet; and of
	// no more than some four thousand of them, so that a great deal of liquid takes no longer for it)
	const uint32 Every = uint32(FMath::Max(3, FMath::DivideAndRoundUp(Count, 4000)));
	if (Batches.Num() < NumBatches)
	{
		Batches.SetNum(NumBatches);
		Feet.SetNum(NumBatches);
	}
	Counted.SetNumUninitialized(NumBatches, EAllowShrinking::No);
	Misses.Init(0, NumBatches);
	TArray<int32, TInlineAllocator<32>> Checks;
	for (int32 c = 0; c < Solids.NumClouds; ++c)
	{
		if (Solids.Clouds[c].Missed.Num() > 0)
		{
			Checks.Add(c);
		}
	}
	const bool bPaths = Sim.CarriedBy.Num() == Count && Sim.LastDt > 0.f;
	// (Somebody's skin may be of several meshes. What lies on the one by where they meet lies on the other as much, and wets that too: as if they were one.)
	TArray<TArray<int32, TInlineAllocator<4>>, TInlineAllocator<32>> Besides;
	Besides.SetNum(Solids.NumClouds);
	for (int32 c = 0; c < Solids.NumClouds; ++c)
	{
		for (int32 o = 0; Solids.Clouds[c].Body != INDEX_NONE && o < Solids.NumClouds; ++o)
		{
			if (o != c && Solids.Clouds[o].Body == Solids.Clouds[c].Body && Solids.Clouds[o].At.Num() > 0)
			{
				Besides[c].Add(o);
			}
		}
	}
	ParallelFor(TEXT("SomaFluidMarks"), NumBatches, 1, [this, &Sim, &Solids, &Checks, &Besides, Frame, Count, InEach, Lies, Covers, Wets, bPaths, Every](int32 b)
	{
		FBatch& Its = Batches[b];
		for (TArray<FHit>& Hits : Its.Hits)
		{
			Hits.Reset();
		}
		Its.Came.Reset();
		uint32 Nth = 0;
		TArray<FFoot>& Treads = Feet[b];
		Treads.Reset();
		FIntVector Counts(0, 0, 0);
		for (int32 i = b * InEach; i < FMath::Min((b + 1) * InEach, Count); ++i)
		{
			const FSomaFluidTouch& Touch = Sim.Touches[i];
			for (const int32 c : Checks)
			{
				bool bMisses = false;
				const FSomaFluidSolids::FCloud& Cloud = Solids.Clouds[c];
				const auto Checked = [&Cloud, &bMisses](int32 Point, float) { bMisses |= Cloud.Missed[Point] != 0; };
				Solids.EachNear(c, Sim.At[i], Cloud.Covers, Checked);
				if (c == Touch.Solid && Touch.Distance <= Lies)
				{
					Solids.EachNear(c, Sim.At[i] - Touch.Faces * Touch.Distance, Wets, Checked);
				}
				if (bMisses)
				{
					++Misses[b];
					break;
				}
			}
			if (Touch.Solid == INDEX_NONE || Touch.Distance > Lies)
			{
				++Counts.Z;
				continue;
			}
			if (!Solids.IsCloud(Touch.Solid))
			{
				++Counts.Y;
				continue;
			}
			++Counts.X;
			const int32 Tag = Solids.Clouds[Touch.Solid].Tag;
			const uint8 Liquid = Sim.Kind[i];
			if (Tag != INDEX_NONE)
			{
				const FVector3f Foot = Sim.At[i] - Touch.Faces * Touch.Distance;
				Treads.Add({ Foot, Touch.Faces, 1.f, Liquid });
				// (What runs down skin fast is further on from one frame to the next than it is wide: it wets all the way
				// it has gone since, and not a dot here and a dot there. Places along that way, each for its own length
				// of it: a row of them wets as one place does, and no wider.)
				if (bPaths && Sim.CarriedBy[i] != 0)
				{
					FVector3f Way = (Sim.Going[i] - Touch.Going) * Sim.LastDt;
					Way -= Touch.Faces * (Way | Touch.Faces);
					const float Long = Way.Size();
					const int32 Lengths = FMath::Min(FMath::CeilToInt32(Long / (1.3f * Sim.Spacing)), 24);
					for (int32 k = 1; k < Lengths; ++k)
					{
						Treads.Add({ Foot - Way * (float(k) / float(Lengths)), Touch.Faces, FMath::Min(0.5f * Long / (float(Lengths) * Sim.Spacing), 1.f), Liquid });
					}
				}
			}
			// (every point of the surface under the particle, as far round as the particle lies on it)
			if (Tag == INDEX_NONE || (uint32(i) + Frame) % Every != 0)
			{
				continue;
			}
			const FVector3f Foot = Sim.At[i] - Touch.Faces * Touch.Distance;
			// (What is the same for all the points of one cloud is looked up once, and what is known of them all is put down once: with a great deal of liquid there are a hundred thousand of them a frame.)
			const auto WetsOf = [&Its, &Solids, &Nth, &Foot, Liquid, Covers, Wets](int32 Cloud, const auto& Takes)
			{
				const TArray<int32>& VertexOf = Solids.Clouds[Cloud].Vertex;
				const int32* const Vertices = VertexOf.GetData();
				const int32 NumVertices = VertexOf.Num();
				int32 Last = INDEX_NONE;
				bool bSquare = false;
				Solids.EachNear(Cloud, Foot, Wets, [&](int32 Point, float OffSquared)
				{
					const int32 Vertex = Point < NumVertices ? Vertices[Point] : INDEX_NONE;
					if (Vertex < 0 || !Takes(Point, OffSquared))
					{
						return;
					}
					TArray<FHit>& Hits = Its.Hits[ShareOf(Vertex)];
					const int32 New = Hits.AddUninitialized();
					FHit& One = Hits.GetData()[New];
					One.Cloud = Cloud;
					One.Vertex = Vertex;
					One.Much = 1.f - FMath::SmoothStep(0.33f * Wets, Wets, FMath::Sqrt(OffSquared));
					One.Nth = Nth++;
					One.bCovers = OffSquared < Covers * Covers;
					One.Liquid = Liquid;
					Last = FMath::Max(Last, Vertex);
					bSquare = bSquare || One.Much > 0.5f;
				});
				if (Last != INDEX_NONE)
				{
					FCame* Came = Its.Came.FindByPredicate([Cloud, Liquid](const FCame& Each) { return Each.Cloud == Cloud && Each.Liquid == Liquid; });
					Came = Came ? Came : &Its.Came.Add_GetRef({ Cloud, Last, Liquid, false });
					Came->Last = FMath::Max(Came->Last, Last);
					Came->bSquare = Came->bSquare || bSquare;
				}
			};
			WetsOf(Touch.Solid, [](int32, float) { return true; });
			for (const int32 c : Besides[Touch.Solid])
			{
				// (where the skin goes on, bent no more than a neck is: not what lies over it or under it there)
				const FSomaFluidSolids::FCloud& Other = Solids.Clouds[c];
				if (Other.bSorted && Other.Bounds.ComputeSquaredDistanceToPoint(Foot) < Wets * Wets)
				{
					WetsOf(c, [&Touch, &Foot, Faces = Other.Faces.GetData(), Places = Other.At.GetData(), Level = 0.3f * Sim.Spacing](int32 Point, float OffSquared)
					{
						return (Faces[Point] | Touch.Faces) > 0.1f && FMath::Abs((Places[Point] - Foot) | Touch.Faces) < Level + 0.125f * OffSquared;
					});
				}
			}
		}
		Counted[b] = Counts;
	});
	Used = NumBatches;
	OnBodies = OnThings = InAir = 0;
	for (int32 b = 0; b < NumBatches; ++b)
	{
		OnBodies += Counted[b].X;
		OnThings += Counted[b].Y;
		InAir += Counted[b].Z;
		Missed += Misses[b];
	}
	Missed += Sought.exchange(0, std::memory_order_relaxed);
	bFound = true;
}

void SomaFluidSkinMesh(const FSomaFluidSurface& Surface, FSomaFluidSurfaceMesh& Mesh)
{
	const int32 Has = Surface.Corners.Num();
	Mesh.Vertices.SetNumUninitialized(Has);
	FDynamicMeshVertex* Out = Mesh.Vertices.GetData();
	const FVector3f* Where = Surface.Corners.GetData();
	const FVector3f* Faces = Surface.Facing.GetData();
	const float* Deep = Surface.Behind.GetData();
	const float* Solid = Surface.Backed.GetData();
	const float* Looks = Surface.CornerLooks.Num() == Has * FSomaFluidSurface::MostLooks ? Surface.CornerLooks.GetData() : nullptr;
	const FVector2f* Veins = Surface.CornerVeins.Num() == Has ? Surface.CornerVeins.GetData() : nullptr;
	const FVector4f* Cuts = Surface.CornerCuts.Num() == Has ? Surface.CornerCuts.GetData() : nullptr;
	const FVector2f* Cold = Surface.CornerCold.Num() == Has ? Surface.CornerCold.GetData() : nullptr;
	const int32 Last = Looks ? 1 + FSomaFluidSurface::MostLooks / 2 : 1, Cut = Veins ? Last + 1 : Last;
	Mesh.Coordinates = Cuts ? Cut + 2 : Cut;
	ParallelFor(TEXT("SomaFluidSkinVertices"), Has, 4096, [Out, Where, Faces, Deep, Solid, Looks, Veins, Cuts, Cold, Last, Cut](int32 v)
	{
		const FVector3f Normal = Faces[v];
		// (something at right angles to the way it faces, for its material's sake)
		const FVector3f Along = (FMath::Abs(Normal.Z) < 0.9f ? FVector3f(-Normal.Y, Normal.X, 0.f) : FVector3f(0.f, -Normal.Z, Normal.Y)).GetSafeNormal(1.e-8f, FVector3f::ForwardVector);
		FDynamicMeshVertex& To = Out[v];
		To.Position = Where[v];
		// (for its material: how much liquid is behind the point, in cm, and whether a solid is behind that)
		To.TextureCoordinate[0] = FVector2f(Deep[v], Solid[v]);
		if (Looks)
		{
			// (and how much of it looks as each of the liquids does)
			for (int32 n = 0; n < FSomaFluidSurface::MostLooks / 2; ++n)
			{
				To.TextureCoordinate[1 + n] = FVector2f(Looks[v * FSomaFluidSurface::MostLooks + 2 * n], Looks[v * FSomaFluidSurface::MostLooks + 2 * n + 1]);
			}
		}
		if (Veins)
		{
			// (and where the point lies among the liquid's veins)
			To.TextureCoordinate[Last] = Veins[v];
		}
		if (Cuts)
		{
			// (and where it was in what the liquid was cut out of)
			To.TextureCoordinate[Cut] = FVector2f(Cuts[v].X, Cuts[v].Y);
			To.TextureCoordinate[Cut + 1] = FVector2f(Cuts[v].Z, Cuts[v].W);
		}
		To.TangentX = FPackedNormal(Along);
		To.TangentZ = FPackedNormal(Normal);
		To.TangentZ.Vector.W = 127;
		// (white; red the less the colder it is there, and green the less the further it is set solid: SkinLooksCS has the same)
		To.Color = Cold ? FColor(uint8(255 - FMath::RoundToInt32(255.f * Cold[v].X)), uint8(255 - FMath::RoundToInt32(255.f * Cold[v].Y)), 255) : FColor::White;
	});
	Mesh.Indices = Surface.Indices;
}

void FSomaFluidWhere::Find(const TArray<FVector3f>& At, const TArray<FBox3f>& Also)
{
	const int32 Particles = At.Num();
	TArray<FBox3f, TInlineAllocator<64>> Each;
	Each.Init(FBox3f(ForceInit), SomaFluidRuns(Particles));
	SomaFluidInRuns(TEXT("SomaFluidRound"), Particles, [&At, &Each](int32 Which, int32 First, int32 End)
	{
		FVector3f Least = At[First], Most = At[First];
		for (int32 i = First + 1; i < End; ++i)
		{
			Least = Least.ComponentMin(At[i]);
			Most = Most.ComponentMax(At[i]);
		}
		Each[Which] = FBox3f(Least, Most);
	});
	Round = FBox3f(ForceInit);
	for (const FBox3f& One : Each)
	{
		Round += One;
	}
	for (const FBox3f& One : Also)
	{
		Round += One;
	}
	Num = FIntVector::ZeroValue;
	if (!Round.IsValid)
	{
		return;
	}
	Low = Round.Min;
	const FVector3f Size = Round.GetSize();
	Cell = 50.f;
	while ((Size.X / Cell + 1.f) * (Size.Y / Cell + 1.f) * (Size.Z / Cell + 1.f) > 60000.f)
	{
		Cell *= 1.25f;
	}
	Over = 1.f / Cell;
	Num = FIntVector(FMath::FloorToInt32(Size.X * Over) + 1, FMath::FloorToInt32(Size.Y * Over) + 1, FMath::FloorToInt32(Size.Z * Over) + 1);
	Has.Reset();
	Has.SetNumZeroed(Num.X * Num.Y * Num.Z);
	SomaFluidInRuns(TEXT("SomaFluidWhere"), Particles, [this, &At](int32 Which, int32 First, int32 End)
	{
		int32 Last = INDEX_NONE;
		for (int32 i = First; i < End; ++i)
		{
			const FVector3f In = (At[i] - Low) * Over;
			const int32 Here = (FMath::Clamp(FMath::FloorToInt32(In.Z), 0, Num.Z - 1) * Num.Y + FMath::Clamp(FMath::FloorToInt32(In.Y), 0, Num.Y - 1)) * Num.X + FMath::Clamp(FMath::FloorToInt32(In.X), 0, Num.X - 1);
			if (Here != Last)
			{
				// (many threads may write the same one at the same time, each the same)
				FPlatformAtomics::AtomicStore_Relaxed(reinterpret_cast<volatile int8*>(&Has[Here]), int8(1));
				Last = Here;
			}
		}
	});
	for (const FBox3f& One : Also)
	{
		for (int32 z = FMath::Clamp(CellOf(One.Min.Z, 2), 0, Num.Z - 1); z <= FMath::Clamp(CellOf(One.Max.Z, 2), 0, Num.Z - 1); ++z)
		{
			for (int32 y = FMath::Clamp(CellOf(One.Min.Y, 1), 0, Num.Y - 1); y <= FMath::Clamp(CellOf(One.Max.Y, 1), 0, Num.Y - 1); ++y)
			{
				for (int32 x = FMath::Clamp(CellOf(One.Min.X, 0), 0, Num.X - 1); x <= FMath::Clamp(CellOf(One.Max.X, 0), 0, Num.X - 1); ++x)
				{
					Has[(z * Num.Y + y) * Num.X + x] = 1;
				}
			}
		}
	}
	const int32 Row = Num.X + 1, Layer = Row * (Num.Y + 1);
	Before.SetNumUninitialized(Layer * (Num.Z + 1), EAllowShrinking::No);
	FMemory::Memzero(Before.GetData(), sizeof(int32) * Layer);
	for (int32 z = 0; z < Num.Z; ++z)
	{
		int32* To = &Before[(z + 1) * Layer];
		FMemory::Memzero(To, sizeof(int32) * Row);
		for (int32 y = 0; y < Num.Y; ++y)
		{
			// (all that lie before a corner: those of its own row, of the rows before that in its layer, and of the layers under it)
			const uint8* Of = &Has[(z * Num.Y + y) * Num.X];
			int32* Now = To + (y + 1) * Row;
			const int32* Beside = Now - Row;
			const int32* Under = Now - Layer;
			const int32* Both = Under - Row;
			int32 InRow = 0;
			Now[0] = 0;
			for (int32 x = 0; x < Num.X; ++x)
			{
				InRow += Of[x];
				Now[x + 1] = InRow + Beside[x + 1] + Under[x + 1] - Both[x + 1];
			}
		}
	}
}

void FSomaFluidWhere::Boxes(TArray<FBox3f>& Out) const
{
	Out.Reset();
	if (Num.X <= 0)
	{
		return;
	}
	struct FPart
	{
		FIntVector From, To;
		/** The most room without any of it that lies right across it: how many cubes, along which axis, and from where to where. */
		int32 Without = 0, Axis = 0, First = 0, Last = 0;
	};
	const auto Looks = [this](FPart& Part)
	{
		// (as small as holds what is in it; and then the widest gap)
		Part.Without = 0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const auto Has1 = [this, &Part, Axis](int32 Slab)
			{
				FIntVector From = Part.From, To = Part.To;
				From[Axis] = Slab;
				To[Axis] = Slab + 1;
				return Count(From, To) > 0;
			};
			while (Part.From[Axis] < Part.To[Axis] - 1 && !Has1(Part.From[Axis]))
			{
				++Part.From[Axis];
			}
			while (Part.To[Axis] - 1 > Part.From[Axis] && !Has1(Part.To[Axis] - 1))
			{
				--Part.To[Axis];
			}
		}
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const FIntVector Size = Part.To - Part.From;
			const int32 Across = Size[(Axis + 1) % 3] * Size[(Axis + 2) % 3];
			int32 Since = Part.From[Axis];
			for (int32 Slab = Part.From[Axis]; Slab < Part.To[Axis]; ++Slab)
			{
				FIntVector From = Part.From, To = Part.To;
				From[Axis] = Slab;
				To[Axis] = Slab + 1;
				if (Count(From, To) > 0)
				{
					if ((Slab - Since) * Across > Part.Without)
					{
						Part.Without = (Slab - Since) * Across;
						Part.Axis = Axis;
						Part.First = Since;
						Part.Last = Slab;
					}
					Since = Slab + 1;
				}
			}
		}
	};
	TArray<FPart, TInlineAllocator<12>> Parts;
	Parts.AddDefaulted();
	Parts[0].From = FIntVector::ZeroValue;
	Parts[0].To = Num;
	Looks(Parts[0]);
	while (Parts.Num() < 12)
	{
		int32 Widest = 0;
		for (int32 n = 1; n < Parts.Num(); ++n)
		{
			Widest = Parts[n].Without > Parts[Widest].Without ? n : Widest;
		}
		FPart& Part = Parts[Widest];
		if (Part.Without < 8)
		{
			break;
		}
		FPart Rest = Part;
		Rest.From[Part.Axis] = Part.Last;
		Part.To[Part.Axis] = Part.First;
		Looks(Part);
		Looks(Rest);
		Parts.Add(Rest);
	}
	for (const FPart& Part : Parts)
	{
		const FVector3f Least = (Low + FVector3f(float(Part.From.X), float(Part.From.Y), float(Part.From.Z)) * Cell).ComponentMax(Round.Min);
		const FVector3f Most = (Low + FVector3f(float(Part.To.X), float(Part.To.Y), float(Part.To.Z)) * Cell).ComponentMin(Round.Max);
		Out.Add(FBox3f(Least, Most).ExpandBy(Near));
	}
}

USomaFluidComponent::USomaFluidComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// (after the bodies' poses for the frame are final, and after the pools: what leaves a pool this frame is in it this frame)
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

/** Steps that are on the graphics chip are waited for: nothing else is to reach the liquid meanwhile. */
void SomaFluidSettled(FSomaFluidState& Is)
{
	if (Is.Solver.HasOnChip() && !Is.Solver.TakesFromChip())
	{
		UE_LOG(LogSomaLiquid, Warning, TEXT("a frame of the loose liquid is lost: %s"), *Is.Solver.WhyNotOnChip);
	}
}

FSomaFluidState& USomaFluidComponent::Has()
{
	if (!State.IsValid())
	{
		State = MakeShared<FSomaFluidState>();
	}
	SomaFluidSettled(*State);
	return *State;
}

static TWeakObjectPtr<UClass> SomaFluidMadeOf;

void USomaFluidComponent::SetClassToMake(TSubclassOf<USomaFluidComponent> Class)
{
	SomaFluidMadeOf = Class.Get();
}

TSubclassOf<USomaFluidComponent> USomaFluidComponent::ClassToMake()
{
	UClass* Is = SomaFluidMadeOf.Get();
	return Is && Is->IsChildOf(StaticClass()) ? Is : StaticClass();
}

USomaFluidComponent* USomaFluidComponent::Of(const UObject* WorldContext, bool bMake)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		return nullptr;
	}
	for (TObjectIterator<USomaFluidComponent> It; It; ++It)
	{
		if (IsValid(*It) && !It->bByItself && It->GetWorld() == World && It->IsRegistered())
		{
			return *It;
		}
	}
	if (!bMake)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	AActor* Holds = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!Holds)
	{
		return nullptr;
	}
	USomaFluidComponent* Made = NewObject<USomaFluidComponent>(Holds, ClassToMake());
	Made->RegisterComponent();
	UE_LOG(LogSomaLiquid, Log, TEXT("%s: made, for the loose liquid of this world"), *Made->GetPathName());
	return Made;
}

TArray<USomaFluidComponent*, TInlineAllocator<4>> USomaFluidComponent::AllOf(const UObject* WorldContext)
{
	TArray<USomaFluidComponent*, TInlineAllocator<4>> All;
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	for (TObjectIterator<USomaFluidComponent> It; World && It; ++It)
	{
		if (IsValid(*It) && It->GetWorld() == World && It->IsRegistered())
		{
			All.Add(*It);
		}
	}
	return All;
}

/** The solver's numbers for a liquid's behaviour. */
static FSomaFluidStuff SomaFluidStuffFor(const FSomaLiquidBehaviour& Is)
{
	FSomaFluidStuff Stuff;
	Stuff.Viscosity = FMath::Clamp(Is.Viscosity, 0.001f, 1000.f);
	Stuff.Coheres = FMath::Clamp(Is.Coheres, 0.f, 40.f);
	Stuff.Clings = FMath::Clamp(Is.Clings, 0.f, 1.f);
	Stuff.Drags = FMath::Max(Is.Drags, 0.f);
	Stuff.Pins = FMath::Max(Is.Pins, 0.f);
	Stuff.Wets = FMath::Clamp(Is.Wets, -1.f, 1.f);
	Stuff.Stays = FMath::Clamp(Is.Stays, 0.f, 1.f);
	Stuff.Springs = FMath::Clamp(Is.Springs, 0.f, 300000.f);
	Stuff.Remembers = FMath::Max(Is.Remembers, 0.01f);
	Stuff.Stretches = FMath::Clamp(Is.Stretches, 0.f, 100.f);
	Stuff.Tears = FMath::Clamp(Is.Tears, 0.f, 100.f);
	Stuff.Knits = FMath::Max(Is.Knits, 0.f);
	Stuff.Density = FMath::Clamp(Is.Density, 0.2f, 20.f);
	Stuff.Hits = FMath::Clamp(Is.Hits, 0.f, 10.f);
	return Stuff;
}

int32 USomaFluidComponent::AddLiquid(float Thick, UMaterialInterface* Material)
{
	// (whether it is known is looked up without waiting for the steps that are on the chip: a spout and a throw ask so each time)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	for (int32 i = 0; i < Is.Thick.Num(); ++i)
	{
		if (Is.Thick[i] >= 0.f && FMath::IsNearlyEqual(Is.Thick[i], Thick, 1.e-3f) && Liquids.IsValidIndex(i) && Liquids[i].Material == Material && !Is.IsApart(i))
		{
			return i;
		}
	}
	// (drawn in the material given, or if none is, as water is; nothing left on skin until SetLiquidFilm says what)
	FSomaLiquid Described;
	Described.Behaviour = USomaLiquids::BehaviourOfThickness(Thick);
	Described.Material = Material;
	Described.bLeavesFilm = false;
	return Register(Described, FMath::Max(Thick, 0.f));
}

int32 USomaFluidComponent::AddLiquidOf(const FSomaLiquid& Liquid)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	for (int32 i = 0; i < Liquids.Num(); ++i)
	{
		if (Is.Thick[i] >= 0.f || Is.IsApart(i))
		{
			continue;
		}
		if (!Liquid.Name.IsNone() && Liquids[i].Name == Liquid.Name)
		{
			// (the liquid of that name: with other numbers, all of it changes. That is said once: where two parts of a game each have a description of their own for it, the last to ask changes it for
			// the other, time and again, and nothing else shows why)
			if (!USomaLiquids::Same(Liquids[i], Liquid))
			{
				bool bSaid = false;
				Is.Retold.Add(Liquid.Name, &bSaid);
				if (!bSaid)
				{
					UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s is asked for with other numbers than it had (%s): all of it that is out changes"), *GetPathName(), *Liquid.Name.ToString(), *USomaLiquids::Differ(Liquids[i], Liquid));
				}
				SetLiquid(i, Liquid);
			}
			return i;
		}
		if (Liquid.Name.IsNone() && Liquids[i].Name.IsNone() && USomaLiquids::Same(Liquids[i], Liquid))
		{
			return i;
		}
	}
	return Register(Liquid, -1.f);
}

/**
 * How the liquid itself looks. Where it thins out to nothing over what it lies on it looks, at the last, as the film
 * does that it leaves there, or that is there already (a pool's, of what came up out of it); one that has none thins
 * out to nothing.
 */
FSomaLiquidLook SomaFluidLookOf(const FSomaLiquid& Liquid)
{
	FSomaLiquidLook Look = Liquid.Look;
	if (!Liquid.bLeavesFilm && Liquid.bOnFilm)
	{
		Look.CoatShowsLeft = Look.CoatShows;
	}
	else if (!Liquid.bLeavesFilm)
	{
		Look.CoatShowsLeft = Look.CoatShine = Look.CoatSheen = Look.CoatGlow = 0.f;
	}
	return Look;
}

int32 USomaFluidComponent::Register(const FSomaLiquid& Liquid, float Thick)
{
	// (steps that are being worked out have what they were given of each liquid, and are not waited for)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	if (Liquids.Num() >= 250)
	{
		// (a particle has eight bits for which it is)
		UE_CLOG(!Is.bSaidFull, LogSomaLiquid, Warning, TEXT("%s: there is no room for more than %d liquids at a time: '%s' and what comes after it is taken for '%s'"), *GetPathName(), Liquids.Num(), *Liquid.Name.ToString(), *Liquids[0].Name.ToString());
		Is.bSaidFull = true;
		return 0;
	}
	Is.Thick.Add(Thick);
	Is.Solver.Stuffs.Add(SomaFluidStuffFor(Liquid.Behaviour));
	Is.Between.Add(FIntVector(INDEX_NONE, INDEX_NONE, 0));
	Is.ApartOf.Add(INDEX_NONE);
	Is.CutOut.Add(0);
	Is.LookShares.AddZeroed(FSomaFluidSurface::MostLooks);
	Liquids.Add(Liquid);
	Materials.Add(nullptr);
	Blobs.Add(nullptr);
	Skins.Add(nullptr);
	WetMaterials.Add(nullptr);
	WetOverMaterials.Add(nullptr);
	Dress(Liquids.Num() - 1);
	return Liquids.Num() - 1;
}

int32 USomaFluidComponent::AddBetween(int32 One, int32 Other, float Part)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	const int32 Step = FMath::RoundToInt32(FMath::Clamp(Part, 0.f, 1.f) * 32.f);
	if (!Liquids.IsValidIndex(One) || !Liquids.IsValidIndex(Other) || One == Other || Step == 0)
	{
		return One;
	}
	if (Step == 32)
	{
		return Other;
	}
	const FIntVector Asked(One, Other, Step), Turned(Other, One, 32 - Step);
	for (int32 i = 0; i < Is.Between.Num(); ++i)
	{
		if (Is.Between[i] == Asked || Is.Between[i] == Turned)
		{
			return i;
		}
	}
	const float By = float(Step) / 32.f;
	const int32 Made = Register(USomaLiquids::Between(Liquids[One], Liquids[Other], By), -1.f);
	if (Is.Between.IsValidIndex(Made) && Made != One && Made != Other)
	{
		Is.Between[Made] = Asked;
	}
	return Made;
}

int32 USomaFluidComponent::AddApart(int32 Of, const FSomaLiquid& As)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	if (!Liquids.IsValidIndex(Of) || Is.IsApart(Of))
	{
		return INDEX_NONE;
	}
	FSomaLiquid Told = As;
	Told.bLeavesFilm = false;
	int32 Made = Is.ApartOf.IndexOfByKey(FSomaFluidState::Free);
	if (Made == INDEX_NONE)
	{
		const int32 Known = Liquids.Num();
		Made = Register(Told, -1.f);
		if (Liquids.Num() == Known)
		{
			return INDEX_NONE;
		}
	}
	Liquids[Made] = Told;
	Is.Thick[Made] = -1.f;
	Is.Solver.Stuffs[Made] = SomaFluidStuffFor(Told.Behaviour);
	Is.ApartOf[Made] = Of;
	Is.CutOut[Made] = 0;
	Materials[Made] = nullptr;
	Dress(Made);
	constexpr int32 Most = FSomaFluidSurface::MostLooks;
	FMemory::Memcpy(&Is.LookShares[Made * Most], &Is.LookShares[Of * Most], Most * sizeof(float));
	return Made;
}

void USomaFluidComponent::RemoveApart(int32 Apart)
{
	if (!State.IsValid() || !State->ApartOf.IsValidIndex(Apart) || State->ApartOf[Apart] < 0)
	{
		return;
	}
	FSomaFluidState& Is = *State;
	for (FSomaFluidPoured& Each : Is.Poured)
	{
		Each.Liquid = Each.Liquid == Apart ? Is.ApartOf[Apart] : Each.Liquid;
	}
	Is.Rejoins.AddUnique(Apart);
	Rejoins();
}

void USomaFluidComponent::Rejoins()
{
	FSomaFluidState& Is = *State;
	if (Is.bStepAsked)
	{
		// (steps are being worked out that still go by those numbers: as soon as they are taken up)
		return;
	}
	for (const int32 Apart : Is.Rejoins)
	{
		for (uint8& Kind : Is.Solver.Kind)
		{
			Kind = int32(Kind) == Apart ? uint8(Is.ApartOf[Apart]) : Kind;
		}
		Is.ApartOf[Apart] = FSomaFluidState::Free;
		Materials[Apart] = nullptr;
	}
	Is.Rejoins.Reset();
}

void FSomaFluidState::TellsBefore(UMaterialInterface* To) const
{
	if (UMaterialInstanceDynamic* Mine = Cast<UMaterialInstanceDynamic>(To))
	{
		Mine->SetVectorParameterValue(TEXT("PoolAt"), BeforeAt);
		Mine->SetVectorParameterValue(TEXT("PoolAlong"), BeforeAlong);
		Mine->SetVectorParameterValue(TEXT("PoolAcross"), BeforeAcross);
	}
}

void USomaFluidComponent::SetSeenBefore(FVector Middle, FVector2D HalfSize, float Yaw)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	FLinearColor At(0.f, 0.f, 0.f, 0.f), Along = At, Across = At;
	if (HalfSize.X > 0.0 && HalfSize.Y > 0.0)
	{
		double Sin = 0.0, Cos = 1.0;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(double(Yaw)));
		At = FLinearColor(float(Middle.X), float(Middle.Y), float(Middle.Z), 0.f);
		Along = FLinearColor(float(Cos / HalfSize.X), float(Sin / HalfSize.X), 0.f, 0.f);
		Across = FLinearColor(float(-Sin / HalfSize.Y), float(Cos / HalfSize.Y), 0.f, 0.f);
	}
	if (Is.BeforeAt == At && Is.BeforeAlong == Along && Is.BeforeAcross == Across)
	{
		return;
	}
	Is.BeforeAt = At;
	Is.BeforeAlong = Along;
	Is.BeforeAcross = Across;
	for (int32 k = 0; k < Materials.Num(); ++k)
	{
		// (a material that a game has given for a liquid is the game's)
		if (!Liquids[k].Material)
		{
			Is.TellsBefore(Materials[k]);
		}
	}
	Is.TellsBefore(AsOne);
}

UMaterialInterface* USomaFluidComponent::DressAsOne()
{
	// The looks that are told apart: of the first liquids that do not lie between two others. A liquid that does has some
	// of what each of those two has.
	FSomaFluidState& Is = Has();
	constexpr int32 Most = FSomaFluidSurface::MostLooks;
	if (Is.bLooksNew || !AsOne || !Looks)
	{
		Is.bLooksNew = false;
		++Is.LooksMade;
		Is.LookOf.Reset();
		for (int32 k = 0; k < Liquids.Num(); ++k)
		{
			float* Shares = &Is.LookShares[k * Most];
			FMemory::Memzero(Shares, Most * sizeof(float));
			if (Is.IsApart(k))
			{
				continue;
			}
			const FIntVector& Of = Is.Between[k];
			if (Of.X != INDEX_NONE)
			{
				for (int32 n = 0; n < Most; ++n)
				{
					Shares[n] = FMath::Lerp(Is.LookShares[Of.X * Most + n], Is.LookShares[Of.Y * Most + n], float(Of.Z) / 32.f);
				}
				continue;
			}
			if (Is.LookOf.Num() == Most)
			{
				if (static bool bSaid = false; !bSaid)
				{
					bSaid = true;
					UE_LOG(LogSomaLiquid, Warning, TEXT("Loose liquid drawn as one body (bDrawnAsOne): there are more than %d liquids with a look of their own; '%s' and what comes after it are drawn as '%s' is"),
						Most, *Liquids[k].Name.ToString(), *Liquids[Is.LookOf.Last()].Name.ToString());
				}
				Shares[Most - 1] = 1.f;
				continue;
			}
			Shares[Is.LookOf.Add(k)] = 1.f;
		}
		for (int32 k = 0; k < Liquids.Num(); ++k)
		{
			// (some of one that is told from the rest looks as that does)
			if (Is.ApartOf[k] >= 0)
			{
				FMemory::Memcpy(&Is.LookShares[k * Most], &Is.LookShares[Is.ApartOf[k] * Most], Most * sizeof(float));
			}
		}
		const int32 Row = USomaLiquidMaterials::LooksRow();
		if (!Looks || Looks->GetSizeX() != Row)
		{
			Looks = UTexture2D::CreateTransient(Row, Most, PF_A32B32G32R32F);
			if (Looks)
			{
				Looks->SRGB = false;
				Looks->Filter = TF_Nearest;
				Looks->NeverStream = true;
			}
		}
		if (Looks && Looks->GetPlatformData() && Looks->GetPlatformData()->Mips.Num() > 0)
		{
			FByteBulkData& Bulk = Looks->GetPlatformData()->Mips[0].BulkData;
			if (FLinearColor* To = static_cast<FLinearColor*>(Bulk.Lock(LOCK_READ_WRITE)))
			{
				for (int32 n = 0; n < Most; ++n)
				{
					const TArrayView<FLinearColor> Its(To + n * Row, Row);
					for (FLinearColor& Each : Its)
					{
						Each = FLinearColor(0.f, 0.f, 0.f, 0.f);
					}
					if (Is.LookOf.IsValidIndex(n))
					{
						USomaLiquidMaterials::LooksOf(SomaFluidLookOf(Liquids[Is.LookOf[n]]), Its);
					}
				}
			}
			Bulk.Unlock();
			Looks->UpdateResource();
		}
		UMaterialInterface* Base = USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::Mixed);
		if (!AsOne || AsOne->Parent != Base)
		{
			AsOne = Base ? UMaterialInstanceDynamic::Create(Base, this) : nullptr;
		}
		if (AsOne)
		{
			AsOne->SetTextureParameterValue(TEXT("Looks"), Looks);
			AsOne->SetScalarParameterValue(TEXT("Veined"), IsVeined(INDEX_NONE) ? 1.f : 0.f);
			AsOne->SetScalarParameterValue(TEXT("Chilled"), 1.f);
			Is.TellsBefore(AsOne);
		}
	}
	return AsOne;
}

bool USomaFluidComponent::IsVeined(int32 Liquid) const
{
	for (int32 k = 0; k < Liquids.Num(); ++k)
	{
		if ((k == Liquid || (Liquid == INDEX_NONE && !State->IsApart(k))) && Liquids[k].Look.Veins > 0.f)
		{
			return true;
		}
	}
	return false;
}

bool USomaFluidComponent::IsCutOut(int32 Liquid) const
{
	for (int32 k = 0; k < Liquids.Num(); ++k)
	{
		if ((k == Liquid || (Liquid == INDEX_NONE && !State->IsApart(k))) && State->CutOut[k])
		{
			return true;
		}
	}
	return false;
}

void USomaFluidComponent::Dress(int32 Liquid)
{
	// What a liquid is drawn in: the game's own materials where the description has them; else the plugin's, as
	// instances that are given the look's numbers (and given them again when the look changes).
	if (!Liquids.IsValidIndex(Liquid))
	{
		return;
	}
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	const FSomaLiquid& Told = Liquids[Liquid];
	const int32 ApartOf = Is.ApartOf[Liquid];
	Is.bLooksNew = Is.bLooksNew || ApartOf == INDEX_NONE;
	const bool bByThickness = Is.Thick[Liquid] >= 0.f;
	const auto Dressed = [this, &Told, ApartOf](TObjectPtr<UMaterialInterface>& Slot, UMaterialInterface* Own, ESomaLiquidSurface Surface, bool bLeft)
	{
		// (some of a liquid that is told from the rest leaves no film, and thins out as the rest does, whose film may be there)
		FSomaLiquid Drawn = Told;
		if (ApartOf >= 0)
		{
			Drawn.bLeavesFilm = Liquids[ApartOf].bLeavesFilm;
			Drawn.bOnFilm = Liquids[ApartOf].bOnFilm;
		}
		const FSomaLiquidLook Look = SomaFluidLookOf(Drawn);
		if (Own)
		{
			Slot = Own;
			return;
		}
		UMaterialInstanceDynamic* Mine = Cast<UMaterialInstanceDynamic>(Slot.Get());
		if (Mine && Mine->Parent == USomaLiquidMaterials::MaterialFor(Surface, Look))
		{
			USomaLiquidMaterials::ApplyLook(Mine, Look, bLeft);
		}
		else
		{
			Slot = USomaLiquidMaterials::MakeMaterial(this, Surface, Look, bLeft);
		}
	};
	if (ApartOf >= 0 && Told.Material == Liquids[ApartOf].Material && FSomaLiquidLook::StaticStruct()->CompareScriptStruct(&Told.Look, &Liquids[ApartOf].Look, PPF_None))
	{
		// (drawn in the very same: when that changes, so does this)
		Materials[Liquid] = Materials[ApartOf];
	}
	else
	{
		if (ApartOf >= 0 && Materials[Liquid] == Materials[ApartOf])
		{
			Materials[Liquid] = nullptr;
		}
		Dressed(Materials[Liquid], Told.Material, ESomaLiquidSurface::Loose, false);
		// (a skin that this draws says where among the veins its points lie: what else wears the material doesn't)
		if (UMaterialInstanceDynamic* Mine = Told.Material ? nullptr : Cast<UMaterialInstanceDynamic>(Materials[Liquid].Get()))
		{
			Mine->SetScalarParameterValue(TEXT("Veined"), IsVeined(Liquid) ? 1.f : 0.f);
			// (and the colours of its skin's points say how cold it is there: SomaFluidSkinMesh, SkinLooksCS)
			Mine->SetScalarParameterValue(TEXT("Chilled"), 1.f);
			Is.TellsBefore(Mine);
		}
	}
	if (!Told.bLeavesFilm)
	{
		WetMaterials[Liquid] = nullptr;
		WetOverMaterials[Liquid] = nullptr;
	}
	else if (bByThickness)
	{
		WetMaterials[Liquid] = Told.WetMaterial;
		WetOverMaterials[Liquid] = Told.WetOverMaterial;
	}
	else
	{
		Dressed(WetMaterials[Liquid], Told.WetMaterial, ESomaLiquidSurface::Film, true);
		// (a coat over a mesh is an instance of its own for each mesh: of the plugin's material here, with the look
		// set on each as it is made)
		WetOverMaterials[Liquid] = Told.WetOverMaterial ? Told.WetOverMaterial.Get() : USomaLiquidMaterials::BaseMaterial(ESomaLiquidSurface::FilmOver);
	}
	if (Skins.IsValidIndex(Liquid) && Skins[Liquid] && Materials[Liquid] && !(Liquid == 0 && Is.bWasAsOne))
	{
		Skins[Liquid]->SetMaterial(0, Materials[Liquid]);
		Skins[Liquid]->SetLooksSolid(Told.bLooksSolid);
	}
	if (Blobs.IsValidIndex(Liquid) && Blobs[Liquid] && Materials[Liquid])
	{
		Blobs[Liquid]->SetMaterial(0, Materials[Liquid]);
	}
	// (coats that are on meshes already take the look again: see ShowWet)
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		if (Each.CoatBy == Liquid)
		{
			Each.CoatBy = INDEX_NONE;
		}
	}
	for (int32 k = 0; k < Liquids.Num() && ApartOf == INDEX_NONE; ++k)
	{
		if (Is.ApartOf[k] == Liquid)
		{
			Dress(k);
		}
	}
}

bool USomaFluidComponent::SetLiquid(int32 Liquid, const FSomaLiquid& To)
{
	// (steps that are being worked out have what they were given of it, and are not waited for: the next ones have what is set here)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	if (!Liquids.IsValidIndex(Liquid) || !Is.Solver.Stuffs.IsValidIndex(Liquid))
	{
		return false;
	}
	Liquids[Liquid] = To;
	Is.Thick[Liquid] = -1.f;
	Is.Solver.Stuffs[Liquid] = SomaFluidStuffFor(To.Behaviour);
	Dress(Liquid);
	return true;
}

bool USomaFluidComponent::GetLiquid(int32 Liquid, FSomaLiquid& OutLiquid) const
{
	if (!Liquids.IsValidIndex(Liquid))
	{
		return false;
	}
	OutLiquid = Liquids[Liquid];
	return true;
}

int32 USomaFluidComponent::FindLiquid(FName Name) const
{
	for (int32 i = 0; i < Liquids.Num(); ++i)
	{
		if (Liquids[i].Name == Name && !State->IsApart(i))
		{
			return i;
		}
	}
	return INDEX_NONE;
}

int32 USomaFluidComponent::GetNumLiquids() const
{
	return Liquids.Num();
}

void USomaFluidComponent::SetLiquidFilm(int32 Liquid, UMaterialInterface* WetMaterial, UMaterialInterface* WetOverMaterial)
{
	if (Liquids.IsValidIndex(Liquid))
	{
		Liquids[Liquid].WetMaterial = WetMaterial;
		Liquids[Liquid].WetOverMaterial = WetOverMaterial;
		Liquids[Liquid].bLeavesFilm = WetMaterial || WetOverMaterial;
		Dress(Liquid);
	}
}

bool USomaFluidComponent::HasFilm(int32 Liquid) const
{
	return (WetMaterials.IsValidIndex(Liquid) && WetMaterials[Liquid]) || (WetOverMaterials.IsValidIndex(Liquid) && WetOverMaterials[Liquid]);
}

void USomaFluidComponent::DryOff(const AActor* Of)
{
	if (!State.IsValid())
	{
		return;
	}
	for (FSomaFluidSkinned& Each : State->Skinned)
	{
		const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
		if (!Of || (Mesh && Mesh->GetOwner() == Of))
		{
			SomaFluidUnwet(Each, this);
		}
	}
}

void USomaFluidComponent::OnRegister()
{
	Super::OnRegister();
	SomaLiquidPipelines::Readies(*this);
	Cleans = USomaLiquids::OnBodyCleaned().AddUObject(this, &USomaFluidComponent::CleanOff);
	Washers = USomaLiquids::OnBodyWashed().AddUObject(this, &USomaFluidComponent::WashOff);
	USomaColds::Answers(this);
}

void USomaFluidComponent::OnUnregister()
{
	USomaLiquids::OnBodyCleaned().Remove(Cleans);
	USomaLiquids::OnBodyWashed().Remove(Washers);
	USomaColds::Answers(this, false);
	Super::OnUnregister();
}

void USomaFluidComponent::CleanOff(AActor* Of)
{
	if (Of && Of->GetWorld() == GetWorld())
	{
		TakeOff(Of);
	}
}

float USomaFluidComponent::TakeOff(const AActor* Of, bool bDries)
{
	if (!Of || !State.IsValid())
	{
		return 0.f;
	}
	SomaFluidSettled(*State);
	TSet<int32> Its;
	for (const FSomaFluidSkinned& Each : State->Skinned)
	{
		if (const USkinnedMeshComponent* Mesh = Each.Mesh.Get(); Mesh && Mesh->GetOwner() == Of)
		{
			Its.Add(Each.Number);
		}
	}
	// (What lies on it goes too, itself or on more of the liquid that does, or it is wet again a frame later. But not what a pull holds: that is somebody else's own body.)
	FSomaFluidSolver& Sim = State->Solver;
	const FSomaFluidSolids& Solids = State->SolidsOfStep();
	const auto IsOn = [&Solids, &Its](int32 Solid)
	{
		return Solid != INDEX_NONE && Solids.IsCloud(Solid) && Solids.Clouds.IsValidIndex(Solid) && Its.Contains(Solids.Clouds[Solid].Tag);
	};
	double Gone = 0.0;
	for (int32 i = FMath::Min(Sim.Num(), Sim.Touches.Num()) - 1; i >= 0 && Its.Num() > 0; --i)
	{
		if ((IsOn(Sim.Touches[i].Solid) || (Sim.Rides[i] > 0.05f && IsOn(Sim.RideSolid[i]))) && Sim.HeldBy(i) == INDEX_NONE)
		{
			Gone += double(Sim.Volume());
			Sim.Remove(i);
		}
	}
	if (bDries)
	{
		DryOff(Of);
	}
	return float(Gone);
}

void USomaFluidComponent::WashOff(AActor* Whose, const FSomaLiquidWash& By)
{
	if (!Whose || Whose->GetWorld() != GetWorld())
	{
		return;
	}
	if (!State.IsValid() && !bByItself)
	{
		// (nothing of its own has ever been out here. It is the one that shows bodies washed, all the same: Washes.)
		Has();
	}
	if (State.IsValid() && State->Washing.Num() < 64)
	{
		// (steps may be on the graphics chip just now, and what washes is not to wait for them)
		State->Washing.Emplace(Whose, By);
	}
}

void USomaFluidComponent::TakeFilm(const USkinnedMeshComponent* On, TConstArrayView<TPair<int32, float>> From, TConstArrayView<FName> Names)
{
	// (Of a pool's film this has none itself; but the world's own loose liquid is the one that shows what has gone from a skin: Washes)
	if (!State.IsValid() && !bByItself)
	{
		Has();
	}
	if (State.IsValid() && On && From.Num() > 0 && Names.Num() > 0 && State->Taking.Num() < 64)
	{
		FSomaFluidState::FTaking& One = State->Taking.AddDefaulted_GetRef();
		One.On = On;
		One.From = From;
		One.Names = Names;
	}
}

float USomaFluidComponent::DryOn(const AActor* Of, TConstArrayView<FName> Names, float Share, float Fresh)
{
	if (!State.IsValid() || !Of || Names.Num() == 0)
	{
		return 0.f;
	}
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	// (whoever has not asked for a second or two has done with it)
	State->DryOn.RemoveAll([Now](const FSomaFluidState::FDryOn& Each) { return !Each.Of.IsValid() || Now < Each.Told || Now - Each.Told > 2.0; });
	FSomaFluidState::FDryOn* One = State->DryOn.FindByPredicate([Of, Names](const FSomaFluidState::FDryOn& Each) { return Each.Of.Get() == Of && Each.Names.Num() == Names.Num() && CompareItems(Each.Names.GetData(), Names.GetData(), Names.Num()); });
	if (!One)
	{
		One = &State->DryOn.AddDefaulted_GetRef();
		One->Of = Of;
		One->Names = TArray<FName>(Names);
	}
	One->Share = Share;
	One->Fresh = Fresh;
	One->Told = Now;
	One->bNow = true;
	return One->Was;
}

float USomaFluidComponent::GetWetShare(const AActor* Of) const
{
	if (!State.IsValid() || !Of)
	{
		return 0.f;
	}
	for (const FSomaFluidSkinned& Each : State->Skinned)
	{
		const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
		if (Each.IsSkinOf(Of) && Each.Wet.Num() > 0)
		{
			return float(Each.NumWet) / float(Each.Wet.Num());
		}
	}
	return 0.f;
}

bool USomaFluidComponent::GetFilm(const USkinnedMeshComponent* On, TConstArrayView<float>& OutWet, TConstArrayView<uint8>& OutBy, TConstArrayView<int32>& OutTouched, TConstArrayView<uint8>& OutTouchedBy) const
{
	const FSomaFluidSkinned* Skin = State.IsValid() && On ? State->Skinned.FindByPredicate([On](const FSomaFluidSkinned& Each) { return Each.Mesh.Get() == On; }) : nullptr;
	if (!Skin || Skin->Wet.Num() == 0)
	{
		return false;
	}
	OutWet = Skin->Wet;
	OutBy = Skin->WetKind;
	OutTouched = Skin->Touched;
	OutTouchedBy = Skin->TouchedBy;
	return true;
}

float USomaFluidComponent::GetFilmSeenFrom(int32 Liquid) const
{
	// (A drop by itself is seen as far out as it covers six tenths of what it does at its middle, by the way that the map of the film is painted (SomaWetMap.usf); and how wet that place is by
	// the vertices of the skin, by the way that those are marked: Mark.)
	const float Counts = Liquids.IsValidIndex(Liquid) ? FMath::Clamp(Liquids[Liquid].Look.CoatSpreads, 0.7f, 50.f) : 1.f;
	const float Out = SomaFluidFilm::PaintsTo * FMath::Sqrt(1.f - FMath::Pow(0.6f / Counts, 1.f / 3.f));
	return 0.999f * (1.f - FMath::SmoothStep(0.33f * SomaFluidFilm::WetsTo, SomaFluidFilm::WetsTo, Out));
}

bool USomaFluidComponent::AddParticle(int32 Liquid, const FVector& At, const FVector& Velocity, float LeavesIn)
{
	const bool bBegan = State.IsValid() && State->bHasOrigin;
	if (At.ContainsNaN() || Velocity.ContainsNaN() || Velocity.GetAbsMax() > SomaFluidFarthest || (bBegan ? At - State->Origin : At).GetAbsMax() > (bBegan ? SomaFluidFarthest : HALF_WORLD_MAX))
	{
		// (one drop whose place is no number ends the game in the next step, for the room round all of the liquid is worked out from every one of them)
		if (FSomaFluidState& Is = State.IsValid() ? *State : Has(); !Is.bSaidWild)
		{
			Is.bSaidWild = true;
			UE_LOG(LogSomaLiquid, Warning, TEXT("%s: a drop was to come in at %s, going at %s: no liquid can be there or go like that, and it is left out. Something has gone wrong where it comes from. (This is said once.)"), *GetPathName(), *At.ToString(), *Velocity.ToString());
		}
		return false;
	}
	if (State.IsValid() && State->Away.NumPieces() > 0)
	{
		// (what is put away where this goes is to be there. What comes one after the other, out of one mouth, is told by one box.)
		TArray<FBox>& PutIn = State->PutIn;
		if (PutIn.Num() == 0 || !PutIn.Last().ExpandBy(50.0).IsInside(At))
		{
			PutIn.Add(FBox(At, At));
		}
		PutIn.Last() += At;
		PutIn.Last() += At + Velocity * 0.3;
	}
	if (State.IsValid() && State->bStepAsked)
	{
		// Steps are on the graphics chip, and nothing reaches the liquid until they are taken up: the
		// particle waits for that, not the game. (It would not have been stepped any sooner.)
		FSomaFluidState& Waits = *State;
		if (!Waits.Solver.Stuffs.IsValidIndex(Liquid) || HasRoomFor(Waits.CountAsked + Waits.Poured.Num() - Waits.RoomToCome) <= 0)
		{
			return false;
		}
		Waits.Poured.Add({ At, Velocity, Liquid, LeavesIn, Waits.Throwing, Waits.Cutting, Waits.PutsCold, Waits.PutsStays, Waits.PutsOn });
		return true;
	}
	FSomaFluidState& Is = Has();
	if (!Is.Solver.Stuffs.IsValidIndex(Liquid))
	{
		return false;
	}
	if (!Is.HasAny())
	{
		Is.Solver.Spacing = FMath::Clamp(ParticleSize, SomaFluidFinest, SomaFluidCoarsest);
	}
	if (!Is.bHasOrigin)
	{
		// (the solver works in single precision, about a place near the liquid)
		Is.Origin = At.GridSnap(100.0);
		Is.bHasOrigin = true;
	}
	Is.Solver.MostParticles = Is.Solver.Num() + HasRoomFor(Is.Solver.Num());
	const int32 Put = Is.Solver.Add(FVector3f(At - Is.Origin), FVector3f(Velocity), uint8(Liquid), LeavesIn);
	if (Put != INDEX_NONE)
	{
		Is.bCameIn = true;
		Is.Solver.Thrown[Put] = Is.Throwing;
		if (Is.PutsCold > 0.f)
		{
			Is.Solver.Cold[Put] = Is.PutsCold;
			Is.Solver.Stays[Put] = Is.PutsStays;
			if (Is.PutsStays > 0.f)
			{
				Is.Solver.Sets(Put, Is.PutsStays);
			}
			Is.Cold.HasSome();
		}
		if (!Is.PutsOn.Off.IsZero())
		{
			// (a mesh that the liquid has not come near to yet has no number: its place is looked for)
			const USkinnedMeshComponent* Mesh = Is.PutsOn.Mesh.Get();
			FSomaFluidSkinned* Known = Mesh ? Is.Skinned.FindByPredicate([Mesh](const FSomaFluidSkinned& Each) { return Each.Mesh.Get() == Mesh; }) : nullptr;
			if (Known && Known->Number == INDEX_NONE)
			{
				Known->Number = Is.Numbers++;
			}
			Is.Solver.LiesOn(Put, Is.PutsOn.Off, Known ? Known->Number : INDEX_NONE, Is.PutsOn.Vertex);
		}
		if (const FSomaLiquidLook& Look = Liquids[Liquid].Look; Look.Veins > 0.f)
		{
			// (cut out of the stone where and when it leaves its mouth; and no finer than its particles can show)
			Is.Solver.Veins[Put] = SomaFluidVeins::Of(At + Velocity * double(LeavesIn), Is.Clock + double(LeavesIn), Velocity, FMath::Max(Look.VeinsApart, 2.25f * Is.Solver.Spacing));
		}
		if (Is.Cutting.IsSet())
		{
			Is.Solver.SetCutFrom(Put, Is.Cutting.GetValue());
		}
	}
	return Put != INDEX_NONE;
}

bool USomaFluidComponent::AddFrozen(int32 Liquid, const FVector& At, const FVector& Velocity, float Cold, float StaysFor, bool bSet, float LeavesIn)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	const float Hardens = Liquids.IsValidIndex(Liquid) ? FMath::Clamp(Liquids[Liquid].Behaviour.Hardens, 0.f, 1.f) : 0.f;
	Is.PutsCold = FMath::Clamp(Cold, 0.f, 1.f) * Hardens;
	Is.PutsStays = FMath::Max(StaysFor, 1.e-3f) * (bSet && Is.PutsCold >= 1.f ? 1.f : -1.f);
	const bool bPut = AddParticle(Liquid, At, Velocity, LeavesIn);
	Is.PutsCold = Is.PutsStays = 0.f;
	return bPut;
}

bool USomaFluidComponent::AddLying(int32 Liquid, const FVector& At, const FVector& Velocity, const FVector& Off, const USkinnedMeshComponent* Mesh, int32 Vertex)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	Is.PutsOn = { FVector3f(Off), Mesh, Vertex };
	const bool bPut = AddParticle(Liquid, At, Velocity);
	Is.PutsOn = FSomaFluidLain();
	return bPut;
}

int32 USomaFluidComponent::HasRoomFor(int32 Awake) const
{
	const FSomaFluidState& Is = *State;
	return FMath::Min(MostParticles + Is.Woken - Awake, MostParticles + FMath::Max(MostAtRest, 0) - Awake - Is.Away.Num());
}

double USomaFluidComponent::GetClock() const
{
	return State.IsValid() ? State->Clock : 0.0;
}

float USomaFluidComponent::Pour(int32 Liquid, FVector At, FVector Velocity, float Volume)
{
	// A gob: particles a spacing apart on a grid, the ones nearest the place first, as many as make up the volume.
	const float Apart = State.IsValid() && State->HasAny() ? State->Solver.Spacing : FMath::Clamp(ParticleSize, SomaFluidFinest, SomaFluidCoarsest);
	const int32 Wanted = FMath::RoundToInt32(Volume / (Apart * Apart * Apart));
	if (Wanted <= 0)
	{
		return 0.f;
	}
	const int32 Side = FMath::CeilToInt32(FMath::Pow(float(Wanted) * 0.75f / UE_PI, 1.f / 3.f)) + 1;
	TArray<FIntVector> Places;
	for (int32 z = -Side; z <= Side; ++z)
	{
		for (int32 y = -Side; y <= Side; ++y)
		{
			for (int32 x = -Side; x <= Side; ++x)
			{
				Places.Add(FIntVector(x, y, z));
			}
		}
	}
	Places.Sort([](const FIntVector& L, const FIntVector& R)
	{
		const int32 FarL = L.X * L.X + L.Y * L.Y + L.Z * L.Z, FarR = R.X * R.X + R.Y * R.Y + R.Z * R.Z;
		return FarL != FarR ? FarL < FarR : L.Z != R.Z ? L.Z < R.Z : L.Y != R.Y ? L.Y < R.Y : L.X < R.X;
	});
	int32 Put = 0;
	MakeRoomFor(Wanted);
	for (int32 i = 0; i < Places.Num() && Put < Wanted; ++i)
	{
		if (!AddParticle(Liquid, At + FVector(Places[i]) * double(Apart), Velocity))
		{
			break;
		}
		++Put;
	}
	return float(Put) * Apart * Apart * Apart;
}

int32 USomaFluidComponent::PourAt(int32 Liquid, TConstArrayView<FVector> At, TConstArrayView<FVector> Velocity, bool bAllOrNone)
{
	const FSomaFluidState& Is = State.IsValid() ? *State : Has();
	int32 Put = 0;
	MakeRoomFor(At.Num());
	if (bAllOrNone && HasRoomFor((Is.bStepAsked ? Is.CountAsked : Is.Solver.Num()) + Is.Poured.Num() - Is.RoomToCome) < At.Num())
	{
		return 0;
	}
	while (Put < At.Num() && AddParticle(Liquid, At[Put], Velocity.Num() == At.Num() ? Velocity[Put] : Velocity.Num() > 0 ? Velocity[0] : FVector::ZeroVector))
	{
		++Put;
	}
	return Put;
}

int32 USomaFluidComponent::PourCut(int32 Liquid, TConstArrayView<FVector> At, TConstArrayView<FVector4f> From, const FVector& Velocity)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	if (!Liquids.IsValidIndex(Liquid) || From.Num() != At.Num())
	{
		return 0;
	}
	MakeRoomFor(At.Num());
	if (HasRoomFor((Is.bStepAsked ? Is.CountAsked : Is.Solver.Num()) + Is.Poured.Num() - Is.RoomToCome) < At.Num())
	{
		return 0;
	}
	Is.CutOut[Liquid] = 2;
	int32 Put = 0;
	for (; Put < At.Num(); ++Put)
	{
		Is.Cutting = From[Put];
		if (!AddParticle(Liquid, At[Put], Velocity))
		{
			break;
		}
	}
	Is.Cutting.Reset();
	return Put;
}

void USomaFluidComponent::LeaveOutWhatIsIn(int32 Liquid)
{
	if (State.IsValid() && State->CutOut.IsValidIndex(Liquid) && State->CutOut[Liquid] != 0)
	{
		State->CutOut[Liquid] = 2;
	}
}

/**
 * What is cut out of a thing that stands in another, as a door does in its frame, would be pushed out of that by the first step, by as much as it stands in it, and be seen to jump. So it is left out: nothing of
 * the thing was seen there. (A surface is solid from both sides and has no inside, and whatever is behind one stays there: this is for what is in a shape or under a skin.)
 */
void FSomaFluidState::SolidsReady()
{
	if (Sorting.IsValid())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidWaitsForSolids);
		Solver.ChipSpent[0] += Sorting.GetResult();
		Sorting = {};
	}
}

void FSomaFluidState::BeginsSkins()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidBeginsSkins);
	for (const FSomaFluidSkin* Each : SkinsToBegin)
	{
		Each->Begins();
	}
	SkinsToBegin.Reset();
}

int32 FSomaFluidState::LeavesOut()
{
	SolidsReady();
	int32 Went = 0;
	for (int32 i = Solver.Num() - 1; i >= 0; --i)
	{
		FSomaFluidTouch Touch;
		if (CutOut.IsValidIndex(Solver.Kind[i]) && CutOut[Solver.Kind[i]] == 2 && Solids.Nearest(Solver.At[i], Solver.At[i], Solver.Spacing, Touch) && Touch.Distance < -0.5f * Solver.Spacing)
		{
			Solver.Remove(i);
			++Went;
		}
	}
	for (uint8& Each : CutOut)
	{
		Each = FMath::Min<uint8>(Each, 1);
	}
	return Went;
}

void USomaFluidComponent::CutAnew(int32 Liquid, const FVector& Middle)
{
	if (!State.IsValid() || !State->CutOut.IsValidIndex(Liquid) || State->CutOut[Liquid] == 0)
	{
		return;
	}
	FSomaFluidSolver& Sim = State->Solver;
	const FVector3f From(State->Origin - Middle);
	if (CVarSomaFluidTrace.GetValueOnGameThread() > 0)
	{
		// How much lower its upper side is by now: the highest of them over each square of two particles by two, before and after.
		TMap<FIntPoint, FVector2f> Tops;
		const auto Raises = [&Tops, Wide = 2.f * Sim.Spacing](const FVector3f& At, int32 Which)
		{
			FVector2f& Top = Tops.FindOrAdd(FIntPoint(FMath::FloorToInt32(At.X / Wide), FMath::FloorToInt32(At.Y / Wide)), FVector2f(-UE_BIG_NUMBER, -UE_BIG_NUMBER));
			Top[Which] = FMath::Max(Top[Which], At.Z);
		};
		for (int32 k = 0; k < Sim.CutFrom.Num(); ++k)
		{
			if (Sim.Kind[k] == Liquid)
			{
				Raises(FVector3f(Sim.CutFrom[k]), 0);
				Raises(Sim.At[k] + From, 1);
			}
		}
		double Before = 0.0, Now = 0.0;
		int32 Of = 0;
		for (const TPair<FIntPoint, FVector2f>& Each : Tops)
		{
			if (Each.Value.X > -UE_BIG_NUMBER && Each.Value.Y > -UE_BIG_NUMBER)
			{
				Before += double(Each.Value.X);
				Now += double(Each.Value.Y);
				++Of;
			}
		}
		float Most = 0.f;
		const float Gone = GetGone(Liquid, Middle, &Most);
		UE_LOG(LogSomaLiquid, Display, TEXT("%s: %s has come to rest: its particles went %.2f cm on the average, %.2f at the most, and its upper side is %.2f cm lower than it was"), *GetPathName(), *Liquids[Liquid].Name.ToString(), Gone, Most,
			(Before - Now) / double(FMath::Max(Of, 1)));
	}
	for (int32 k = 0; k < Sim.CutFrom.Num(); ++k)
	{
		if (Sim.Kind[k] == Liquid)
		{
			Sim.CutFrom[k] = FVector4f(Sim.At[k] + From, Sim.CutFrom[k].W);
		}
	}
}

float USomaFluidComponent::GetGone(int32 Liquid, const FVector& Middle, float* OutMost) const
{
	double Sum = 0.0;
	float Most = 0.f;
	int32 Of = 0;
	if (State.IsValid() && State->CutOut.IsValidIndex(Liquid) && State->CutOut[Liquid] != 0)
	{
		const FSomaFluidSolver& Sim = State->Solver;
		const FVector3f From(State->Origin - Middle);
		for (int32 k = 0; k < Sim.CutFrom.Num(); ++k)
		{
			if (Sim.Kind[k] == Liquid)
			{
				const float Gone = FVector3f::Dist(Sim.At[k] + From, FVector3f(Sim.CutFrom[k]));
				Sum += double(Gone);
				Most = FMath::Max(Most, Gone);
				++Of;
			}
		}
	}
	if (OutMost)
	{
		*OutMost = Most;
	}
	return Of > 0 ? float(Sum / double(Of)) : 0.f;
}

bool USomaFluidComponent::HasSkin(int32 Liquid) const
{
	return State.IsValid() && State->Skinned0.IsValidIndex(Liquid) && State->Skinned0[Liquid] != 0;
}

bool USomaFluidComponent::IsDrawn(int32 Liquid) const
{
	// (what draws it comes into the scene at the end of the frame in which it is told to, and not before its shaders are there: until then there is nothing to be seen of it)
	return HasSkin(Liquid) && !bKeptBack && Skins.IsValidIndex(Liquid) && Skins[Liquid] && Skins[Liquid]->SceneProxy;
}

void USomaFluidComponent::KeepBack(bool bBack)
{
	bKeptBack = bBack;
	for (const TArray<TObjectPtr<USomaFluidSurfaceComponent>>* const All : { &Skins, &Rested })
	{
		for (USomaFluidSurfaceComponent* Each : *All)
		{
			if (Each)
			{
				Each->SetHiddenInGame(bBack);
			}
		}
	}
}

float USomaFluidComponent::GetOrbRadius(float Volume)
{
	return FMath::Pow(0.75f * FMath::Max(Volume, 0.f) / UE_PI, 1.f / 3.f);
}

int32 USomaFluidComponent::Throw(int32 Liquid, FVector From, FVector Velocity, float Volume, FName Kind, AActor* By)
{
	const double Speed = Velocity.Size();
	if (!Liquids.IsValidIndex(Liquid) || Volume <= 0.f || Speed < 1.0)
	{
		return 0;
	}
	// (steps that are being worked out are not waited for: Pour's particles go in when those are taken up)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	if (Speed > double(Is.Solver.TopSpeed))
	{
		UE_LOG(LogSomaLiquid, Warning, TEXT("%s: an orb was thrown at %.0f cm/s, and no liquid goes faster than %.0f (FSomaFluidSolver::TopSpeed): it falls short"), *GetPathName(), Speed, Is.Solver.TopSpeed);
	}
	const uint8 Mark = Is.Orbs.Begins(Liquid, Kind, By, From, Velocity, double(GetOrbRadius(Volume)), Is.Clock);
	if (Mark == 0)
	{
		return 0;
	}
	Is.Throwing = Mark;
	const float Put = Pour(Liquid, From, Velocity, Volume);
	Is.Throwing = 0;
	return Is.Orbs.Ends(Mark, FMath::RoundToInt32(Put / GetParticleVolume()));
}

/** Whose each of the clouds is that were solid to the last steps (Lay): somebody's skin, what they wear, a head that is a mesh of its own. (Nobody's: a sheet that is drawn afresh each frame.) */
struct FSomaFluidWhose
{
	struct FOn
	{
		FSomaFluidSkinned* Each = nullptr;
		AActor* Body = nullptr;
	};
	TArray<FOn, TInlineAllocator<16>> On;
	const FSomaFluidSolids& Lay;

	FSomaFluidWhose(FSomaFluidState& Is, const FSomaFluidSolids& InLay) : Lay(InLay)
	{
		On.SetNum(Lay.NumClouds);
		for (FSomaFluidSkinned& Each : Is.Skinned)
		{
			const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
			for (int32 c = 0; c < Lay.NumClouds && Mesh && Each.Number != INDEX_NONE; ++c)
			{
				if (Lay.Clouds[c].Tag == Each.Number)
				{
					On[c].Each = &Each;
					On[c].Body = Mesh->GetOwner();
				}
			}
		}
	}

	/** By which of them a place on something solid is somebody's: the one it is on, or, where that is a sheet drawn close over a body, one of whoever is under it. INDEX_NONE: it is on none of them. */
	int32 CloudAt(const FSomaFluidTouch& Touch, const FVector3f& Place) const
	{
		int32 Cloud = Lay.IsCloud(Touch.Solid) ? Touch.Solid : int32(INDEX_NONE);
		for (int32 c = 0; c < Lay.NumClouds && Cloud != INDEX_NONE && !On[Cloud].Body; ++c)
		{
			bool bUnder = false;
			if (On[c].Body)
			{
				Lay.EachNear(c, Place, SomaFluidUnder, [&bUnder](int32, float) { bUnder = true; });
			}
			Cloud = bUnder ? c : Cloud;
		}
		return Cloud;
	}
};

void USomaFluidComponent::LooksAtOrbs(const FSomaFluidSolids& Lay)
{
	// What the last steps made of the orbs that are about. (Lay: what was solid to those steps. The liquid is as they left it: none has been added or taken out since.)
	FSomaFluidState& Is = *State;
	if (!Is.Orbs.IsAny())
	{
		return;
	}
	const FSomaFluidWhose Whose(Is, Lay);
	// (a thing goes by the component's own number, GatherLevel; most of an orb strikes one and the same)
	int32 LastTag = INDEX_NONE;
	UPrimitiveComponent* LastThing = nullptr;
	Is.Orbs.Looks(Is.Solver, Lay, Is.Origin, Is.Clock, [this, &Lay, &Whose, &Is, &LastTag, &LastThing](const FSomaFluidTouch& Touch, const FVector3f& Place, bool bClosely)
	{
		FSomaFluidOrbs::FWhere Where;
		// (a sheet that is drawn close over a body: whoever is under it is struck)
		const int32 Cloud = Whose.CloudAt(Touch, Place);
		if (Cloud == INDEX_NONE)
		{
			if (const int32 Tag = bClosely ? Lay.TagOf(Touch.Solid) : int32(INDEX_NONE); Tag != INDEX_NONE)
			{
				if (Tag != LastTag)
				{
					LastTag = Tag;
					LastThing = nullptr;
					for (const FSomaFluidFound& Each : Is.Seen)
					{
						if (UPrimitiveComponent* Thing = Each.Thing.Get(); Thing && int32(Thing->GetUniqueID()) == Tag)
						{
							LastThing = Thing;
							break;
						}
					}
				}
				Where.Mesh = LastThing;
			}
			return Where;
		}
		Where.Body = Whose.On[Cloud].Body;
		if (bClosely && Where.Body)
		{
			Where.Mesh = Whose.On[Cloud].Each->Mesh.Get();
			// (which part of a body a place is at is looked for only once one has been struck)
			const TArray<int32>& Vertices = Lay.Clouds[Cloud].Vertex;
			Where.Bone = BoneAt(*Whose.On[Cloud].Each, Cloud == Touch.Solid && Vertices.IsValidIndex(Touch.Element) ? Vertices[Touch.Element] : int32(INDEX_NONE), FVector(Place) + Is.Origin);
		}
		return Where;
	}, Is.OrbsStruck, Is.OrbsBurst);
}

bool USomaFluidComponent::FindTouch(int32 Liquid, const FVector& To, float Within, FSomaLiquidTouch& OutTouch) const
{
	if (!State.IsValid())
	{
		return false;
	}
	SomaFluidSettled(*State);
	FSomaFluidState& Is = *State;
	const FSomaFluidSolver& Sim = Is.Solver;
	const FVector3f Place(To - Is.Origin);
	const auto On = [&Sim](int32 i) { return Sim.At[i] - Sim.Touches[i].Faces * Sim.Touches[i].Distance; };
	float Least = FMath::Square(FMath::Max(Within, 0.f));
	int32 Nearest = INDEX_NONE;
	for (int32 i = 0; i < FMath::Min(Sim.Num(), Sim.Touches.Num()); ++i)
	{
		if (int32(Sim.Kind[i]) != Liquid || Sim.Touches[i].Solid == INDEX_NONE)
		{
			continue;
		}
		if (const float Off = FVector3f::DistSquared(On(i), Place); Off <= Least)
		{
			Least = Off;
			Nearest = i;
		}
	}
	if (Nearest == INDEX_NONE)
	{
		return false;
	}
	const FSomaFluidTouch& Touch = Sim.Touches[Nearest];
	const FSomaFluidWhose Whose(Is, Is.SolidsOfStep());
	const int32 Cloud = Whose.CloudAt(Touch, On(Nearest));
	OutTouch.At = FVector(On(Nearest)) + Is.Origin;
	OutTouch.Faces = FVector(Touch.Faces);
	OutTouch.Going = FVector(Touch.Going);
	OutTouch.Off = FMath::Sqrt(Least);
	OutTouch.Body = Cloud != INDEX_NONE ? Whose.On[Cloud].Body : nullptr;
	return true;
}

bool USomaFluidComponent::Stirs(const FBox& In, float Speed, float Within, int32 But) const
{
	if (!State.IsValid() || State->Solver.Num() == 0 || !In.IsValid)
	{
		return false;
	}
	// (Steps that are on the chip leave all that is read here as it was when they were sent, until this component's own tick takes them up. Whereabouts it is was found when what is solid to it was gathered.)
	const FSomaFluidSolver& Sim = State->Solver;
	const FBox3f Here(FVector3f(In.Min - State->Origin), FVector3f(In.Max - State->Origin));
	if (State->Whereabouts.Round.IsValid && !State->Whereabouts.IsNear(Here.ExpandBy(FMath::Max(Within, 0.f) * Sim.Fastest)))
	{
		return false;
	}
	for (int32 i = 0; i < Sim.Num(); ++i)
	{
		if (int32(Sim.Kind[i]) != But && Sim.Going[i].SizeSquared() > Speed * Speed && !Sim.InPipe(i))
		{
			const FVector3f &At = Sim.At[i], To = At + Sim.Going[i] * FMath::Max(Within, 0.f);
			if (Here.Intersect(FBox3f(At.ComponentMin(To), At.ComponentMax(To))))
			{
				return true;
			}
		}
	}
	return false;
}

void USomaFluidComponent::TellsOfPushes()
{
	if (!State.IsValid())
	{
		return;
	}
	const TArray<FSomaLiquidPush> Pushed = MoveTemp(State->Pushed);
	State->Pushed.Reset();
	for (const FSomaLiquidPush& Each : Pushed)
	{
		if (State.IsValid() && IsValid(Each.Mesh))
		{
			OnPushed.Broadcast(Each);
		}
	}
}

void USomaFluidComponent::TellsOfOrbs()
{
	if (!State.IsValid())
	{
		return;
	}
	// (whoever is told may throw another, or take all of the liquid away, and this with it: then there is nothing more to tell of)
	const TArray<FSomaOrbStruck> Struck = MoveTemp(State->OrbsStruck), Burst = MoveTemp(State->OrbsBurst);
	State->OrbsStruck.Reset();
	State->OrbsBurst.Reset();
	const auto MayTell = [this](const FSomaOrbStruck& Each) { return State.IsValid() && (!Each.Body || IsValid(Each.Body)); };
	for (const FSomaOrbStruck& Each : Struck)
	{
		if (MayTell(Each))
		{
			OnOrbStruck.Broadcast(Each);
		}
	}
	for (const FSomaOrbStruck& Each : Burst)
	{
		if (MayTell(Each))
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: orb %d (%s, liquid %d) has burst on %s: %.0f cm3 of it (%.0f%%)%s, after %.2f s in the air, at %.0f %.0f %.0f, coming at %.0f cm/s"), *GetPathName(), Each.Orb, *Each.Kind.ToString(), Each.Liquid,
				Each.Body ? *GetNameSafe(Each.Body) : Each.Mesh ? *GetNameSafe(Each.Mesh->GetOwner()) : TEXT("the level"), Each.Volume, 100.f * Each.Share,
				Each.Bones.IsEmpty() ? TEXT("") : *(TEXT(" on ") + FString::JoinBy(Each.Bones, TEXT(", "), [](const FName& Bone) { return Bone.ToString(); })), Each.Flew, Each.At.X, Each.At.Y, Each.At.Z, Each.Going.Size());
			Splats(Each);
		}
		// (what it leaves on somebody is a wash, and that is told as well: OnWashed)
		if (MayTell(Each))
		{
			OnOrbBurst.Broadcast(Each);
		}
	}
}

bool USomaFluidComponent::IsInWay(const FVector& From, const FVector& To, double Radius) const
{
	// Whether anything that is solid to the liquid (GatherLevel, and bodies) lies between two places, for a ball that goes from the one to the other.
	const UWorld* World = GetWorld();
	const FVector Way = To - From;
	const double Long = Way.Size();
	if (!World || Long < 1.e-3)
	{
		return false;
	}
	TArray<FOverlapResult> Hits;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(SomaFluidOrb), false);
	World->OverlapMultiByObjectType(Hits, (From + To) * 0.5, FQuat::FindBetweenNormals(FVector::UpVector, Way / Long), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects),
		FCollisionShape::MakeCapsule(float(Radius), float(0.5 * Long + Radius)), Params);
	return Hits.ContainsByPredicate([this](const FOverlapResult& Hit)
	{
		const UPrimitiveComponent* Thing = Hit.GetComponent();
		return Thing && (State->Bodied.Contains(Thing->GetOwner()) || Thing->GetCollisionResponseToChannel(ECC_PhysicsBody) == ECR_Block);
	});
}

float USomaFluidComponent::GetParticleVolume() const
{
	const float Apart = State.IsValid() && State->HasAny() ? State->Solver.Spacing : FMath::Clamp(ParticleSize, SomaFluidFinest, SomaFluidCoarsest);
	return Apart * Apart * Apart;
}

float USomaFluidComponent::GoesFor(float DeltaTime) const
{
	const float Dt = FMath::Min(DeltaTime, 0.1f);
	return State.IsValid() ? State->Solver.WillGo(Dt) : Dt;
}

int32 USomaFluidComponent::GetNumParticles() const
{
	return State.IsValid() ? State->Solver.Num() + State->Away.Num() : 0;
}

int32 USomaFluidComponent::GetNumAway() const
{
	return State.IsValid() ? State->Away.Num() : 0;
}

void USomaFluidComponent::Wake(FBox In)
{
	const UWorld* World = GetWorld();
	if (!World || !In.IsValid || !State.IsValid())
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	State->Wanted.RemoveAll([Now](const TPair<FBox, double>& Each) { return Now - Each.Value > 1.0 || Now < Each.Value; });
	if (TPair<FBox, double>* Same = State->Wanted.FindByPredicate([&In](const TPair<FBox, double>& Each) { return Each.Key.IsInside(In) || Each.Key == In; }))
	{
		Same->Value = Now;
		return;
	}
	State->Wanted.Emplace(In, Now);
}

bool USomaFluidComponent::IsPourAway(const FVector& Mouth, float Round) const
{
	return State.IsValid() && State->Away.HoldsPour(Mouth, double(Round + State->Solver.Spacing));
}

float USomaFluidComponent::GetLooseVolume() const
{
	// (while steps are on the graphics chip: as it was when they were sent)
	return !State.IsValid() ? 0.f : (State->bStepAsked ? State->LooseAsked : State->Solver.VolumeOfAll()) + State->Solver.Volume() * float(State->Away.Num());
}

void USomaFluidComponent::GetWhere(int32& OnBodies, int32& OnThings, int32& InAir) const
{
	// (as the last steps left it: when none of it is left, or all of it lies at rest and is put away, there are no steps, and nothing is counted anew)
	const bool bGoes = State.IsValid() && State->Solver.Num() > 0;
	OnBodies = bGoes ? State->OnBodies : 0;
	OnThings = bGoes ? State->OnThings : 0;
	InAir = bGoes ? State->InAir : 0;
	if (State.IsValid() && State->Away.NumPieces() > 0)
	{
		int32 AwayOnThings = 0, AwayInAir = 0;
		State->Away.Where(AwayOnThings, AwayInAir);
		OnThings += AwayOnThings;
		InAir += AwayInAir;
	}
}

void USomaFluidComponent::GetGone(int32& IntoPools, int32& ForRoom) const
{
	IntoPools = State.IsValid() ? State->IntoPools : 0;
	ForRoom = State.IsValid() ? State->ForRoom : 0;
}

static FSomaFluidState::FPlace SomaFluidPlaceOf(const FVector& Middle, const FVector& HalfSize, float Yaw, int32 Number)
{
	FSomaFluidState::FPlace Is{ Middle, HalfSize.GetAbs(), 0.0, 1.0, Number };
	FMath::SinCos(&Is.Sin, &Is.Cos, FMath::DegreesToRadians(double(Yaw)));
	return Is;
}

/** The number of a drain, a basin or a pull, counted over all liquids that there are: whoever was given one may still have it when that liquid is gone, and in the next one it is nobody's. */
static int32 SomaFluidNextNumber()
{
	static int32 Given = 0;
	return ++Given;
}

int32 USomaFluidComponent::AddDrain(FVector Middle, FVector HalfSize, float Yaw)
{
	// (as AddPull: steps that are being worked out are not waited for)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	++Is.DrainsMade;
	return Is.Drains.Add_GetRef(SomaFluidPlaceOf(Middle, HalfSize, Yaw, SomaFluidNextNumber())).Number;
}

void USomaFluidComponent::RemoveDrain(int32 Drain)
{
	if (State.IsValid())
	{
		State->Drains.RemoveAll([Drain](const FSomaFluidState::FPlace& Each) { return Each.Number == Drain; });
	}
}

bool USomaFluidComponent::SetDrain(int32 Drain, FVector Middle, FVector HalfSize, float Yaw)
{
	FSomaFluidState::FPlace* Is = State.IsValid() ? State->Drains.FindByPredicate([Drain](const FSomaFluidState::FPlace& Each) { return Each.Number == Drain; }) : nullptr;
	if (Is)
	{
		*Is = SomaFluidPlaceOf(Middle, HalfSize, Yaw, Drain);
	}
	return Is != nullptr;
}

int32 USomaFluidComponent::AddBasin(FVector Middle, FVector HalfSize, float Yaw)
{
	// (as AddPull: steps that are being worked out are not waited for)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	return Is.Basins.Add_GetRef(SomaFluidPlaceOf(Middle, HalfSize, Yaw, SomaFluidNextNumber())).Number;
}

void USomaFluidComponent::RemoveBasin(int32 Basin)
{
	if (State.IsValid())
	{
		State->Basins.RemoveAll([Basin](const FSomaFluidState::FPlace& Each) { return Each.Number == Basin; });
	}
}

int32 USomaFluidComponent::AddPull(const FSomaFluidPull& Pull)
{
	// (steps that are being worked out have what they were given, and are not waited for)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	FSomaFluidState::FPull& Made = Is.Pulls.AddDefaulted_GetRef();
	Made.Is = Pull;
	Made.Number = SomaFluidNextNumber();
	return Made.Number;
}

bool USomaFluidComponent::SetPull(int32 Pull, const FSomaFluidPull& To)
{
	FSomaFluidState::FPull* Each = State.IsValid() ? State->Pulls.FindByPredicate([Pull](const FSomaFluidState::FPull& One) { return One.Number == Pull; }) : nullptr;
	if (Each)
	{
		Each->Is = To;
		Each->bGoesAlong = false;
	}
	return Each != nullptr;
}

void USomaFluidComponent::RemovePull(int32 Pull)
{
	if (State.IsValid())
	{
		State->Pulls.RemoveAll([Pull](const FSomaFluidState::FPull& Each) { return Each.Number == Pull; });
	}
}

float USomaFluidComponent::GetPulled(int32 Pull, FVector* OutMiddle, FVector* OutGoing) const
{
	const FSomaFluidState::FPull* Each = State.IsValid() ? State->Pulls.FindByPredicate([Pull](const FSomaFluidState::FPull& One) { return One.Number == Pull; }) : nullptr;
	if (Each && OutMiddle)
	{
		*OutMiddle = Each->Middle;
	}
	if (Each && OutGoing)
	{
		*OutGoing = Each->Going;
	}
	return Each ? Each->Has : 0.f;
}

int32 USomaFluidComponent::GetNumPulls() const
{
	return State.IsValid() ? State->Pulls.Num() : 0;
}

void USomaFluidComponent::TakePulled(int32 Pull, float Volume)
{
	if (FSomaFluidState::FPull* Each = State.IsValid() ? State->Pulls.FindByPredicate([Pull](const FSomaFluidState::FPull& One) { return One.Number == Pull; }) : nullptr)
	{
		Each->Takes += FMath::Max(Volume, 0.f);
	}
}

int32 USomaFluidComponent::GetDried() const
{
	return State.IsValid() ? State->Dried : 0;
}

void USomaFluidComponent::KeepPulls(float Dt)
{
	// What each pull holds, as the last steps left it; and out of that goes what is to go. (Where the rods were at those steps' end the solver still knows.)
	FSomaFluidState& Is = *State;
	FSomaFluidSolver& Sim = Is.Solver;
	const float Each = Sim.Volume();
	for (FSomaFluidState::FPull& Pull : Is.Pulls)
	{
		Pull.Has = 0.f;
		Pull.Middle = Pull.Going = FVector::ZeroVector;
	}
	// (Which of them each of those is now that the last steps had: one that has gone since is nobody's, and one that has come is looked at after the next.)
	TArray<int32, TInlineAllocator<8>> Whose;
	for (int32 n = 0; n < Sim.Pulls.Num(); ++n)
	{
		const int32 Number = Is.PullsOfStep.IsValidIndex(n) ? Is.PullsOfStep[n] : INDEX_NONE;
		Whose.Add(Is.Pulls.IndexOfByPredicate([Number](const FSomaFluidState::FPull& One) { return One.Number == Number; }));
	}
	for (int32 n = 0; n < Sim.Pulls.Num(); ++n)
	{
		if (Whose[n] == INDEX_NONE || Is.Pulls[Whose[n]].Takes < Each)
		{
			continue;
		}
		FSomaFluidState::FPull& Pull = Is.Pulls[Whose[n]];
		TArray<TPair<float, int32>> Holds;
		TArray<TArray<TPair<float, int32>>> Found;
		Found.SetNum(SomaFluidRuns(Sim.Num()));
		SomaFluidInRuns(TEXT("SomaFluidPulled"), Sim.Num(), [&Sim, &Found, n](int32 Which, int32 First, int32 End)
		{
			FVector3f Off, Goes;
			float Wide = 0.f;
			FSomaFluidHolds Holds(Sim);
			for (int32 i = First; i < End; ++i)
			{
				if (Holds.By(i) == n)
				{
					Found[Which].Emplace(Sim.Pulls[n].ShareAt(Sim.At[i], 0.f, Off, Wide, Goes), i);
				}
			}
		});
		for (const TArray<TPair<float, int32>>& Each1 : Found)
		{
			Holds.Append(Each1);
		}
		Holds.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& B) { return A.Key < B.Key; });
		Holds.SetNum(FMath::Min(Holds.Num(), FMath::FloorToInt32(Pull.Takes / Each)));
		// (from the last on: each that goes gives its number to the last there is)
		Holds.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& B) { return A.Value > B.Value; });
		for (const TPair<float, int32>& One : Holds)
		{
			Sim.Remove(One.Value);
		}
		Pull.Takes = Holds.Num() > 0 ? Pull.Takes - Each * float(Holds.Num()) : 0.f;
	}
	// (What a pull holds has not come out yet: it is out from when it is let go of. So what a creature has lost goes before any of itself does, where the
	// oldest makes room, and dries up DriesIn after that. Looked through in runs of the same length each time, on many threads, and what those have found
	// in their order: so it comes out the same on however many there are.)
	constexpr float JustOut = 1.e-3f;
	struct FHeld
	{
		FVector Middle = FVector::ZeroVector, Going = FVector::ZeroVector;
		int32 Num = 0;
	};
	const int32 Pulls = Sim.Pulls.Num(), Goers = Pulls > 0 ? Sim.Num() : 0;
	// (shorter ones: each particle is held against every rod of a creature)
	constexpr int32 Few = 256;
	TArray<FHeld> Held;
	Held.SetNum(Pulls * SomaFluidRuns(Goers, Few));
	SomaFluidInRuns(TEXT("SomaFluidHeld"), Goers, [&Sim, &Held, Pulls, JustOut](int32 Which, int32 First, int32 End)
	{
		TArray<FHeld, TInlineAllocator<8>> Mine;
		Mine.SetNum(Pulls);
		FSomaFluidHolds Holds(Sim);
		for (int32 i = First; i < End; ++i)
		{
			if (const int32 By = Holds.By(i); By != INDEX_NONE)
			{
				++Mine[By].Num;
				Mine[By].Middle += FVector(Sim.At[i]);
				Mine[By].Going += FVector(Sim.Going[i]);
				Sim.Age[i] = FMath::Min(Sim.Age[i], JustOut);
			}
		}
		for (int32 n = 0; n < Pulls; ++n)
		{
			Held[Which * Pulls + n] = Mine[n];
		}
	}, Few);
	for (int32 n = 0; n < Held.Num(); ++n)
	{
		if (Whose[n % Pulls] == INDEX_NONE)
		{
			continue;
		}
		FSomaFluidState::FPull& Pull = Is.Pulls[Whose[n % Pulls]];
		Pull.Has += float(Held[n].Num);
		Pull.Middle += Held[n].Middle;
		Pull.Going += Held[n].Going;
	}
	const double Goes = double(Sim.WillGo(Dt));
	for (FSomaFluidState::FPull& Pull : Is.Pulls)
	{
		const double Over = 1.0 / FMath::Max(double(Pull.Has), 1.0);
		Pull.Middle = Pull.Middle * Over + Is.Origin;
		Pull.Going *= Over;
		Pull.Has *= Each;
		if (Pull.Is.bToItsMiddle && Pull.Is.Rods.Num() > 0 && (Pull.Has > 0.f || !Pull.bGoesAlong))
		{
			// (One that draws what it holds toward the middle of that goes along with it, and nobody need tell it where it is: to where that will be at the end of the next steps, as it goes now. For
			// its first ones it goes on from where it was put.)
			FSomaFluidPull::FRod& Rod = Pull.Is.Rods[0];
			Rod.GoesA = Rod.GoesB = Pull.Has > 0.f ? FVector3f(Pull.Going) : Rod.GoesA;
			Rod.A = Rod.B = (Pull.Has > 0.f ? FVector3f(Pull.Middle) : Rod.A) + Rod.GoesA * float(Goes);
			Pull.bGoesAlong = true;
		}
	}
}

bool USomaFluidComponent::Chill_Implementation(const FSomaCold& Cold)
{
	if (!State.IsValid() || Freezes <= 0.f || Cold.Much == 0.f)
	{
		return false;
	}
	// (Whatever is being worked out just now is not waited for: where the liquid was before that is near enough to say whether any of it is there, and it goes in once that is taken up.)
	FSomaFluidState& Is = *State;
	const FSomaColdReach Reaches(Cold);
	const auto Gets = [this, &Is, &Reaches, bWarm = Cold.Much < 0.f](const FSomaFluidSolver& In, int32 i)
	{
		const FSomaLiquid* Its = Liquids.IsValidIndex(In.Kind[i]) ? &Liquids[In.Kind[i]] : nullptr;
		return Its && (bWarm ? In.Cold[i] > 0.f : Its->Behaviour.Freezes > 0.f && Its->Behaviour.Hardens > 0.f) && Reaches.At(FVector(In.At[i]) + Is.Origin) > 0.f;
	};
	bool bAny = false;
	for (int32 i = 0; i < Is.Solver.Num() && !bAny; ++i)
	{
		bAny = Gets(Is.Solver, i);
	}
	if (Is.Away.NumPieces() > 0)
	{
		bool bAway = false;
		Is.Away.ForEach([&Gets, &bAway](const FSomaFluidSolver& In, int32 i) { bAway = bAway || Gets(In, i); });
		if (bAway)
		{
			// (a little wider than it is: a cold that is led about is somewhere else in every frame, and what it comes to next is woken with this)
			Wake(Cold.GetBox().ExpandBy(25.0));
			bAny = true;
		}
	}
	if (bAny)
	{
		FSomaCold Mine = Cold;
		Mine.Much *= Cold.Much > 0.f ? Freezes : 1.f;
		Is.Cold.Comes(Mine);
	}
	return bAny;
}

void USomaFluidComponent::HoldFrozen(FVector At, float Round)
{
	if (State.IsValid() && State->Cold.IsAny())
	{
		State->Cold.HoldsAt(At, FMath::Max(Round, 0.f));
	}
}

float USomaFluidComponent::GetFrozen(FVector At, float Round, float& OutSet) const
{
	OutSet = 0.f;
	if (!State.IsValid())
	{
		return -1.f;
	}
	const FSomaFluidSolver& Sim = State->Solver;
	const FVector3f Place(At - State->Origin);
	int32 Num = 0, NumSet = 0;
	float Sum = 0.f;
	for (int32 i = 0; i < Sim.Num(); ++i)
	{
		if (FVector3f::DistSquared(Sim.At[i], Place) <= Round * Round)
		{
			++Num;
			NumSet += Sim.IsSet(i) ? 1 : 0;
			Sum += Sim.Cold[i] / FMath::Max(Liquids.IsValidIndex(Sim.Kind[i]) ? Liquids[Sim.Kind[i]].Behaviour.Hardens : 1.f, 1.e-3f);
		}
	}
	OutSet = Num > 0 ? float(NumSet) / float(Num) : 0.f;
	return Num > 0 ? Sum / float(Num) : -1.f;
}

int32 USomaFluidComponent::GetSet(TArray<FVector>& OutAt) const
{
	OutAt.Reset();
	if (State.IsValid())
	{
		const auto Adds = [this, &OutAt](const FSomaFluidSolver& In, int32 i)
		{
			if (In.IsSet(i))
			{
				OutAt.Add(FVector(In.At[i]) + State->Origin);
			}
		};
		for (int32 i = 0; i < State->Solver.Num(); ++i)
		{
			Adds(State->Solver, i);
		}
		State->Away.ForEach(Adds);
	}
	return OutAt.Num();
}

bool USomaFluidComponent::HasSet() const
{
	if (!State.IsValid())
	{
		return false;
	}
	for (int32 i = 0; i < State->Solver.Num(); ++i)
	{
		if (State->Solver.IsSet(i))
		{
			return true;
		}
	}
	bool bAny = false;
	State->Away.ForEach([&bAny](const FSomaFluidSolver& In, int32 i) { bAny = bAny || In.IsSet(i); });
	return bAny;
}

bool USomaFluidComponent::HasCold() const
{
	return State.IsValid() && State->Cold.IsAny();
}

void USomaFluidComponent::SetAll(int32 InLiquid, float For)
{
	SetWhere(InLiquid, For, [](const FVector&) { return true; });
}

int32 USomaFluidComponent::SetWhere(int32 InLiquid, float For, TFunctionRef<bool(const FVector& At)> Which)
{
	if (!State.IsValid())
	{
		return 0;
	}
	// (what is being worked out just now would have it as it was before)
	SomaFluidSettled(*State);
	const float Hardens = Liquids.IsValidIndex(InLiquid) ? FMath::Clamp(Liquids[InLiquid].Behaviour.Hardens, 0.f, 1.f) : 0.f;
	const float Stays = For < 0.f ? MAX_flt : For;
	int32 Num = 0;
	const auto Does = [&](FSomaFluidSolver& In)
	{
		const int32 Had = Num;
		for (int32 i = 0; i < In.Num(); ++i)
		{
			if (int32(In.Kind[i]) != InLiquid || In.InPipe(i) || In.Stays[i] == Stays || !Which(FVector(In.At[i]) + State->Origin))
			{
				continue;
			}
			++Num;
			In.Sets(i, Stays);
			if (For > 0.f)
			{
				// (its time runs down as that of what is frozen does, and it is as thick at first then: SomaFluidCold.h)
				In.Cold[i] = Hardens;
				State->Cold.HasSome();
			}
		}
		return Num > Had;
	};
	Does(State->Solver);
	// (What is put away is reached there. Set for good it can stay so, for nothing comes of that; for anything else it has to be back.)
	State->Away.Changes([&](FSomaFluidSolver& Keeps) { return Does(Keeps) && For >= 0.f; });
	return Num;
}

int32 USomaFluidComponent::ClearWhere(int32 InLiquid, TFunctionRef<bool(const FVector& At)> Which)
{
	return TakeWhere([InLiquid, &Which](int32 Its, const FVector& At, const FVector& Going, bool bOnBody) { return Its == InLiquid && Which(At); });
}

/** Whether a particle lies on a body, or on a cloth that is drawn: itself, or on more of the liquid that does. */
static bool SomaFluidOnBody(const FSomaFluidState& Is, int32 Index)
{
	const FSomaFluidSolver& Sim = Is.Solver;
	const FSomaFluidSolids& Lay = Is.SolidsOfStep();
	return Lay.IsCloud(Sim.Touches[Index].Solid) || (Sim.Rides[Index] > 0.05f && Lay.IsCloud(Sim.RideSolid[Index]));
}

int32 USomaFluidComponent::TakeWhere(TFunctionRef<bool(int32 InLiquid, const FVector& At, const FVector& Going, bool bOnBody)> Which, float OutFor)
{
	if (!State.IsValid())
	{
		return 0;
	}
	SomaFluidSettled(*State);
	const auto IsToGo = [this, &Which, OutFor](const FSomaFluidSolver& In, int32 i, float For)
	{
		// (what is put away lies on the level)
		return In.Age[i] >= OutFor && Which(int32(In.Kind[i]), FVector(In.At[i]) + State->Origin, FVector(In.Going[i]), &In == &State->Solver && SomaFluidOnBody(*State, i));
	};
	FSomaFluidSolver& Sim = State->Solver;
	int32 Went = 0;
	// (from the last on: each that goes gives its number to the last there is)
	for (int32 i = Sim.Num() - 1; i >= 0; --i)
	{
		if (Sim.HeldBy(i) == INDEX_NONE && IsToGo(Sim, i, 0.f))
		{
			Sim.Remove(i);
			++Went;
		}
	}
	return Went + State->Away.TakesOut(IsToGo, 0.0, MAX_int32, true);
}

float USomaFluidComponent::GetSpacing() const
{
	return State.IsValid() ? State->Solver.Spacing : 0.f;
}

void USomaFluidComponent::KeepCold(float Dt)
{
	FSomaFluidState& Is = *State;
	if (!Is.Cold.IsAny())
	{
		return;
	}
	FSomaFluidHolds Holds(Is.Solver);
	Is.Cold.Keep({ Is.Solver, Is.SolidsOfStep(), Liquids, Is.Origin, [&Is](int32 Part) { return Is.Pushes.IsLoose(Part, Is.bGatheredSince); }, [&Holds](int32 i) { return Holds.By(i) != INDEX_NONE; } }, Dt);
}

void USomaFluidComponent::TellsOfCold()
{
	const UWorld* World = GetWorld();
	FSomaFluidCold::FNews Sets, Gives;
	if (!World || !State.IsValid() || !State->Cold.TakesNews(World->GetTimeSeconds(), Sets, Gives))
	{
		return;
	}
	if (USomaColds* Colds = USomaColds::Of(this))
	{
		// (whoever hears of the one may have taken the liquid away before the other is told)
		const float Each = FMath::Square(State->Solver.Spacing);
		if (Sets.Num > 0)
		{
			Colds->OnIce.Broadcast(nullptr, ESomaIce::Sets, Sets.Sum / double(Sets.Num), Each * float(Sets.Num));
		}
		if (Gives.Num > 0)
		{
			Colds->OnIce.Broadcast(nullptr, ESomaIce::Gives, Gives.Sum / double(Gives.Num), Each * float(Gives.Num));
		}
	}
}

int32 USomaFluidComponent::GetDrained() const
{
	return State.IsValid() ? State->IntoDrains : 0;
}

void USomaFluidComponent::Clear()
{
	if (State.IsValid())
	{
		SomaFluidSettled(*State);
		State->Solver.Empty();
		// (and what was to come in with the next tick)
		State->Poured.Reset();
		State->RoomToCome = 0;
		State->CountAsked = 0;
		State->LooseAsked = 0.f;
		State->Away.TakesOut([](const FSomaFluidSolver& In, int32 i, float For) { return true; }, 0.0, MAX_int32, true);
		State->Orbs.Empty();
		for (FSomaFluidSkinned& Each : State->Skinned)
		{
			for (const int32 v : Each.Touched)
			{
				if (Each.Marked.IsValidIndex(v))
				{
					Each.Marked[v] = 0;
				}
			}
			Each.Touched.Reset();
			Each.TouchedBy.Reset();
		}
		State->OnBodies = State->OnThings = State->InAir = 0;
	}
}

void USomaFluidComponent::ClearLiquid(int32 Liquid)
{
	if (State.IsValid())
	{
		SomaFluidSettled(*State);
		for (int32 i = State->Solver.Num() - 1; i >= 0; --i)
		{
			if (int32(State->Solver.Kind[i]) == Liquid)
			{
				State->Solver.Remove(i);
			}
		}
		State->Away.TakesOut([Liquid](const FSomaFluidSolver& In, int32 i, float For) { return int32(In.Kind[i]) == Liquid; }, 0.0, MAX_int32, true);
		State->Poured.RemoveAll([Liquid](const FSomaFluidPoured& Each) { return Each.Liquid == Liquid; });
	}
}

void USomaFluidComponent::GetOnBodies(TArray<FVector>& OutAt) const
{
	if (State.IsValid())
	{
		SomaFluidSettled(*State);
		for (int32 i = 0; i < State->Solver.Num(); ++i)
		{
			if (SomaFluidOnBody(*State, i))
			{
				OutAt.Add(FVector(State->Solver.At[i]) + State->Origin);
			}
		}
	}
}

int32 USomaFluidComponent::ClearLoose(TFunctionRef<bool(const FVector& At)> Stays)
{
	if (!State.IsValid())
	{
		return 0;
	}
	SomaFluidSettled(*State);
	// (What falls three metres and what a jet carries over fourteen is on its way for a second or so, and an orb for as long as it flies. Soon
	// after its mouth it goes faster than this; what touches nothing and is slow lies on other liquid. From the last on: each that goes gives its
	// number to the last there is.)
	constexpr float OnItsWay = 2.f, LeavesFor = 0.25f, Falls = 30.f;
	const auto IsToGo = [this, &Stays](const FSomaFluidSolver& Of, int32 i, float For)
	{
		const bool bFree = Of.Touches[i].Solid == INDEX_NONE && Of.Rides[i] <= 0.05f, bGoes = Of.Age[i] < LeavesFor || Of.Going[i].SizeSquared() > Falls * Falls;
		const bool bFlies = bFree && (Of.Thrown[i] != 0 || (Of.Age[i] < OnItsWay && bGoes));
		return !bFlies && !State->InBasin(Of.At[i]) && !Stays(FVector(Of.At[i]) + State->Origin);
	};
	FSomaFluidSolver& Sim = State->Solver;
	int32 Went = 0;
	FSomaFluidHolds Holds(Sim);
	for (int32 i = Sim.Num() - 1; i >= 0; --i)
	{
		if (Holds.By(i) == INDEX_NONE && !SomaFluidOnBody(*State, i) && IsToGo(Sim, i, 0.f))
		{
			Sim.Remove(i);
			++Went;
		}
	}
	// (what is put away lies on nobody, and nothing holds it. A stream there is as it was when it went)
	return Went + State->Away.TakesOut(IsToGo, 0.0, MAX_int32, true);
}

void USomaFluidComponent::GetPatches(TArray<FSomaFluidPatch>& OutPatches, float Across) const
{
	OutPatches.Reset();
	if (!State.IsValid() || !State->HasAny())
	{
		return;
	}
	// (Steps that are on the chip leave all that is read here as it was when they were sent, until this component's own tick takes them up.)
	FSomaFluidState& Is = *State;
	const float Wide = FMath::Clamp(Across, 5.f, 1000.f);
	Is.Drying.Patches(Is.Solver, Is.SolidsOfStep(), Is.Origin, Wide, [&Is](int32 i) { return Is.InBasin(Is.Solver.At[i]); }, OutPatches);
	FSomaFluidAbout About;
	LooksWhoSees(About);
	for (FSomaFluidPatch& Each : OutPatches)
	{
		Each.bSeen = About.IsSeen(Each.Box, 0.0);
		Each.AwakeFor = FMath::Min(Each.AwakeFor, Is.Away.AwakeSince(Each.Box, Is.Origin, About.Now));
	}
	Is.Away.ForEachPiece([&Is, &About, &OutPatches, Wide](const FSomaFluidSolver& In, float For, bool bPours)
	{
		TArray<FSomaFluidPatch> Its;
		Is.Drying.Patches(In, FSomaFluidSolids(), Is.Origin, Wide, [&Is, &In](int32 i) { return Is.InBasin(In.At[i]); }, Its);
		for (FSomaFluidPatch& Each : Its)
		{
			// (a stream that waits with its mouth for somebody to come by is no leftover)
			Each.bInUse |= bPours;
			Each.bSeen = About.IsSeen(Each.Box, 0.0);
			Each.AwakeFor = 0.f;
			Each.AwayFor = FMath::Max(For, 1.e-3f);
			Each.Youngest += For;
			Each.LiesStill += For;
		}
		OutPatches.Append(Its);
	}, About.Now);
}

int32 USomaFluidComponent::Dry(const TArray<FSomaFluidPatch>& Of, float Seconds, int32 Most)
{
	if (!State.IsValid() || Of.Num() == 0)
	{
		return 0;
	}
	FSomaFluidState& Is = *State;
	const int32 May = Most > 0 ? Most : MAX_int32;
	int32 Go = 0;
	if (Is.Drying.Picks(Of, true, Is.Origin))
	{
		// (Of what is put away that goes at once which nobody sees. What lies in sight is back in the next frame, and sinks.)
		const double Now = GetWorld()->GetTimeSeconds();
		const auto IsToGo = [&Is](const FSomaFluidSolver& In, int32 i, float For) { return Is.Drying.IsPicked(In.At[i]) && !Is.InBasin(In.At[i]); };
		Go = Is.Away.TakesOut(IsToGo, Now, May);
		Is.Away.Wakes([&Is, &Go, &IsToGo, Seconds, May](FSomaFluidSolver& Keeps, float For)
		{
			const int32 Dries = Go < May ? Is.Drying.Dry(Keeps, FSomaFluidSolids(), [&Keeps, &IsToGo, For](int32 i) { return IsToGo(Keeps, i, For); }, Seconds, May - Go) : 0;
			Go += Dries;
			return Dries > 0;
		}, Now);
	}
	if (Go < May && Is.Drying.Picks(Of, false, Is.Origin))
	{
		Go += Is.Drying.Dry(Is.Solver, Is.SolidsOfStep(), [&Is](int32 i) { return Is.Drying.IsPicked(Is.Solver.At[i]) && !Is.InBasin(Is.Solver.At[i]); }, Seconds, Most > 0 ? May - Go : 0);
	}
	return Go;
}

void USomaFluidComponent::GetParticles(TArray<FVector>& OutAt, TArray<uint8>& OutLiquid) const
{
	OutAt.Reset();
	OutLiquid.Reset();
	if (State.IsValid())
	{
		SomaFluidSettled(*State);
		// (what is still in the pipe it comes out of is not out yet)
		const FSomaFluidSolver& Sim = State->Solver;
		OutAt.Reserve(Sim.Num() + State->Away.Num());
		OutLiquid.Reserve(Sim.Num() + State->Away.Num());
		const auto Tells = [this, &OutAt, &OutLiquid](const FSomaFluidSolver& In, int32 i)
		{
			if (!In.InPipe(i))
			{
				OutAt.Add(FVector(In.At[i]) + State->Origin);
				OutLiquid.Add(In.Kind[i]);
			}
		};
		for (int32 i = 0; i < Sim.Num(); ++i)
		{
			Tells(Sim, i);
		}
		State->Away.ForEach(Tells);
	}
}

void USomaFluidComponent::ForEachIn(const FBox& In, TFunctionRef<void(const FVector& At, uint8 Liquid)> Each) const
{
	if (!State.IsValid() || !In.IsValid)
	{
		return;
	}
	// (Steps that are on the chip leave all that is read here as it was when they were sent, until this component's own tick takes them up.)
	const FBox3f Here(FVector3f(In.Min - State->Origin), FVector3f(In.Max - State->Origin));
	const auto Tells = [this, &Here, &Each](const FSomaFluidSolver& Of, int32 i)
	{
		if (Here.IsInsideOrOn(Of.At[i]) && !Of.InPipe(i))
		{
			Each(FVector(Of.At[i]) + State->Origin, Of.Kind[i]);
		}
	};
	for (int32 i = 0; i < State->Solver.Num(); ++i)
	{
		Tells(State->Solver, i);
	}
	State->Away.ForEach(Tells);
}

void USomaFluidComponent::GetParticleMarks(TArray<uint8>& OutMarks) const
{
	OutMarks.Reset();
	if (State.IsValid())
	{
		SomaFluidSettled(*State);
		const int32 Count = State->Solver.Num();
		OutMarks.Reserve(Count + State->Away.Num());
		const auto Tells = [&OutMarks](const FSomaFluidSolver& In, int32 i)
		{
			if (!In.InPipe(i))
			{
				OutMarks.Add(In.MarkOf(i));
			}
		};
		for (int32 i = 0; i < Count; ++i)
		{
			Tells(State->Solver, i);
		}
		State->Away.ForEach(Tells);
	}
}

const TArray<int32>* USomaFluidComponent::GetTouched(const USkinnedMeshComponent* Mesh, const TArray<uint8>** OutLiquid) const
{
	if (State.IsValid() && Mesh)
	{
		for (const FSomaFluidSkinned& Each : State->Skinned)
		{
			if (Each.Mesh.Get() == Mesh && Each.Touched.Num() > 0)
			{
				if (OutLiquid)
				{
					*OutLiquid = &Each.TouchedBy;
				}
				return &Each.Touched;
			}
		}
	}
	return nullptr;
}

void USomaFluidComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UInstancedStaticMeshComponent* Each : Blobs)
	{
		if (Each)
		{
			Each->DestroyComponent();
		}
	}
	Blobs.Reset();
	for (USomaFluidSurfaceComponent* Each : Skins)
	{
		if (Each)
		{
			Each->DestroyComponent();
		}
	}
	Skins.Reset();
	for (USomaFluidSurfaceComponent* Each : Rested)
	{
		if (Each)
		{
			Each->DestroyComponent();
		}
	}
	Rested.Reset();
	SomaWetCoat::ForgetAll(this);
	if (State.IsValid())
	{
		SomaFluidSettled(*State);
		for (FSomaFluidSkinned& Each : State->Skinned)
		{
			SomaFluidUnwet(Each, this);
		}
	}
	State.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void USomaFluidComponent::Carried(const AActor* Of, const FTransform& By)
{
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	for (TPair<TWeakObjectPtr<const AActor>, FTransform>& Jump : Is.Jumps)
	{
		if (Jump.Key == Of)
		{
			Jump.Value = Jump.Value * By;
			return;
		}
	}
	Is.Jumps.Emplace(Of, By);
}

void USomaFluidComponent::AddOwnSkin(USkeletalMeshComponent* Mesh, const AActor* Of, const TSharedPtr<FSomaFluidSkinOwner>& Owner)
{
	FSomaFluidSkinned New;
	New.Of(*Mesh);
	New.SpaceOf = Mesh;
	New.Owner = Owner;
	New.bOwn = true;
	FString Why;
	if (New.Read(*Mesh, Why))
	{
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: liquid lies on %s of %s, posed here: %d vertices of its level of detail %d"), *GetPathName(), *GetNameSafe(Mesh->GetSkinnedAsset()),
			*GetNameSafe(Of), New.RefAt.Num(), New.Lod);
	}
	else
	{
		// (kept, with nothing to pose, so that it is not tried again every half second)
		UE_LOG(LogSomaLiquid, Display, TEXT("%s: liquid does not lie on %s of %s: %s"), *GetPathName(), *GetNameSafe(Mesh->GetSkinnedAsset()), *GetNameSafe(Of), *Why);
	}
	State->Skinned.Add(MoveTemp(New));
}

bool USomaFluidComponent::MayLieOn(const USkeletalMeshComponent& Mesh) const
{
	const AActor* Whose = Mesh.GetOwner();
	return Whose && Mesh.IsRegistered() && Mesh.IsVisible() && !Whose->IsHidden() && Mesh.GetSkinnedAsset() && !Mesh.ComponentHasTag(PoursThroughTag)
		&& (Whose->IsA<APawn>() || Mesh.ComponentHasTag(LiesOnTag) || Whose->ActorHasTag(LiesOnTag));
}

void USomaFluidComponent::FindSkins()
{
	for (TObjectIterator<USkeletalMeshComponent> It; It; ++It)
	{
		USkeletalMeshComponent* Mesh = *It;
		if (!IsValid(Mesh) || Mesh->GetWorld() != GetWorld() || !MayLieOn(*Mesh))
		{
			continue;
		}
		const AActor* Whose = Mesh->GetOwner();
		for (const AActor* Each = Whose; Each; Each = Each->GetAttachParentActor())
		{
			State->Bodied.Add(Each);
		}
		if (!State->Skinned.ContainsByPredicate([Mesh](const FSomaFluidSkinned& Each) { return Each.Mesh.Get() == Mesh; }))
		{
			AddOwnSkin(Mesh, Whose);
			AddTickPrerequisiteComponent(Mesh);
		}
	}
}

TSharedPtr<FSomaFluidLimbs> USomaFluidComponent::LimbsOf(FSomaFluidSkinned& Each)
{
	const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
	USkeletalMeshComponent* Leads = Mesh ? Cast<USkeletalMeshComponent>(Mesh->LeaderPoseComponent.IsValid() ? Mesh->LeaderPoseComponent.Get() : Each.Mesh.Get()) : nullptr;
	if (!Leads || !Leads->GetPhysicsAsset())
	{
		return nullptr;
	}
	// (meshes that go by the same bones are pushed as one)
	for (const FSomaFluidSkinned& Other : State->Skinned)
	{
		if (Other.Limbs.IsValid() && Other.Limbs->GetMesh() == Leads)
		{
			return Other.Limbs;
		}
	}
	return MakeShared<FSomaFluidLimbs>(Leads);
}

void USomaFluidComponent::PartsOf(FSomaFluidSkinned& Each, const FSomaFluidLimbs& Limbs, TArray<int32>& Out)
{
	// Each corner goes with the bone that has most of it, or the nearest above that which has a body in physics.
	Out.Init(0, Each.NumVerts);
	const USkinnedAsset* Asset = Each.Mesh.IsValid() ? Each.Mesh->GetSkinnedAsset() : nullptr;
	if (!Asset || Each.Bones.Num() != 4 * Each.NumVerts || Each.Weights.Num() != Each.Bones.Num())
	{
		return;
	}
	TMap<FName, int32> ByBone;
	for (int32 Part = 0; Part < Limbs.Num(); ++Part)
	{
		FName Bone;
		FVector Place;
		if (Limbs.Get(Part, Bone, Place))
		{
			ByBone.Add(Bone, Part);
		}
	}
	const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
	TArray<int32> OfBone;
	OfBone.Init(0, Skeleton.GetNum());
	for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
	{
		const int32* Own = ByBone.Find(Skeleton.GetBoneName(Bone));
		const int32 Above = Skeleton.GetParentIndex(Bone);
		OfBone[Bone] = Own ? *Own : OfBone.IsValidIndex(Above) ? OfBone[Above] : 0;
	}
	for (int32 Corner = 0; Corner < Each.NumVerts; ++Corner)
	{
		int32 Most = 4 * Corner;
		for (int32 k = Most + 1; k < 4 * Corner + 4; ++k)
		{
			Most = Each.Weights[k] > Each.Weights[Most] ? k : Most;
		}
		Out[Corner] = OfBone.IsValidIndex(Each.Bones[Most]) ? OfBone[Each.Bones[Most]] : 0;
	}
}

FName USomaFluidComponent::BoneAt(FSomaFluidSkinned& Each, int32 Corner, const FVector& At)
{
	const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
	const USkeletalMeshComponent* Its = Mesh ? Cast<USkeletalMeshComponent>(Mesh->LeaderPoseComponent.IsValid() ? Mesh->LeaderPoseComponent.Get() : Mesh) : nullptr;
	FClosestPointOnPhysicsAsset Nearest;
	if (Its && Its->GetPhysicsAsset() && Its->GetClosestPointOnPhysicsAsset(At, Nearest, false))
	{
		return Nearest.BoneName;
	}
	return Mesh ? Mesh->FindClosestBone(At) : FName();
}

void USomaFluidComponent::WashOver(AActor* Of, const FSomaLiquidWash& By)
{
	USomaLiquids::WashBody(Of, By);
}

void USomaFluidComponent::RunsOver(AActor* Body, const FSomaLiquid& Liquid, FSomaLiquidWash By)
{
	USomaFluidComponent* const Worlds = Body ? Of(Body) : nullptr;
	if (!Worlds)
	{
		return;
	}
	// (The world's own loose liquid draws what a wash does to a skin, so it has to know the liquid that washes. A description of the same name that it has already stays as it is.)
	if (Worlds->FindLiquid(Liquid.Name) == INDEX_NONE)
	{
		Worlds->AddLiquidOf(Liquid);
	}
	By.With = Liquid.Name;
	Worlds->WashOver(Body, By);
}

TFunction<bool(const FBox&)> USomaFluidComponent::MaySee() const
{
	if (!OnMaySee.IsBound())
	{
		return nullptr;
	}
	return [this](const FBox& Box) { return OnMaySee.Execute(Box); };
}

void USomaFluidComponent::FindThings()
{
	FSomaFluidState& Is = *State;
	const UWorld* World = GetWorld();
	Is.Skinned.RemoveAll([this](FSomaFluidSkinned& Each)
	{
		// (one that is a character's like any other: gone as well once they are hidden, or are no longer that)
		const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Each.Mesh.Get());
		const bool bGone = !Each.Mesh.IsValid() || Each.HasChanged() || !(Each.Owner.IsValid() ? Each.Owner->IsThere(*Each.Mesh) : Mesh && MayLieOn(*Mesh));
		if (bGone)
		{
			SomaFluidUnwet(Each, this);
		}
		return bGone;
	});
	Is.Bodied.Reset();
	const int32 Had = Is.Skinned.Num();
	FindSkins();
	// What is read of a skin for the first drop that touches it takes 5 to 9 ms for a whole body, and is read once somebody is there, however far off: a splash that breaks over them, or what bursts at them, comes from no
	// distance at all, and the frame in which it struck them had it all to do. (Not in the look that finds them: they may not have been posed yet. Two at a time, each a task beside the game's thread.)
	const float Covers = 2.f * (Is.HasAny() ? Is.Solver.Spacing : FMath::Clamp(ParticleSize, SomaFluidFinest, SomaFluidCoarsest));
	for (int32 Index = 0, Begun = 0; Index < Had && Begun < 2; ++Index)
	{
		Begun += Is.Skinned[Index].LearnsAhead(SomaFluidApart * Covers, CVarSomaFluidSpeaks.GetValueOnGameThread() * Covers, true) ? 1 : 0;
	}
	PreparesCoats();
	Is.Pools.Reset();
	for (TObjectIterator<USomaLiquidComponent> It; It; ++It)
	{
		USomaLiquidComponent* Pool = *It;
		if (IsValid(Pool) && Pool->GetWorld() == World && Pool->IsRegistered())
		{
			// (a film on the ground takes none of it in, unless it is told to: what falls there lies on it)
			if (!Pool->bLies || Pool->bTakesIn)
			{
				Is.Pools.Add(Pool);
			}
			AddTickPrerequisiteComponent(Pool);
		}
	}
	// Meshes that are drawn afresh each frame and marked as solid to the liquid (LiesOnTag): a cloth, say, that a
	// game shapes itself. Each section of one is a surface of its own (one may change its corners while another
	// keeps them). What draws it is to have done so before the liquid looks.
	Is.Drawn.RemoveAll([this](const FSomaFluidDrawn& Each)
	{
		const UProceduralMeshComponent* Mesh = Each.Mesh.Get();
		return !bLiesOnDrawn || !Mesh || !Mesh->ComponentHasTag(LiesOnTag) || Each.Piece >= Mesh->GetNumSections();
	});
	for (TObjectIterator<UProceduralMeshComponent> It; bLiesOnDrawn && It; ++It)
	{
		UProceduralMeshComponent* Mesh = *It;
		if (!IsValid(Mesh) || Mesh->GetWorld() != World || !Mesh->IsRegistered() || !Mesh->ComponentHasTag(LiesOnTag))
		{
			continue;
		}
		for (int32 Piece = 0; Piece < Mesh->GetNumSections(); ++Piece)
		{
			if (Is.Drawn.ContainsByPredicate([Mesh, Piece](const FSomaFluidDrawn& Each) { return Each.Mesh.Get() == Mesh && Each.Piece == Piece; }))
			{
				continue;
			}
			FSomaFluidDrawn New;
			New.Mesh = Mesh;
			New.Piece = Piece;
			Is.Drawn.Add(MoveTemp(New));
			if (Piece == 0)
			{
				UE_LOG(LogSomaLiquid, Log, TEXT("%s: liquid lies on %s of %s as it is drawn"), *GetPathName(), *GetNameSafe(Mesh), *GetNameSafe(Mesh->GetOwner()));
			}
		}
		if (const AActor* Theirs = Mesh->GetOwner())
		{
			TInlineComponentArray<UActorComponent*> Makers(Theirs);
			for (UActorComponent* Maker : Makers)
			{
				if (Maker && Maker != Mesh && Maker->ComponentHasTag(LiesOnTag))
				{
					AddTickPrerequisiteComponent(Maker);
				}
			}
		}
	}
	// (what is no longer there, or has not been near the liquid for a while, is forgotten)
	for (auto It = Is.LevelMeshes.CreateIterator(); It; ++It)
	{
		if (!It.Key().Thing.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = Is.Movers.CreateIterator(); It; ++It)
	{
		if (Is.Stamp - It.Value().Stamp > 600)
		{
			It.RemoveCurrent();
		}
	}
}

void USomaFluidComponent::Gather(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidGathers);
	// (Steps that are being worked out are not waited for: this is done meanwhile.)
	GatherBegins(DeltaTime);
	GatherBodies();
	GatherStands();
	GatherEnds();
}

void USomaFluidComponent::GatherBegins(float DeltaTime)
{
	FSomaFluidState& Is = *State;
	Is.FrameSeconds = DeltaTime;
	Is.JumpedLast = 0.f;
	Is.GatherDt = FMath::Min(DeltaTime, 0.1f);
	// (the last ones, if that tick has sent no steps)
	Is.SolidsReady();
	Is.bBeginsLater = false;
	Swap(Is.Solids, Is.SolidsWere);
	Is.SolidsThenIn = Is.SolidsWereIn;
	Is.SolidsWereIn = Is.SolidsIn;
	Is.SolidsIn = Is.Ticks;
	Is.Solids.Reset();
	Is.Pushes.Begins(Is.Origin, { bPushes && bPushesBodies, bPushes && bPushesThings, bPushes && OnPushed.IsBound() });
	Is.NumPoints = 0;
	// (Asked for all of them here, on the game's thread: whoever answers may look for something on the body, and have itself told by that from then on.)
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		Each.MovedIn = MovedFor(Each, Is.FrameSeconds);
	}
}

void USomaFluidComponent::GatherBodies()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidGathersBodies);
	FSomaFluidState& Is = *State;
	const FSomaFluidSolver& Sim = Is.Solver;
	const float Dt = Is.GatherDt;
	// Only what is near the liquid, or will be by the end of the frame, is looked at. (The liquid is known as it was when
	// the last steps were asked for. If they are still being worked out it goes on through those first, and what has been
	// poured since is in it by then.)
	const float Ahead = Is.bStepAsked ? Is.DtAsked + Dt : Dt;
	FSomaFluidWhere& Whereabouts = Is.Whereabouts;
	Is.Boxes.Reset();
	for (const FSomaFluidPoured& One : Is.Poured)
	{
		FBox3f& Goes = Is.Boxes.Emplace_GetRef(ForceInit);
		Goes += FVector3f(One.At - Is.Origin);
		Goes += FVector3f(One.At - Is.Origin + One.Velocity * double(Dt));
	}
	Is.Away.Coming(Is.Boxes, Dt);
	Whereabouts.Find(Sim.At, Is.Boxes);
	// (a drop that lies still now may have been kicked by the end of it: none is taken to go slower than a foot does)
	Whereabouts.Near = Sim.Reach() + 1.5f + FMath::Min(FMath::Max(Sim.Fastest, 600.f), Sim.TopSpeed) * Ahead + 490.f * Ahead * Ahead;
	float Draws = 0.f;
	for (const FSomaFluidState::FPull& Pull : Is.Pulls)
	{
		Draws = FMath::Max(Draws, Pull.Is.Most);
	}
	// (as far again as what pulls on it may fling it)
	Whereabouts.Near += 0.5f * Draws * Ahead * Ahead;
	const FBox3f Round = Is.GatherRound = Whereabouts.Round.ExpandBy(Whereabouts.Near);
	const auto InIts = [&Is](const FBox& Box)
	{
		return FBox3f(FVector3f(Box.Min - Is.Origin), FVector3f(Box.Max - Is.Origin));
	};
	const auto NearIt = [&Is, &InIts](const FBox& Box, double Beyond)
	{
		return Is.Whereabouts.IsNear(InIts(Box).ExpandBy(float(Beyond)));
	};
	const float OverDt = 1.f / Dt, Covers = 2.f * Sim.Spacing, Speaks = CVarSomaFluidSpeaks.GetValueOnAnyThread();
	NoteSkins(Round, Ahead, Draws, Dt);
	// What is drawn afresh each frame and marked as solid to the liquid (LiesOnTag: a cloth, say): its corners
	// as they were drawn. Before the skins, so that where it lies on skin it is what the liquid meets, and the
	// skin under it stays dry. Its corners are looked at in its own space, and only those near the liquid are
	// brought over: a sheet has tens of thousands, and the liquid lies on a few hundred. The sections of one mesh
	// are one surface to the liquid (one sorting of its points into cells, which is what a wide one costs).
	const UProceduralMeshComponent* SharedOf = nullptr;
	int32 SharedCloud = INDEX_NONE;
	Is.DrawnPoints = Is.DrawnUnder = 0;
	const bool bChecks = CVarSomaFluidRoom.GetValueOnAnyThread() == 2, bLeavesUnder = CVarSomaFluidUnder.GetValueOnAnyThread() != 0;
	for (FSomaFluidDrawn& Each : Is.Drawn)
	{
		constexpr int32 Back = FSomaFluidDrawn::Back;
		UProceduralMeshComponent* Mesh = Each.Mesh.Get();
		// (one that nothing is known of is read while the liquid is still on its way to it)
		const FProcMeshSection* Piece = Each.bHere || (Is.IsSolid(Each, bLiesOnDrawn) && !Each.Reader.IsKnown() && NearIt(Mesh->Bounds.GetBox(), 150.0)) ? Mesh->GetProcMeshSection(Each.Piece) : nullptr;
		const int32 Corners = Piece && Piece->bSectionVisible ? Piece->ProcVertexBuffer.Num() : 0;
		if (Corners < 3 || (!Each.bHere && Corners < FSomaFluidDrawnReader::Large))
		{
			Each.NumPast = 0;
			continue;
		}
		// (read once, one after the other: what the mesh keeps for each corner is ten times the size of this)
		Each.Local.SetNumUninitialized(Corners, EAllowShrinking::No);
		Each.LocalFaces.SetNumUninitialized(Corners, EAllowShrinking::No);
		if (TConstArrayView<FVector3f> At, Faces; GetLaidOut(*Mesh, Each.Piece, At, Faces) && At.Num() == Corners && Faces.Num() == Corners)
		{
			// (one that is shaped beside the game's thread: this frame's shape is still being worked out, and the liquid
			// does not wait for it. It lies on the last frame's, which goes along with the body as that stands now.)
			FMemory::Memcpy(Each.Local.GetData(), At.GetData(), Corners * sizeof(FVector3f));
			FMemory::Memcpy(Each.LocalFaces.GetData(), Faces.GetData(), Corners * sizeof(FVector3f));
		}
		else
		{
			for (int32 v = 0; v < Corners; ++v)
			{
				const FProcMeshVertex& Corner = Piece->ProcVertexBuffer[v];
				Each.Local[v] = FVector3f(Corner.Position);
				Each.LocalFaces[v] = FVector3f(Corner.Normal);
			}
		}
		if (!Each.bHere)
		{
			Each.Reader.Comes(Each.Local, Piece->ProcIndexBuffer, Covers, Speaks, Is.SolidsIn);
			Each.NumPast = 0;
			continue;
		}
		bool bRead = false;
		if (Each.Reader.Keeps(Each.Local, Piece->ProcIndexBuffer, Covers, Speaks, Is.SolidsIn, bRead))
		{
			++Each.Others;
			Each.NumPast = 0;
		}
		const FSomaFluidDrawnShape& Shape = Each.Reader.Shape();
		UE_CLOG(bRead, LogSomaLiquid, Log, TEXT("%s: section %d of %s is %d points to the liquid: its %d corners, and %d places between those that lie far apart; %d of them speak for it"), *GetPathName(), Each.Piece,
			*GetNameSafe(Mesh), Corners + Shape.Between, Corners, Shape.Between, Shape.Speaking.Num() + Shape.Samples.Num());
		FTransform Space = Mesh->GetComponentTransform();
		Space.AddToTranslation(-Is.Origin);
		const FMatrix44f M = FMatrix44f(Space.ToMatrixWithScale());
		const FBox3f Near = Round.TransformBy(FTransform3f(Space.Inverse()));
		const FBox3f NearSamples = Near.ExpandBy(1.5f * Shape.Longest);
		if (SharedOf != Mesh || !Is.Solids.Clouds.IsValidIndex(SharedCloud))
		{
			FSomaFluidSolids::FCloud& Fresh = Is.Solids.AddCloud();
			Fresh.Covers = Covers;
			Fresh.bStands = true;
			Fresh.Tag = INDEX_NONE;
			Fresh.Again = int32(HashCombineFast(Mesh->GetUniqueID(), uint32(Each.Piece)) & 0x3fffffff);
			SharedOf = Mesh;
			SharedCloud = Is.Solids.NumClouds - 1;
		}
		FSomaFluidSolids::FCloud& Cloud = Is.Solids.Clouds[SharedCloud];
		const int32 HadPoints = Cloud.At.Num();
		if (Each.Piece >= FSomaFluidDrawn::MostPieces || FMath::Max(Corners, Shape.Samples.Num()) > FSomaFluidDrawn::MostPlaces)
		{
			Cloud.Again = INDEX_NONE;
		}
		const FSomaFluidRoom& Room = Is.Drawn[Each.RoomOf].Room;
		// How a place on it moves. What is drawn is not the thing itself: a corner may be drawn at another place
		// from one frame to the next where nothing has moved (the edge of a sheet is drawn along the outline of what
		// it covers, the middle of a square on the shorter of its diagonals, and both change from frame to frame
		// while whoever is under it lies still). Taken as drawn, a corner that was drawn 7 cm off for one frame threw the honey that
		// lay on it half a metre into the air. So a place is taken to move only as it has kept moving over the last
		// few frames: at its speed over all of them, as far as every one of them bears that out. A corner that jumps
		// once, or back and forth, does not move at all to the liquid, which is then pushed by the shape alone;
		// what really moves under it, a body that turns or falls, carries it along a few frames late.
		bool bFollows = Each.NumPast >= Back;
		bool bStill = bFollows;
		for (int32 k = 0; bFollows && k < Back; ++k)
		{
			bFollows = Each.Past[k].Num() == Corners && Each.OverDtPast[k] > 0.f;
			bStill = bStill && Each.SpacePast[k].Equals(M, 1.e-5f);
		}
		const float OverDts[Back] = { OverDt, Each.OverDtPast[0], Each.OverDtPast[1], Each.OverDtPast[2] };
		float Spans = 0.f;
		for (int32 k = 0; bFollows && k < Back; ++k)
		{
			Spans += 1.f / OverDts[k];
		}
		// (worked out in the mesh's own space where that has kept still in the liquid's, which it mostly has:
		// speeds are then in its measure, and brought over after)
		const float Measure = bFollows && bStill ? FMath::Max(float(Space.GetMaximumAxisScale()), 1.e-4f) : 1.f;
		const float OverSpans = Spans > 0.f ? 1.f / Spans : 0.f, Fastest = FMath::Square(4000.f / Measure);
		const auto Goes = [&OverDts, OverSpans, Fastest](const FVector3f* Places, float& Came, float& Took) -> FVector3f
		{
			// (Places: where it is, where it was a frame ago, two frames ago, and so on)
			Came = FMath::Max(Came, ((Places[0] - Places[1]) * OverDts[0]).SizeSquared());
			const FVector3f Mean = (Places[0] - Places[FSomaFluidDrawn::Back]) * OverSpans;
			const float Fast = Mean.SizeSquared();
			if (Fast < 1.e-6f || Fast > Fastest)
			{
				return FVector3f::ZeroVector;
			}
			float Borne = 1.f;
			for (int32 k = 0; k < FSomaFluidDrawn::Back; ++k)
			{
				Borne = FMath::Min(Borne, (((Places[k] - Places[k + 1]) * OverDts[k]) | Mean) / Fast);
			}
			if (Borne <= 0.f)
			{
				return FVector3f::ZeroVector;
			}
			const FVector3f Kept = Mean * Borne;
			Took = FMath::Max(Took, Kept.SizeSquared());
			return Kept;
		};
		// Lot by lot on many threads, and put one after the other in their order. After the last of them one corner in sixteen of all: a drop
		// that some of it comes at fast is to be looked at before that is there (NoteSkins).
		constexpr int32 InLot = 1024;
		const int32 Speaking = Shape.Speaking.Num(), Lots = SomaFluidRuns(Speaking + Shape.Samples.Num(), InLot);
		// (what lies under another section of it is left out: nothing comes to that)
		TConstArrayView<uint8> Under = bLeavesUnder ? GetUnder(*Mesh, Each.Piece) : TConstArrayView<uint8>();
		if (Under.Num() != Corners)
		{
			Under = {};
		}
		if (Is.DrawnLots.Num() <= Lots)
		{
			Is.DrawnLots.SetNum(Lots + 1);
		}
		ParallelFor(TEXT("SomaFluidDrawn"), Lots + 1, 1, [&](int32 l)
		{
			FSomaFluidState::FDrawnLot& Lot = Is.DrawnLots[l];
			Lot.Begins();
			FVector3f Places[Back + 1];
			for (int32 v = 0; l == Lots && bFollows && v < Corners; v += 16)
			{
				for (int32 k = -1; k < Back; ++k)
				{
					const FVector3f& Lay = k < 0 ? Each.Local[v] : Each.Past[k][v];
					Places[k + 1] = bStill ? Lay : FVector3f((k < 0 ? M : Each.SpacePast[k]).TransformPosition(Lay));
				}
				Goes(Places, Lot.Came, Lot.Took);
			}
			for (int32 n = l * InLot; n < FMath::Min((l + 1) * InLot, Speaking + Shape.Samples.Num()); ++n)
			{
				// (a corner is itself; a place between three has a share of each)
				FSomaFluidSample Of;
				const bool bCorner = n < Speaking;
				if (bCorner)
				{
					Of.A = Shape.Speaking[n];
				}
				else
				{
					Of = Shape.Samples[n - Speaking];
				}
				if (Under.Num() > 0 && Under[Of.A] && (bCorner || (Under[Of.B] && Under[Of.C])))
				{
					++Lot.Under;
					continue;
				}
				if (!(bCorner ? Near : NearSamples).IsInside(Each.Local[Of.A]))
				{
					continue;
				}
				const auto In = [&Of, bCorner](const TArray<FVector3f>& From) { return bCorner ? From[Of.A] : From[Of.A] * Of.ShareA + From[Of.B] * Of.ShareB + From[Of.C] * Of.ShareC; };
				const FVector3f Lies = In(Each.Local), P = FVector3f(M.TransformPosition(Lies));
				if (!Round.IsInside(P))
				{
					continue;
				}
				const bool bIn = Room.Has(P);
				if (!bIn && !bChecks)
				{
					continue;
				}
				FVector3f Going = FVector3f::ZeroVector;
				if (bFollows)
				{
					Places[0] = bStill ? Lies : P;
					for (int32 k = 0; k < Back; ++k)
					{
						const FVector3f Lay = In(Each.Past[k]);
						Places[k + 1] = bStill ? Lay : FVector3f(Each.SpacePast[k].TransformPosition(Lay));
					}
					Going = Goes(Places, Lot.Came, Lot.Took);
					Going = bStill ? FVector3f(M.TransformVector(Going)) : Going;
				}
				Lot.At.Add(P);
				Lot.Faces.Add(FVector3f(M.TransformVector(In(Each.LocalFaces))).GetSafeNormal(1.e-8f, FVector3f::UpVector));
				Lot.Going.Add(Going);
				Lot.From.Add(Each.PlaceOf(!bCorner, bCorner ? Of.A : n - Speaking));
				if (bChecks)
				{
					Lot.Missed.Add(bIn ? 0 : 1);
				}
			}
		});
		float Came = 0.f, Took = 0.f;
		for (int32 l = 0; l <= Lots; ++l)
		{
			const FSomaFluidState::FDrawnLot& Lot = Is.DrawnLots[l];
			Cloud.At.Append(Lot.At);
			Cloud.Faces.Append(Lot.Faces);
			Cloud.Going.Append(Lot.Going);
			Cloud.From.Append(Lot.From);
			Cloud.Missed.Append(Lot.Missed);
			Is.DrawnUnder += Lot.Under;
			Came = FMath::Max(Came, Lot.Came);
			Took = FMath::Max(Took, Lot.Took);
		}
		Is.NumPoints += Cloud.At.Num() - HadPoints;
		Is.DrawnPoints += Cloud.At.Num() - HadPoints;
		Is.DrawnCame = FMath::Max(Is.DrawnCame, Measure * FMath::Sqrt(Came));
		Each.Went = Measure * FMath::Sqrt(Took);
		Is.DrawnTook = FMath::Max(Is.DrawnTook, Each.Went);
		// (all of its sections have to stand for it to be a thing that does: a cloth on somebody who breathes never does)
		Each.Stood = bFollows && bStill && Came == 0.f ? Each.Stood + Dt : 0.f;
		Cloud.bStands &= Each.Stood >= FSomaFluidDrawn::Stands;
		// (this frame's becomes the last, the last the one before it, and so on: the oldest is written over next frame)
		Swap(Each.Local, Each.Past[Back - 1]);
		for (int32 k = Back - 1; k > 0; --k)
		{
			Swap(Each.Past[k], Each.Past[k - 1]);
			Each.SpacePast[k] = Each.SpacePast[k - 1];
			Each.OverDtPast[k] = Each.OverDtPast[k - 1];
		}
		Each.SpacePast[0] = M;
		Each.OverDtPast[0] = OverDt;
		Each.NumPast = FMath::Min(Each.NumPast + 1, Back);
	}
	GatherSkins(Dt);
	if (Speaks <= 0.f)
	{
		for (int32 Cloud = 0; Cloud < Is.Solids.NumClouds; ++Cloud)
		{
			Is.Solids.Clouds[Cloud].Speaks.Reset();
		}
	}
}

void USomaFluidComponent::GatherStands()
{
	const FSomaFluidState& Is = *State;
	GatherLevel(FBox(FVector(Is.GatherRound.Min) + Is.Origin, FVector(Is.GatherRound.Max) + Is.Origin), Is.GatherDt);
}

void USomaFluidComponent::GatherEnds()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidSortsSolids);
	FSomaFluidState& Is = *State;
	Is.Solids.Sort(Is.Solver.Reach(), Is.Solver.LongestHop(), Is.GatherRound);
	Is.Jumps.Reset();
}

void USomaFluidComponent::SortsBeside()
{
	FSomaFluidState& Is = *State;
	Is.Jumps.Reset();
	Is.Sorting = UE::Tasks::Launch(TEXT("SomaFluidSortsBeside"), [&Is, Reach = Is.Solver.Reach(), Hop = Is.Solver.LongestHop(), Round = Is.GatherRound]()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidSortsBeside);
		Is.Solids.Sort(Reach, Hop, Round);
		return Is.Solver.PacksForChip(Is.Solids);
	}, UE::Tasks::ETaskPriority::High);
}

bool USomaFluidComponent::MayTickNow() const
{
	const FActorComponentTickFunction& Ticks = PrimaryComponentTick;
	if (!IsRegistered() || !Ticks.IsTickFunctionRegistered() || !Ticks.IsTickFunctionEnabled() || Ticks.TickInterval > 0.f || !Ticks.IsCompletionHandleValid())
	{
		return false;
	}
	for (const FTickPrerequisite& Each : Ticks.GetPrerequisites())
	{
		const FTickFunction* Before = Each.PrerequisiteObject.IsValid() ? Each.PrerequisiteTickFunction : nullptr;
		if (Before && Before->IsTickFunctionRegistered() && Before->IsCompletionHandleValid())
		{
			return false;
		}
	}
	return true;
}

void USomaFluidComponent::GathersTogether(float DeltaTime, double& OutWaited, double& OutMarked)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidGathersTogether);
	struct FOne
	{
		USomaFluidComponent& Its;
		FSomaFluidState& Is;
		float DeltaTime;
		/** Its last steps have been sent off to the chip; and what they left has been taken over and marked. */
		bool bSent = false;
		bool bMarked = false;
	};
	TArray<FOne, TInlineAllocator<8>> Them;
	Them.Add({ *this, *State, DeltaTime });
	const UWorld* World = GetWorld();
	for (TObjectIterator<USomaFluidComponent> It; It && CVarSomaFluidTogether.GetValueOnGameThread() != 0; ++It)
	{
		FSomaFluidState* Theirs = *It != this && It->GetWorld() == World ? It->State.Get() : nullptr;
		if (!Theirs || Theirs->bGathered || !Theirs->bStepAsked || Theirs->Solver.Num() == 0 || It->PrimaryComponentTick.TickGroup != PrimaryComponentTick.TickGroup || !It->MayTickNow())
		{
			continue;
		}
		// (as long as its own tick will be told that the frame is)
		const AActor* Whose = It->GetOwner();
		const float Goes = World->GetDeltaSeconds() * (Whose ? Whose->CustomTimeDilation : 1.f);
		if (Goes > 0.f)
		{
			It->TickBegins(Goes);
			Them.Add({ **It, *Theirs, Goes });
		}
	}
	// (Side by side, and the game's thread is one of those that do it. So nothing changes meanwhile, and where the parts of a body are in physics may be read there as here.)
	const auto SideBySide = [&Them](const TCHAR* Name, TFunctionRef<void(FOne&)> Does)
	{
		ParallelFor(Name, Them.Num(), 1, [&Them, &Does](int32 n)
		{
#if PHYSICS_THREAD_CONTEXT
			const Chaos::FGameThreadContextScope Reads(true);
#endif
			Does(Them[n]);
		}, Them.Num() > 1 ? EParallelForFlags::Unbalanced : EParallelForFlags::ForceSingleThread);
	};
	const bool bBeside = CVarSomaFluidBeside.GetValueOnGameThread() != 0, bTakesBeside = bBeside && CVarSomaFluidTakesBeside.GetValueOnGameThread() != 0;
	for (FOne& Each : Them)
	{
		Each.Its.GatherBegins(Each.DeltaTime);
		Each.Is.bBeginsLater = bBeside && !Each.Its.WaitsForSkin();
		Each.bSent = bTakesBeside && Each.Is.Solver.IsSentToChip();
	}
	// From here on what is asked of this liquid is told of it as the steps left it.
	const auto Settles = [](FOne& Each)
	{
		Each.Is.bGatheredSince = Each.Is.bGathered = true;
		Each.Is.PouredThen = Each.Is.Poured.Num();
		SomaFluidSettled(Each.Is);
	};
	// (Which points of a skin lie near each particle is found here, of the liquid as the steps left it: before any is
	// added to it or taken out, and before it is taken along to where the skins are now.)
	const auto FindsMarks = [](FOne& Each)
	{
		Each.Is.Marks.Find(Each.Is.Solver, Each.Is.SolidsWere, Each.Is.Frame);
		Each.Is.MarkedOf = Each.Is.Solver.Num();
		Each.bMarked = true;
	};
	// (Beside: each goes on to what stands in the level as soon as it has its bodies, and hands it all over to be sorted, while the longest of them is still at it. Nobody waits for the sorting
	// before the steps are to be sent.)
	SideBySide(TEXT("SomaFluidGathersBodies"), [bBeside, &Settles, &FindsMarks](FOne& Each)
	{
		Each.Its.GatherBodies();
		if (bBeside)
		{
			Each.Its.GatherStands();
			Each.Its.SortsBeside();
		}
		// (Only now: what is solid is looked for by where the liquid was before those steps. Where they left it, only this liquid itself asks for here.)
		if (Each.bSent && Each.Is.Solver.IsDoneOnChip())
		{
			Settles(Each);
			FindsMarks(Each);
		}
	});
	if (!bBeside)
	{
		for (const FOne& Each : Them)
		{
			Each.Its.GatherStands();
		}
		SideBySide(TEXT("SomaFluidGatherEnds"), [](const FOne& Each)
		{
			Each.Its.GatherEnds();
			Each.Is.Solver.ChipSpent[0] += Each.Is.Solver.PacksForChip(Each.Is.Solids);
		});
	}
	// The steps of all of them are one piece of work to the chip: none is there before the others.
	const double WaitFrom = FPlatformTime::Seconds();
	for (FOne& Each : Them)
	{
		if (!bTakesBeside)
		{
			Settles(Each);
		}
		else if (!Each.bMarked)
		{
			Each.Is.Solver.WaitsForChip();
		}
	}
	const double MarksFrom = FPlatformTime::Seconds();
	SideBySide(TEXT("SomaFluidFindsMarks"), [bTakesBeside, &Settles, &FindsMarks](FOne& Each)
	{
		if (bTakesBeside && !Each.bMarked)
		{
			Settles(Each);
		}
		if (!Each.bMarked)
		{
			FindsMarks(Each);
		}
		// (and now the skins that are only for the picture: nothing has changed since they were noted)
		Each.Is.BeginsSkins();
	});
	OutWaited = 1000.0 * (MarksFrom - WaitFrom);
	OutMarked = 1000.0 * (FPlatformTime::Seconds() - MarksFrom);
}

void USomaFluidComponent::NoteSkins(const FBox3f& Round, float Ahead, float Draws, float Dt)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidNotesSkins);
	// Which of the bodies' skins, and of what they wear, the liquid may come to before what is solid to it is found again: that is told by
	// where their bones are. Only those are asked for, all of them at once: they are worked out on other threads while the rest is looked at.
	// (A skin is worked out once a frame, whoever asks: that is its own work, and not counted as the liquid's.)
	FSomaFluidState& Is = *State;
	const FSomaFluidSolver& Sim = Is.Solver;
	const int32 RoomIs = CVarSomaFluidRoom.GetValueOnAnyThread();
	const bool bWhole = RoomIs == 0 || RoomIs == 2;
	const auto InIts = [&Is](const FBox& Box) { return FBox3f(FVector3f(Box.Min - Is.Origin), FVector3f(Box.Max - Is.Origin)); };
	const auto IsKnown = [](const FSomaFluidSkin& Each) { return Each.NumVerts > 0; };
	// Whose they are. Near any of the liquid's cubes, now or a tick ago (SomaFluidLooks says why), are mostly few or none.
	// (One that has never been worked out for the liquid yet is not known well enough to tell any of it apart. All of it is looked at once, in the
	// tick in which it first comes near those: how it is told apart, and which part of the body each of its vertices is of, goes by how it lies then.)
	Is.RoomWhole.Whole(Round);
	Is.NumBodies = 0;
	for (int32 Index = 0; Index < Is.Skinned.Num(); ++Index)
	{
		FSomaFluidSkinned& Each = Is.Skinned[Index];
		if (Each.Number == INDEX_NONE)
		{
			Each.Number = Is.Numbers++;
		}
		Each.Near.Reset();
		const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
		const bool bWasNear = Each.PoseIn(Is.SolidsWereIn) != nullptr;
		if (!bWasNear)
		{
			Each.Forgets();
		}
		// (a mesh posed here that could not be read has nothing to pose)
		if (!Mesh || !Each.SpaceOf.IsValid() || (Each.bOwn && Each.RefAt.Num() == 0))
		{
			continue;
		}
		if (!IsKnown(Each) && Is.Whereabouts.IsNear(InIts(Mesh->Bounds.GetBox()).ExpandBy(150.f)))
		{
			// (some way off yet: what is read of it for the first drop that touches it is read by then)
			Each.LearnsAhead(SomaFluidApart * 2.f * Sim.Spacing, CVarSomaFluidSpeaks.GetValueOnAnyThread() * 2.f * Sim.Spacing);
		}
		FBox3f Box = InIts(Mesh->Bounds.GetBox()).ExpandBy(20.f);
		const FBox3f Was = bWasNear && Each.BoundsWas.IsValid ? InIts(Each.BoundsWas).ExpandBy(20.f) : FBox3f(ForceInit);
		const bool bNear = Is.Whereabouts.IsNear(Box) || (Was.IsValid && Is.Whereabouts.IsNear(Was));
		if (!bNear && !(bWhole && IsKnown(Each) && (Box.Intersect(Round) || (Was.IsValid && Was.Intersect(Round)))))
		{
			continue;
		}
		Box += Was;
		Each.HereIn = Is.SolidsIn;
		Each.BoundsWas = Mesh->Bounds.GetBox();
		const AActor* Whose = Mesh->GetOwner();
		Each.BodyOf = 0;
		while (Each.BodyOf < Is.NumBodies && Is.Bodies[Each.BodyOf].Whose != Whose)
		{
			++Each.BodyOf;
		}
		if (Each.BodyOf == Is.NumBodies)
		{
			++Is.NumBodies;
			FSomaFluidState::FBody& New = Is.Bodies.IsValidIndex(Each.BodyOf) ? Is.Bodies[Each.BodyOf] : Is.Bodies.AddDefaulted_GetRef();
			New.Whose = Whose;
			New.Skins.Reset();
			New.Box = FBox3f(ForceInit);
		}
		FSomaFluidState::FBody& Body = Is.Bodies[Each.BodyOf];
		Body.Skins.Add(Index);
		if (bNear)
		{
			Body.Box += Box;
		}
	}
	// What is drawn and solid is looked at in the room round the drops as well (Gather). All sections of a mesh have one.
	bool bDrawn = false;
	for (int32 d = 0; d < Is.Drawn.Num(); ++d)
	{
		FSomaFluidDrawn& Each = Is.Drawn[d];
		Each.bHere = Is.IsSolid(Each, bLiesOnDrawn) && Is.Whereabouts.IsNear(InIts(Each.Mesh->Bounds.GetBox()).ExpandBy(20.f));
		Each.RoomOf = d > 0 && Is.Drawn[d - 1].Mesh == Each.Mesh ? Is.Drawn[d - 1].RoomOf : d;
		bDrawn = bDrawn || Each.bHere;
	}
	if (Is.NumBodies == 0 && !bDrawn)
	{
		return;
	}
	TArray<TPair<FVector3f, FVector3f>> Poured;
	for (const FSomaFluidPoured& One : Is.Poured)
	{
		Poured.Emplace(FVector3f(One.At - Is.Origin), FVector3f(One.At - Is.Origin + One.Velocity * double(Dt)));
	}
	Is.Away.Coming(Poured, Dt);
	// (what has been carried since the liquid last looked, put somewhere else all of a piece, takes along what lies on it: Notes)
	const bool bByItsTime = Is.FrameSeconds > 0.f;
	const auto JumpOf = [&Is](const FTransform& By) { return FMatrix44f((FTransform(Is.Origin) * By * FTransform(-Is.Origin)).ToMatrixWithScale()); };
	TArray<FMatrix44f, TInlineAllocator<2>> Jumps;
	for (const TPair<TWeakObjectPtr<const AActor>, FTransform>& Jump : Is.Jumps)
	{
		if (bByItsTime && Jump.Key.IsValid())
		{
			Jumps.Add(JumpOf(Jump.Value));
		}
	}
	FSomaFluidGoes Goes(Sim, Ahead, Draws, FMath::Max(SomaFluidFilm::WetsTo * Sim.Spacing, Is.Orbs.IsAny() ? SomaFluidUnder : 0.f), MoveTemp(Poured), Jumps);
	const TArrayView<FSomaFluidState::FBody> Bodies(Is.Bodies.GetData(), Is.NumBodies);
	for (FSomaFluidState::FBody& Body : Bodies)
	{
		// (nothing comes near it: nothing of it is looked at. A pool in this room may be near its box by those cubes, and none of it on its way there.)
		Body.Those.Reset();
		Body.Here.Reset();
		Body.Within = FBox3f(ForceInit);
		Body.bComes = Body.Box.IsValid && Goes.ComesTo(Body.Box, Body.Those);
		for (const int32 Index : Body.Skins)
		{
			FSomaFluidSkinned& Each = Is.Skinned[Index];
			if (!Body.bComes && !bWhole && IsKnown(Each))
			{
				continue;
			}
			const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
			FSomaFluidPose& Now = Each.Notes(Is.SolidsIn, Is.Origin);
			// How long its movement over this frame took. A body whose physics the engine steps moves for as long as the
			// engine steps it, which in a long frame is less than the frame (MovedFor: a
			// thirtieth of a second, as projects are set up), and is carried the rest of the way all of a piece when the
			// next frame starts. Anything else moves for the whole of the game's frame, however little of that the
			// liquid goes through. Its speed is its movement over that time: taken over the liquid's own frame, a body
			// that walked on evenly went a third as fast in a long frame and as fast again in the next, as the liquid saw
			// it, and thin liquid, which is not held to a solid's speed, slid along it each time.
			Now.Took = bByItsTime ? FMath::Max(Each.MovedIn, 1.e-4f) : Dt;
			// It has been carried since the liquid last looked: put somewhere else all of a piece, which is none of its
			// movement. Where each point was is taken to where the carrying put it, so that its speed is what it has
			// moved by besides; and the liquid is told, and puts what lay on it there too.
			for (const TPair<TWeakObjectPtr<const AActor>, FTransform>& Jump : Is.Jumps)
			{
				if (bByItsTime && Jump.Key.Get() == Body.Whose)
				{
					Now.bCarried = true;
					Now.Jump = JumpOf(Jump.Value);
					Now.JumpTurn = FQuat4f(Jump.Value.GetRotation());
					// (how far: as its middle went)
					const FVector Middle = Mesh->Bounds.Origin;
					Is.JumpedLast = FMath::Max(Is.JumpedLast, float((Jump.Value.TransformPosition(Middle) - Middle).Size()));
				}
			}
			const FBox3f Lies = Each.Within(Each.PoseIn(Is.SolidsWereIn), Each.PoseIn(Is.SolidsThenIn));
			Body.Within += Lies.IsValid ? Lies : Body.Box;
			Body.Here.Add(&Each);
		}
	}
	if (RoomIs != 0)
	{
		// The room round the drops, and what of each body comes into that. And then again, wherever something goes so fast near a drop that it
		// may knock it further than that in this tick: somebody's limb, a thing, a sheet that is thrown.
		const auto Fills = [&Is, &Goes, &IsKnown](FSomaFluidState::FBody& Body, TConstArrayView<float> Struck)
		{
			const FBox3f Within = Body.bComes ? Body.Within : FBox3f(ForceInit);
			if (Struck.Num() > 0)
			{
				Goes.FillsMore(Body.Room, Within, Body.Those, Struck);
			}
			else
			{
				Goes.Fills(Body.Room, Within, Body.Those);
			}
			for (FSomaFluidSkin* Each : Body.Here)
			{
				if (IsKnown(*Each))
				{
					// (while the last steps are being worked out, the liquid is known as it lay before those)
					Each->Picks(Body.Room, Each->PoseIn(Is.SolidsWereIn), Is.bStepAsked ? Each->PoseIn(Is.SolidsThenIn) : nullptr);
				}
			}
		};
		// Where liquid lies nearly all over somebody, next to nothing could be left out, and to find that out goes through every drop on them, on this one thread and twice: a millisecond
		// or two in each tick, with thousands of them. So all of their skin is looked at for some ticks, as with 0, before that is asked again; or until there are a good deal fewer.
		constexpr int32 AllFor = 12;
		const auto IsAll = [&IsKnown](const FSomaFluidState::FBody& Body)
		{
			int32 Runs = 0, Near = 0;
			for (const FSomaFluidSkin* Each : Body.Here)
			{
				Runs += IsKnown(*Each) ? Each->Runs.Num() : 0;
				Near += IsKnown(*Each) ? Each->Near.Num() : 0;
			}
			return Runs > 0 && 8 * Near >= 7 * Runs;
		};
		Goes.Notes(Is.SolidsWere);
		for (const FSomaFluidDrawn& Each : Is.Drawn)
		{
			if (const UProceduralMeshComponent* Mesh = Each.NumPast > 0 ? Each.Mesh.Get() : nullptr)
			{
				Goes.Notes(InIts(Mesh->Bounds.GetBox()), FVector3f::ZeroVector, Each.Went);
			}
		}
		for (FSomaFluidState::FBody& Body : Bodies)
		{
			const bool bStillAll = RoomIs == 1 && Body.bComes && Body.AllFor > 1 && Body.AllOf == Body.Whose && 4 * Body.Those.Num() >= 3 * Body.AllThose;
			Body.AllFor = bStillAll ? Body.AllFor - 1 : 0;
			if (Body.Here.Num() == 0)
			{
				continue;
			}
			if (!bStillAll)
			{
				Fills(Body, {});
				if (RoomIs == 1 && Body.bComes && IsAll(Body))
				{
					Body.AllFor = AllFor;
					Body.AllOf = Body.Whose;
					Body.AllThose = Body.Those.Num();
				}
			}
			if (Body.AllFor > 0)
			{
				Body.Room.Whole(Round);
				for (FSomaFluidSkin* Each : Body.Here)
				{
					if (IsKnown(*Each))
					{
						Each->PicksAll();
					}
				}
			}
			Goes.Notes(Body.Here, Is.SolidsWereIn);
		}
		for (FSomaFluidState::FBody& Body : Bodies)
		{
			if (Body.bComes && Body.Here.Num() > 0 && Body.AllFor == 0 && Goes.Strikes(Body.Those, Is.Struck))
			{
				Fills(Body, Is.Struck);
			}
		}
	}
	for (int32 d = 0; d < Is.Drawn.Num(); ++d)
	{
		FSomaFluidDrawn& Each = Is.Drawn[d];
		if (!Each.bHere || Each.RoomOf != d)
		{
			continue;
		}
		if (RoomIs == 0)
		{
			Each.Room.Whole(Round);
			continue;
		}
		const FBox3f Box = InIts(Each.Mesh->Bounds.GetBox()).ExpandBy(20.f);
		const bool bComes = Goes.ComesTo(Box, Is.DrawnThose), bStruck = bComes && Goes.Strikes(Is.DrawnThose, Is.Struck);
		Goes.Fills(Each.Room, bComes ? Box : FBox3f(ForceInit), Is.DrawnThose, bStruck ? TConstArrayView<float>(Is.Struck) : TConstArrayView<float>());
	}
	const double Asked = FPlatformTime::Seconds();
	for (const FSomaFluidState::FBody& Body : Bodies)
	{
		for (FSomaFluidSkin* Each : Body.Here)
		{
			if (RoomIs == 2)
			{
				Each->Picked.Init(false, Each->Runs.Num());
				for (const int32 Run : Each->Near)
				{
					Each->Picked[Run] = true;
				}
			}
			if (bWhole && IsKnown(*Each))
			{
				Each->PicksAll();
			}
			if (Is.bBeginsLater && IsKnown(*Each) && Each->Near.Num() > 0)
			{
				Is.SkinsToBegin.Add(Each);
			}
			else if (!IsKnown(*Each) || Each->Near.Num() > 0)
			{
				Each->Begins();
			}
		}
	}
	Is.SkinMs += 1000.0 * (FPlatformTime::Seconds() - Asked);
}

bool USomaFluidComponent::WaitsForSkin() const
{
	const int32 Is = CVarSomaFluidSkinWaits.GetValueOnAnyThread();
	return Is < 0 ? bWaitsForSkin : Is == 1;
}

void USomaFluidComponent::GatherSkins(float Dt)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidGathersSkins);
	// What is near the liquid of those that it may come to (NoteSkins), each as a cloud of points.
	FSomaFluidState& Is = *State;
	const float Covers = 2.f * Is.Solver.Spacing;
	const bool bWaits = WaitsForSkin();
	for (int32 c = 0; CVarSomaFluidSkinWaits.GetValueOnAnyThread() == 2 && c < Is.SolidsWere.NumClouds; ++c)
	{
		const FSomaFluidSolids::FCloud& Was = Is.SolidsWere.Clouds[c];
		FSomaFluidSkinned* Of = Is.Skinned.FindByPredicate([&Was](const FSomaFluidSkinned& Each) { return Each.Number == Was.Tag && Was.Tag != INDEX_NONE; });
		if (const FSomaFluidPose* Then = Of ? Of->PoseIn(Is.SolidsWereIn) : nullptr)
		{
			Of->Compares(*Then, Of->PoseIn(Is.SolidsThenIn), Was, Is.SkinsOff);
		}
	}
	// (skin that something drawn lies on, and that is solid itself just now: nothing comes to that skin)
	const bool bLeavesUnder = CVarSomaFluidUnder.GetValueOnAnyThread() != 0;
	Is.SkinsUnder = 0;
	TArray<FSomaFluidSkinned*, TInlineAllocator<32>> Here, New;
	TArray<int32, TInlineAllocator<32>> CloudOf;
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		if (Each.HereIn != Is.SolidsIn)
		{
			continue;
		}
		++Is.SkinsHere;
		Each.Under.Reset();
		if (bLeavesUnder && Each.NumVerts > 0 && Each.Near.Num() > 0)
		{
			SkinUnder(Each, Each.Under);
			Each.LeavesUnder();
			for (const uint8 One : Each.Under)
			{
				Is.SkinsUnder += One;
			}
		}
		if (Each.Now().Tick == Is.SolidsIn && (Each.NumVerts == 0 || Each.Near.Num() > 0))
		{
			const double Asked = FPlatformTime::Seconds();
			const bool bHas = Each.Asks(bWaits);
			Is.SkinMs += 1000.0 * (FPlatformTime::Seconds() - Asked);
			if (!bHas)
			{
				Each.Near.Reset();
				continue;
			}
			++Is.SkinsAsked;
			Here.Add(&Each);
			CloudOf.Add(Is.Solids.NumClouds);
			if (!Each.IsLearnt())
			{
				New.Add(&Each);
			}
		}
		// (One that no drop is near is there as well, with nothing in it. A drop knows what it touches by its number in this list, from one tick to the
		// next: with a garment out of it whenever nothing is near that, all that come after it had another number then, and what lay on them was
		// taken along for a step as fast as they had gone a tick ago.)
		FSomaFluidSolids::FCloud& Cloud = Is.Solids.AddCloud();
		Cloud.Covers = Covers;
		Cloud.Tag = Each.Number;
		Cloud.Body = CVarSomaFluidFilmCrosses.GetValueOnAnyThread() != 0 && Each.IsBare() ? Each.BodyOf : INDEX_NONE;
	}
	const float Apart = CVarSomaFluidSpeaks.GetValueOnAnyThread() * Covers;
	const double Learns = FPlatformTime::Seconds();
	ParallelFor(TEXT("SomaFluidLearns"), New.Num(), 1, [&New, Covers, Apart](int32 n) { New[n]->Learns(SomaFluidApart * Covers, Apart); });
	const double LearntMs = 1000.0 * (FPlatformTime::Seconds() - Learns);
	for (FSomaFluidSkinned* Each : New)
	{
		Each->PicksAll();
		Each->Picked.Init(true, Each->Runs.Num());
		Each->PartOf.Reset();
		int32 Speaking = Each->Speaks.Num() > 0 ? 0 : Each->NumPlaces();
		for (const uint8 One : Each->Speaks)
		{
			Speaking += One;
		}
		UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s is %d points to the liquid: its %d vertices, and %d places between those that lie far apart; %d of them speak for it (%d learnt in %.1f ms)"), *GetPathName(),
			*GetNameSafe(Each->Mesh->GetSkinnedAsset()), Each->NumPlaces(), Each->NumVerts, Each->Samples.Num(), Speaking, New.Num(), LearntMs);
	}
	const int32 RoomIs = CVarSomaFluidRoom.GetValueOnAnyThread();
	Is.Solids.Sought = RoomIs == 2 ? &Is.Marks.Sought : nullptr;
	TArray<FSomaFluidLook, TInlineAllocator<32>> Near;
	for (int32 n = 0; n < Here.Num(); ++n)
	{
		FSomaFluidSkinned& Each = *Here[n];
		FSomaFluidSolids::FCloud& Cloud = Is.Solids.Clouds[CloudOf[n]];
		FSomaFluidPose& Now = Each.Now();
		Cloud.Took = Is.FrameSeconds > 0.f ? Now.Took : 0.f;
		FSomaFluidPose* Before = Each.PoseIn(Is.SolidsWereIn);
		if (Before)
		{
			Each.AsksFor(*Before);
		}
		FSomaFluidLook& Look = Near.AddDefaulted_GetRef();
		Look.Skin = &Each;
		Look.Cloud = &Cloud;
		Look.Room = RoomIs == 0 || RoomIs == 2 ? &Is.RoomWhole : &Is.Bodies[Each.BodyOf].Room;
		Look.Checks = RoomIs == 2 ? &Is.Bodies[Each.BodyOf].Room : nullptr;
		Look.Before = Before;
		Look.Then = Is.bStepAsked ? Each.PoseIn(Is.SolidsThenIn) : nullptr;
		Look.bFollows = Before && (Each.bOwn ? Before->Moves.Num() > 0 : Before->Skin.IsValid()) && !Now.IsAnew();
		Look.OverTook = 1.f / Now.Took;
		Now.bJumped = Look.bFollows && Now.bCarried;
		Cloud.bJumped = Now.bJumped;
		Cloud.Jump = Now.bJumped ? Now.Jump : FMatrix44f::Identity;
		Cloud.JumpTurn = Now.bJumped ? Now.JumpTurn : FQuat4f::Identity;
	}
	SomaFluidLooks(Near);
	for (FSomaFluidLook& Look : Near)
	{
		FSomaFluidSkinned& Each = static_cast<FSomaFluidSkinned&>(*Look.Skin);
		// (reckoned with half as far again, for what has not been seen of it yet; but where its bones say nothing of where it is, that is that)
		if (!Each.Now().bHangs)
		{
			Each.Strays = FMath::Max(Each.Strays, FMath::Min(1.5f * Look.Strayed + 2.f, 40.f));
		}
		Each.Hangs(Look.Strayed);
		Is.SkinsMissed = FMath::Max(Is.SkinsMissed, Look.Missed);
		// (which part of the body each vertex is of is found out when all of them are at hand, whether any of it is near yet or not)
		if (Look.Cloud->At.Num() > 0 || Each.PartOf.Num() != Each.NumVerts)
		{
			if (!Each.Limbs.IsValid() && (!Each.bLimbsSought || Is.Ticks % 120 == 0))
			{
				Each.bLimbsSought = true;
				Each.Limbs = LimbsOf(Each);
			}
			Is.Pushes.Numbers(Each.Limbs, Each.NumVerts, [this, &Each](TArray<int32>& Out) { PartsOf(Each, *Each.Limbs, Out); }, Each.PartOf, *Look.Cloud);
		}
		Is.NumPoints += Look.Cloud->At.Num();
	}
}

/**
 * Adds the shapes that something solid is made of, as the liquid has them: where it is (their places are from Origin), how large, and
 * how it moves: the place it is at (cm/s), and its turning about that (radians a second). With the room that each takes up.
 */
void SomaFluidShapesOf(const FKAggregateGeom& Geom, const FTransform& At, const FVector& Scale3D, const FVector& Origin, const FVector& Linear, const FVector& Angular, FSomaFluidSolids& Into)
{
	const FVector Scale = Scale3D.GetAbs();
	const FQuat Turned = At.GetRotation();
	FSomaFluidSolids::FShape Shape;
	Shape.Turning = FVector3f(Angular);
	// (a shape turns with the whole of it, about where that is, and not about its own middle)
	const auto PutAt = [&](const FVector& In, const FQuat& Own)
	{
		const FVector Off = Turned.RotateVector(In * Scale);
		Shape.Middle = FVector3f(Off + At.GetLocation() - Origin);
		Shape.Turn = FQuat4f(Turned * Own);
		Shape.Going = FVector3f(Linear + (Angular ^ Off));
	};
	const auto Rooms = [&](const FVector3f& Middle, const FVector3f& Half, float Round)
	{
		const FVector3f Wide = Shape.Turn.GetAxisX().GetAbs() * Half.X + Shape.Turn.GetAxisY().GetAbs() * Half.Y + Shape.Turn.GetAxisZ().GetAbs() * Half.Z + FVector3f(Round);
		Shape.Bounds = FBox3f(Middle - Wide, Middle + Wide);
	};
	for (const FKSphereElem& Elem : Geom.SphereElems)
	{
		Shape.Kind = FSomaFluidSolids::FShape::EKind::Ball;
		PutAt(Elem.Center, FQuat::Identity);
		Shape.Radius = Elem.Radius * float(Scale.GetMin());
		Rooms(Shape.Middle, FVector3f::ZeroVector, Shape.Radius);
		Into.Shapes.Add(Shape);
	}
	for (const FKBoxElem& Elem : Geom.BoxElems)
	{
		Shape.Kind = FSomaFluidSolids::FShape::EKind::Box;
		PutAt(Elem.Center, Elem.Rotation.Quaternion());
		Shape.Half = FVector3f(0.5f * Elem.X * float(Scale.X), 0.5f * Elem.Y * float(Scale.Y), 0.5f * Elem.Z * float(Scale.Z));
		Rooms(Shape.Middle, Shape.Half, 0.f);
		Into.Shapes.Add(Shape);
	}
	for (const FKSphylElem& Elem : Geom.SphylElems)
	{
		Shape.Kind = FSomaFluidSolids::FShape::EKind::Rod;
		PutAt(Elem.Center, Elem.Rotation.Quaternion());
		Shape.Radius = Elem.Radius * float(FMath::Max(Scale.X, Scale.Y));
		Shape.HalfLength = 0.5f * Elem.Length * float(Scale.Z);
		Rooms(Shape.Middle, FVector3f(0.f, 0.f, Shape.HalfLength), Shape.Radius);
		Into.Shapes.Add(Shape);
	}
	for (const FKConvexElem& Elem : Geom.ConvexElems)
	{
		TArray<FPlane> Faces;
		Elem.GetPlanes(Faces);
		const FTransform Own = Elem.GetTransform();
		if (Faces.Num() < 4)
		{
			// (a hull whose faces cannot be had: the box round it)
			Shape.Kind = FSomaFluidSolids::FShape::EKind::Box;
			PutAt(Own.TransformPosition(Elem.ElemBox.GetCenter()), Own.GetRotation());
			Shape.Half = FVector3f(Elem.ElemBox.GetExtent() * Scale);
			Rooms(Shape.Middle, Shape.Half, 0.f);
			Into.Shapes.Add(Shape);
			continue;
		}
		Shape.Kind = FSomaFluidSolids::FShape::EKind::Hull;
		PutAt(Own.GetLocation(), Own.GetRotation());
		Shape.PlaneFirst = Into.Planes.Num();
		for (const FPlane& Face : Faces)
		{
			// (the hull is as large as its component makes it: a face n.x = d of it is then (n / s).x = d)
			const FVector Normal = FVector(Face.X, Face.Y, Face.Z) / Scale.ComponentMax(FVector(1.e-6));
			const double Length = Normal.Size();
			if (Length > 1.e-9)
			{
				Into.Planes.Add(FVector4f(FVector3f(Normal / Length), float(Face.W / Length)));
			}
		}
		Shape.PlaneNum = Into.Planes.Num() - Shape.PlaneFirst;
		double Furthest = 0.0;
		for (const FVector& Corner : Elem.VertexData)
		{
			Furthest = FMath::Max(Furthest, (Corner * Scale).SizeSquared());
		}
		Shape.Round = float(FMath::Sqrt(Furthest));
		Rooms(Shape.Middle + Shape.Turn.RotateVector(FVector3f(Elem.ElemBox.GetCenter() * Scale)), FVector3f(Elem.ElemBox.GetExtent() * Scale), 0.f);
		Into.Shapes.Add(Shape);
	}
}

/** Whether something in the level is solid to the liquid: a body is known by its skin; and what does not stop a physics body does not stop liquid, nor do bars. */
static bool SomaFluidStops(const FSomaFluidState& Is, TConstArrayView<TObjectPtr<UPrimitiveComponent>> Passes, const UPrimitiveComponent* Comp)
{
	return !Is.Bodied.Contains(Comp->GetOwner()) && Comp->GetCollisionResponseToChannel(ECC_PhysicsBody) == ECR_Block && !Comp->ComponentHasTag(USomaFluidComponent::PoursThroughTag) && !Passes.Contains(Comp);
}

void USomaFluidComponent::Stands(const FBox& In, TMap<uint64, FSomaFluidBeside>& Out) const
{
	// (as GatherLevel finds it, and by the same numbers)
	Out.Reset();
	const UWorld* World = GetWorld();
	if (!World || !In.IsValid)
	{
		return;
	}
	TArray<FOverlapResult> Hits;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(SomaFluidAway), false);
	World->OverlapMultiByObjectType(Hits, In.GetCenter(), FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), FCollisionShape::MakeBox(In.GetExtent()), Params);
	for (const FOverlapResult& Hit : Hits)
	{
		const FSomaFluidFound Found(Hit);
		const UPrimitiveComponent* Comp = Found.Thing.Get();
		if (!Comp || !SomaFluidStops(*State, Passes, Comp))
		{
			continue;
		}
		const uint64 Key = uint64(Comp->GetUniqueID()) << 32;
		const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Comp);
		FSomaFluidBeside& Its = Out.FindOrAdd(Key | uint64(Found.Nth + 1));
		const UInstancedStaticMeshComponent* Many = Found.Nth != INDEX_NONE ? Cast<UInstancedStaticMeshComponent>(Comp) : nullptr;
		Its.Box = Many && Many->GetStaticMesh() ? Many->GetStaticMesh()->GetBoundingBox().TransformBy(Found.Where()) : Comp->Bounds.GetBox();
		if (Comp->Mobility == EComponentMobility::Movable)
		{
			Its.Moves = Comp;
			Its.MovesAt = Comp->GetComponentTransform();
		}
		Its.At = Skeletal ? Comp->GetComponentTransform() : Found.Where();
		for (int32 b = 0; Skeletal && b < Skeletal->Bodies.Num(); ++b)
		{
			if (Skeletal->Bodies[b])
			{
				FSomaFluidBeside& Part = Out.FindOrAdd(Key | uint64(b + 1));
				Part.At = Skeletal->Bodies[b]->GetUnrealWorldTransform();
				Part.Box = Comp->Bounds.GetBox();
			}
		}
	}
}

void USomaFluidComponent::GatherLevel(const FBox& Round, float Dt)
{
	// (Several liquids may be at this at once, each on a thread of its own: what stands in the level is only read. A simple shape writes its own measures down again as it is asked for them, the same ones as before.)
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidGathersLevel);
	FSomaFluidState& Is = *State;
	const UWorld* World = GetWorld();
	if (!World || !Round.IsValid)
	{
		return;
	}
	// (asked about where it is, in a few boxes: between puddles in two rooms there is a good deal that none of it is near)
	Is.Whereabouts.Boxes(Is.Boxes);
	++Is.Stamp;
	TArray<FOverlapResult> Hits, More;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(SomaFluidLevel), false);
	for (const FBox3f& Each : Is.Boxes)
	{
		More.Reset();
		World->OverlapMultiByObjectType(More, FVector(Each.GetCenter()) + Is.Origin, FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), FCollisionShape::MakeBox(Each.GetExtent()), Params);
		Hits.Append(More);
	}
	const float Reach = Is.Solver.Reach();
	// The shapes of something solid, where it is now; and how it is moving, from where it was a frame ago.
	// (and by which number what the liquid pushes it with is told: nothing, if it is not to be told)
	int32 Part = 0;
	const auto AddShapes = [&Is, &Part, Dt](const FKAggregateGeom& Geom, const FTransform& At, const FVector& Scale3D, uint64 Key)
	{
		FVector Linear = FVector::ZeroVector, Angular = FVector::ZeroVector;
		FSomaFluidMoved& Was = Is.Movers.FindOrAdd(Key);
		if (Was.Stamp + 1 == Is.Stamp && Dt > 1.e-5f && !At.Equals(Was.At, 1.e-5))
		{
			Linear = (At.GetLocation() - Was.At.GetLocation()) / double(Dt);
			// (how it turned, from the part of the turn that is exactly nothing for a thing that has not turned: the
			// angle got by way of the other part is off by a little for a small turn, and a little is a great deal a
			// long way from the middle of something large)
			const FQuat Turn = At.GetRotation() * Was.At.GetRotation().Inverse();
			const FVector About = FVector(Turn.X, Turn.Y, Turn.Z) * (Turn.W < 0.0 ? -1.0 : 1.0);
			if (const double Sine = About.Size(); Sine > 1.e-7)
			{
				Angular = About * (2.0 * FMath::Atan2(Sine, FMath::Abs(Turn.W)) / (Sine * double(Dt)));
			}
			if (Linear.SizeSquared() > 4000.0 * 4000.0)
			{
				Linear = FVector::ZeroVector;
				Angular = FVector::ZeroVector;
			}
		}
		Was.At = At;
		Was.Stamp = Is.Stamp;
		const int32 ShapesBefore = Is.Solids.Shapes.Num();
		SomaFluidShapesOf(Geom, At, Scale3D, Is.Origin, Linear, Angular, Is.Solids);
		int32 Stays = ShapesBefore;
		for (int32 n = ShapesBefore; n < Is.Solids.Shapes.Num(); ++n)
		{
			FSomaFluidSolids::FShape& Shape = Is.Solids.Shapes[n];
			Shape.Tag = int32(Key >> 32);
			Shape.Part = Part;
			// (each particle looks at every shape there is: what none is near is no use to any)
			if (Is.Whereabouts.IsNear(Shape.Bounds))
			{
				if (Stays != n)
				{
					Is.Solids.Shapes[Stays] = Shape;
				}
				++Stays;
			}
		}
		Is.Solids.Shapes.SetNum(Stays, EAllowShrinking::No);
	};
	Is.Seen.Reset();
	for (const FOverlapResult& Hit : Hits)
	{
		// (a mesh of many instances is found once for each of them that is here)
		const FSomaFluidFound Found(Hit);
		UPrimitiveComponent* Comp = Found.Thing.Get();
		if (!Comp || Is.Seen.Contains(Found))
		{
			continue;
		}
		Is.Seen.Add(Found);
		if (!SomaFluidStops(Is, Passes, Comp))
		{
			continue;
		}
		const uint64 Key = uint64(Comp->GetUniqueID()) << 32;
		if (const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Comp))
		{
			for (int32 b = 0; b < Skeletal->Bodies.Num(); ++b)
			{
				const FBodyInstance* Instance = Skeletal->Bodies[b];
				const UBodySetup* Setup = Instance ? Instance->GetBodySetup() : nullptr;
				if (Setup)
				{
					Part = Is.Pushes.NumberOf(Comp, Setup->BoneName);
					AddShapes(Setup->AggGeom, Instance->GetUnrealWorldTransform(), Skeletal->GetComponentScale(), Key | uint64(b + 1));
				}
			}
			continue;
		}
		UBodySetup* Setup = Comp->GetBodySetup();
		if (!Setup)
		{
			// Ground made of heights (a landscape), or nothing that can be read. Each piece of it is asked for what lies under the liquid that is over it.
			FSomaFluidLevelMesh& Mesh = Is.LevelMeshes.FindOrAdd(Found);
			const FTransform At = Found.Where();
			const FBox Its = Comp->Bounds.GetBox();
			TArray<FBox, TInlineAllocator<16>> Over;
			for (const FBox3f& Each : Is.Boxes)
			{
				if (const FBox Box = FBox(Each).ShiftBy(Is.Origin); Box.IntersectXY(Its))
				{
					Over.Add(Box);
				}
			}
			const bool bNew = !Mesh.Surface.IsValid() || !Mesh.At.Equals(At, 1.e-3);
			if (bNew || (Mesh.Ground.IsValid() && !Mesh.Ground->Has(Over)))
			{
				TSharedPtr<FSomaFluidSolids::FSurface, ESPMode::ThreadSafe> Surface = MakeShared<FSomaFluidSolids::FSurface, ESPMode::ThreadSafe>();
				Surface->Tag = int32(Comp->GetUniqueID());
				TUniquePtr<FSomaFluidGround> Ground = MakeUnique<FSomaFluidGround>();
				if (Ground->Reads(*Comp, Over, Is.Origin, *Surface))
				{
					Surface->Sort(Reach, false);
					if (bNew)
					{
						UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s is ground made of heights, and solid to the liquid: it is read where there is any (%d triangles so far)"), *GetPathName(), *Comp->GetPathName(), Surface->Triangles.Num() / 3);
					}
					Mesh.Ground = MoveTemp(Ground);
				}
				Mesh.Surface = Surface;
				Mesh.At = At;
			}
			if (Mesh.Surface->bSorted && Is.Whereabouts.IsNear(Mesh.Surface->Bounds))
			{
				Is.Solids.Surfaces.Add(Mesh.Surface);
			}
			continue;
		}
		if (Setup->GetCollisionTraceFlag() != CTF_UseComplexAsSimple && Setup->AggGeom.GetElementCount() > 0)
		{
			const FTransform Where = Found.Where();
			Part = Is.Pushes.NumberOf(Comp, NAME_None, Found.Nth);
			AddShapes(Setup->AggGeom, Where, Where.GetScale3D(), Key | uint64(Found.Nth + 1));
			continue;
		}
		// Solid as it is drawn: its triangles, read once and again whenever it has moved.
		FSomaFluidLevelMesh& Mesh = Is.LevelMeshes.FindOrAdd(Found);
		const FTransform At = Found.Where();
		if (!Mesh.Surface.IsValid() || !Mesh.At.Equals(At, 1.e-3))
		{
			TSharedPtr<FSomaFluidSolids::FSurface, ESPMode::ThreadSafe> Surface = MakeShared<FSomaFluidSolids::FSurface, ESPMode::ThreadSafe>();
			Surface->Tag = int32(Comp->GetUniqueID());
			SomaReadsTriangles(*Setup, At, Is.Origin, Surface->At, Surface->Triangles);
			Surface->Sort(Reach, Mesh.Surface.IsValid());
			UE_LOG(LogSomaLiquid, Log, TEXT("%s: %s is solid to the liquid as it is drawn: %d triangles read"), *GetPathName(), *Comp->GetPathName(), Surface->Triangles.Num() / 3);
			Mesh.Surface = Surface;
			Mesh.At = At;
		}
		if (Mesh.Surface->bSorted && Is.Whereabouts.IsNear(Mesh.Surface->Bounds))
		{
			Is.Solids.Surfaces.Add(Mesh.Surface);
		}
	}
}

void USomaFluidComponent::MakeRoom()
{
	FSomaFluidState& Is = Has();
	FSomaFluidSolver& Sim = Is.Solver;
	const FSomaFluidSolids& Lay = Is.SolidsOfStep();
	const double Now = GetWorld()->GetTimeSeconds();
	const auto Stays = [&Is, &Sim](int32 i) { return Is.InBasin(Sim.At[i]); };
	// (There is always to be room for an orb as large as any that has been thrown.)
	const int32 MayStay = FMath::Min(FMath::RoundToInt32(0.9f * float(MostParticles)), FMath::Max(MostParticles - Is.Orbs.GetLargest(), 0)), Full = FMath::RoundToInt32(0.97f * float(MostParticles));
	const int32 AtRest = FMath::Max(MostAtRest, 0);
	// (What something has come to was there already, and nothing goes for it.)
	Is.Woken = FMath::Clamp(Sim.Num() - MayStay, 0, Is.Woken);
	const auto Counts = [&Is, &Sim, AtRest]() { return FMath::Max(Sim.Num() + Is.Away.Num() - AtRest, Sim.Num() - Is.Woken); };
	// Of what dries up there is a little less in each frame, and while more comes in it goes the quicker the less room there is: so what lies about sinks away under a jet that pours on.
	Is.CameInAt = Is.bCameIn ? Now : Is.CameInAt;
	Is.bCameIn = false;
	const float Hurries = Now - Is.CameInAt < 0.25 ? FMath::GetMappedRangeValueClamped(FVector2f(float(MayStay), float(Full)), FVector2f(1.f, 8.f), float(Counts())) : 1.f;
	Is.Dried += Is.Drying.Goes(Sim, Lay, Hurries * FMath::Min(Is.FrameSeconds, 0.1f), DriesIn);
	// When nearly all the room is taken, liquid that has lain still on the ground makes some: not what lies on a body. What is put away goes first, for nobody is near that: what nobody
	// sees at once, and what may be seen dries up, but quickly.
	constexpr float Quickly = 0.75f;
	const int32 Drying = Is.Drying.GetNum();
	int32 Over = Sim.Num() + Is.Away.Num() - AtRest - Drying - MayStay;
	if (Over > 0 && Is.Away.Num() > 0)
	{
		const auto IsToGo = [&Is, Lies = LiesFor, bAny = bOldestMakesRoom](const FSomaFluidSolver& In, int32 i, float For)
		{
			return (bAny ? In.Age[i] > 0.f : In.Lain[i] > 0.f && In.Lain[i] + For > Lies) && !Is.InBasin(In.At[i]);
		};
		const int32 Unseen = Is.Away.TakesOut(IsToGo, Now, Over);
		Is.ForRoom += Unseen;
		Over -= Unseen;
		// (A piece that lies still is worked out again for as long as some of it dries, and some seconds longer. So a tenth of all there may be goes besides, and it is not woken for a few drops again and again.)
		Is.Away.Wakes([&Is, &Over, &IsToGo, Quickly, More = MostParticles / 10](FSomaFluidSolver& Keeps, float For)
		{
			const int32 Dries = Over > 0 ? Is.Drying.Dry(Keeps, FSomaFluidSolids(), [&Keeps, &IsToGo, For](int32 i) { return IsToGo(Keeps, i, For); }, Quickly, Over + More) : 0;
			Is.ForRoom += Dries;
			Over -= Dries;
			return Dries > 0;
		}, Now);
	}
	const int32 Coming = Is.Drying.GetNum() - Drying;
	Over = FMath::Max(Over, Sim.Num() - Is.Woken - Drying - MayStay);
	if (Over > 0)
	{
		const int32 Lying = Is.Drying.Dry(Sim, Lay, [&Is, &Sim, Lies = LiesFor](int32 i) { return Sim.Lain[i] > Lies && !Is.InBasin(Sim.At[i]); }, Quickly, Over);
		const int32 Oldest = Lying < Over && bOldestMakesRoom ? Is.Drying.DryOldest(Sim, Lay, Stays, Quickly, Over - Lying) : 0;
		Is.ForRoom += Lying + Oldest;
	}
	// And if more comes than has time for that, it goes at once. (What was drying has been counted; and what is to dry and is back in the next tick goes then, if it has to.)
	const int32 Dried = Is.Drying.GetNum(), AtOnce = Is.Drying.AtOnce(Sim, Lay, Stays, LiesFor, bOldestMakesRoom, Counts() - Coming - Full);
	Is.ForRoom += AtOnce - (Dried - Is.Drying.GetNum());
}

void USomaFluidComponent::MakeRoomFor(int32 Many)
{
	if (!State.IsValid())
	{
		return;
	}
	FSomaFluidState& Is = *State;
	const int32 Awake = (Is.bStepAsked ? Is.CountAsked : Is.Solver.Num()) + Is.Poured.Num() - Is.RoomToCome;
	if (const int32 Over = Awake + Is.Away.Num() + Many - MostParticles - FMath::Max(MostAtRest, 0); Over > 0 && Is.Away.Num() > 0)
	{
		Is.ForRoom += Is.Away.TakesOut([&Is](const FSomaFluidSolver& In, int32 i, float For) { return In.Age[i] > 0.f && !Is.InBasin(In.At[i]); }, GetWorld()->GetTimeSeconds(), Over, true);
	}
	const int32 Short = Many - HasRoomFor(Awake);
	if (Short <= 0)
	{
		return;
	}
	const auto Stays = [&Is](int32 i) { return Is.InBasin(Is.Solver.At[i]); };
	if (!Is.bStepAsked)
	{
		const int32 Dried = Is.Drying.GetNum(), AtOnce = Is.Drying.AtOnce(Is.Solver, Is.SolidsOfStep(), Stays, LiesFor, bOldestMakesRoom, Short);
		Is.ForRoom += AtOnce - (Dried - Is.Drying.GetNum());
	}
	else
	{
		// (Steps are on the graphics chip, and nothing leaves the liquid until they are taken up. So much of it may go then, and is counted as gone.)
		Is.RoomToCome += FMath::Clamp(Is.Drying.MayGoAtOnce(Is.Solver, Is.SolidsOfStep(), Stays, LiesFor, bOldestMakesRoom) - Is.RoomToCome, 0, Short);
	}
}

void USomaFluidComponent::TakeBack()
{
	// What has fallen into a pool is the pool's again (a ring where it went in), and what has fallen out of the world is gone.
	FSomaFluidState& Is = Has();
	FSomaFluidSolver& Sim = Is.Solver;
	// What falls as fast as liquid goes, and down more than along, may have got out of the level: it is asked whether there is anything in its way (DeepestFall). A
	// few are asked in each frame, for a whole jet may go down a shaft.
	const float Plunge = DeepestFall > 0.f ? FMath::Square(0.98f * Sim.TopSpeed) : MAX_flt;
	const auto Plunges = [&Sim, Plunge](int32 i) { return Sim.Going[i].Z < -0.7f * Sim.TopSpeed && Sim.Going[i].SizeSquared() > Plunge; };
	constexpr int32 MostAsked = 16;
	const uint32 AskEvery = uint32(FMath::DivideAndRoundUp(FMath::Max(Is.Plunged, 1), MostAsked));
	int32 Plunged = 0;
	ON_SCOPE_EXIT { Is.Plunged = Plunged; };
	const auto FallsForGood = [this, AskEvery, &Is, &Sim, &Plunged](int32 i, const FVector& At)
	{
		const UWorld* In = GetWorld();
		if ((uint32(Plunged++) + Is.Ticks) % AskEvery != 0 || !In)
		{
			return false;
		}
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(SomaFluidFalls), false, GetOwner());
		return !In->LineTraceTestByObjectType(At, At + FVector(Sim.Going[i].GetSafeNormal()) * double(DeepestFall), FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), Params);
	};
	const UWorld* World = GetWorld();
	const AWorldSettings* Settings = World ? World->GetWorldSettings() : nullptr;
	const double Lowest = Settings ? double(Settings->KillZ) : -1.e9;
	// (Which may go is looked at first, on many threads: whether it is held, over a drain, or within a centimetre of what is under a
	// pool's surface, for each that goes in stirs that a little. Those are gone through after it, one after the other, as they lie.)
	TArray<USomaLiquidComponent*, TInlineAllocator<8>> Into;
	for (const TWeakObjectPtr<USomaLiquidComponent>& Each : Is.Pools)
	{
		if (USomaLiquidComponent* Pool = Each.Get())
		{
			Into.Add(Pool);
		}
	}
	const double Wide = 0.55 * double(GetSpacing());
	const auto InDrain = [&Is](const FVector& At) { return Is.Drains.ContainsByPredicate([&At](const FSomaFluidState::FPlace& Each) { return Each.Has(At); }); };
	TArray<TArray<int32>, TInlineAllocator<32>> May;
	May.SetNum(SomaFluidRuns(Sim.Num()));
	SomaFluidInRuns(TEXT("SomaFluidGoes"), Sim.Num(), [&Is, &Sim, &Into, &InDrain, &Plunges, &May, Lowest, Wide](int32 Which, int32 First, int32 End)
	{
		// (A level has pools in many places, and all of this liquid lies in one or two: only those are asked for each particle that any of the run may be in.)
		FBox3f Round(ForceInit);
		for (int32 i = First; i < End; ++i)
		{
			Round += Sim.At[i];
		}
		const FBox Here = FBox(FVector(Round.Min) + Is.Origin, FVector(Round.Max) + Is.Origin).ExpandBy(1.5);
		TArray<const USomaLiquidComponent*, TInlineAllocator<8>> Near;
		for (const USomaLiquidComponent* Pool : Into)
		{
			if (Pool->MayHold(Here))
			{
				Near.Add(Pool);
			}
		}
		for (int32 i = First; i < End; ++i)
		{
			if (Sim.InPipe(i))
			{
				continue;
			}
			const FVector At = FVector(Sim.At[i]) + Is.Origin;
			bool bMay = At.Z < Lowest || Plunges(i) || InDrain(At);
			for (int32 n = 0; n < Near.Num() && !bMay; ++n)
			{
				bMay = Near[n]->HasTaken(At, Wide) || Near[n]->IsUnder(At - FVector(0.0, 0.0, 1.0));
			}
			if (bMay)
			{
				May[Which].Add(i);
			}
		}
	});
	TArray<int32, TInlineAllocator<256>> InOrder;
	for (const TArray<int32>& Each : May)
	{
		InOrder.Append(Each);
	}
	for (int32 n = InOrder.Num() - 1; n >= 0; --n)
	{
		const int32 i = InOrder[n];
		if (Sim.InPipe(i))
		{
			// (the pipe may well lie in a pool, or under a drain)
			continue;
		}
		const FVector At = FVector(Sim.At[i]) + Is.Origin;
		if (At.Z < Lowest || (Plunges(i) && FallsForGood(i, At)))
		{
			if (!Is.bSaidFell)
			{
				Is.bSaidFell = true;
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: liquid falls out of the world at %.0f %.0f, and is gone: nothing that is solid to it is in its way there. (This is said once.)"), *GetPathName(), At.X, At.Y);
			}
			Sim.Remove(i);
			++Is.FellOut;
			continue;
		}
		if (Sim.HeldBy(i) != INDEX_NONE)
		{
			// (what a pull holds is somebody's: it goes into no pool it lies in, and down no grating it passes over)
			continue;
		}
		if (InDrain(At))
		{
			Sim.Remove(i);
			++Is.IntoDrains;
			continue;
		}
		for (USomaLiquidComponent* Pool : Into)
		{
			if (Pool->HasTaken(At, Wide))
			{
				Pool->FallsIn(At, Sim.Going[i].Z);
				Sim.Remove(i);
				++Is.IntoPools;
				break;
			}
		}
	}
}

/** For each of the liquids the first of them that is the same one, be it out of a pool or not (FSomaLiquidWash::InPool): two with the same number here are one and the same liquid. */
static TArray<int32, TInlineAllocator<16>> SomaFluidPlain(const TArray<FSomaLiquid>& Liquids)
{
	TArray<FName, TInlineAllocator<16>> Names;
	TArray<int32, TInlineAllocator<16>> Plain;
	for (const FSomaLiquid& Liquid : Liquids)
	{
		Names.Add(FSomaLiquidWash::OutOfPool(Liquid.Name));
		Plain.Add(Names.IndexOfByKey(Names.Last()));
	}
	return Plain;
}

void USomaFluidComponent::Mark()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidMarks);
	// (Steps that have been asked for since are not waited for: neither here nor in whatever else tells what the last ones left.)
	FSomaFluidState& Is = *State;
	const FSomaFluidSolver& Sim = Is.Solver;
	const FSomaFluidSolids& Lay = Is.SolidsOfStep();
	// Which vertices of each skinned mesh liquid lies on now, for whoever shows them wet; and where the liquid is.
	TArray<FSomaFluidSkinned*, TInlineAllocator<16>> Lies;
	Lies.Init(nullptr, Lay.NumClouds);
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		for (const int32 v : Each.Touched)
		{
			Each.Marked[v] = 0;
		}
		Each.Touched.Reset();
		Each.TouchedBy.Reset();
		// (which of the clouds it was: by its number, as meshes may have come and gone since)
		Each.Cloud = INDEX_NONE;
		for (int32 c = 0; c < Lay.NumClouds && Each.Number != INDEX_NONE; ++c)
		{
			if (Lay.Clouds[c].Tag == Each.Number)
			{
				Each.Cloud = c;
				Lies[c] = &Each;
			}
		}
	}
	// (What the particles lie near is found from the liquid and what was solid to its step: here, or already,
	// beside the game, by the work that stepped it. It is put on the skins here, in the particles' order.)
	FSomaFluidMarks& Marks = Is.Marks;
	if (!Marks.bFound)
	{
		Marks.Find(Sim, Lay, Is.Frame);
		LooksAtOrbs(Lay);
	}
	Marks.bFound = false;
	Is.OnBodies = Marks.OnBodies;
	Is.OnThings = Marks.OnThings;
	Is.InAir = Marks.InAir;
	// What each skin needs for what comes to it is made beforehand, and which liquids are told from the rest and which stick.
	TArray<float, TInlineAllocator<16>> StickyOf;
	for (int32 k = 0; k < Liquids.Num(); ++k)
	{
		StickyOf.Add(LeavesSticky(k));
	}
	const auto Sticks = [&StickyOf](int32 Liquid) { return StickyOf.IsValidIndex(Liquid) ? StickyOf[Liquid] : 0.f; };
	// (for each liquid, one bit for each other whose film stays where that liquid runs over it: FSomaLiquidBehaviour::bRinses)
	TArray<uint64, TInlineAllocator<16>> LeavesFilms;
	LeavesFilms.Init(0, Liquids.Num());
	for (int32 k = 0; k < Liquids.Num(); ++k)
	{
		for (int32 Other = 0; Other < FMath::Min(Liquids.Num(), 64); ++Other)
		{
			LeavesFilms[k] |= Liquids[k].Behaviour.TakesAlong(Liquids[Other].Behaviour) ? 0 : uint64(1) << Other;
		}
	}
	const int32 Used = FMath::Min(Marks.Used, Marks.Batches.Num()), Clouds = Lies.Num();
	int32 NumHits = 0;
	for (int32 b = 0; b < Used; ++b)
	{
		for (const TArray<FSomaFluidMarks::FHit>& Hits : Marks.Batches[b].Hits)
		{
			NumHits += Hits.Num();
		}
		for (const FSomaFluidMarks::FCame& Came : Marks.Batches[b].Came)
		{
			if (!Lies.IsValidIndex(Came.Cloud) || !Lies[Came.Cloud])
			{
				continue;
			}
			FSomaFluidSkinned& Each = *Lies[Came.Cloud];
			const int32 Most = !Each.bOwn ? Came.Last : Each.VertexOf.Num() > 0 ? FMath::Max(Each.VertexOf) : INDEX_NONE;
			if (Each.Marked.Num() <= Most)
			{
				Each.Marked.SetNumZeroed(Most + 1);
			}
			if (Is.IsApart(Came.Liquid))
			{
				continue;
			}
			if (Each.Wet.Num() <= Came.Last)
			{
				Each.Wet.SetNumZeroed(FMath::Max(Came.Last + 1, Each.NumVerts));
			}
			if (Each.WetKind.Num() < Each.Wet.Num())
			{
				Each.WetKind.SetNumZeroed(Each.Wet.Num());
			}
			if (Came.bSquare && (Sticks(Came.Liquid) > 0.f || Each.Tack.Num() > 0))
			{
				if (Each.Tack.Num() < Each.Wet.Num())
				{
					Each.Tack.SetNumZeroed(Each.Wet.Num());
				}
				if (Each.Fresh.Num() < Each.Tack.Num())
				{
					Each.Fresh.SetNumZeroed(Each.Tack.Num());
				}
			}
		}
	}
	if (Marks.Done.Num() < FSomaFluidMarks::Shares * Clouds)
	{
		Marks.Done.SetNum(FSomaFluidMarks::Shares * Clouds);
	}
	TArray<int32, TInlineAllocator<16>> Plain;
	if (Is.Skinned.ContainsByPredicate([](const FSomaFluidSkinned& Each) { return Each.Washed.Num() > 0; }))
	{
		Plain = SomaFluidPlain(Liquids);
	}
	ParallelFor(TEXT("SomaFluidMarked"), FSomaFluidMarks::Shares, 1, [&Is, &Marks, &Lies, &Sticks, &LeavesFilms, &Plain, Used, Clouds](int32 Share)
	{
		for (int32 c = 0; c < Clouds; ++c)
		{
			FSomaFluidMarks::FDone& Of = Marks.Done[Share * Clouds + c];
			Of.Touched.Reset();
			Of.Kinds.Reset();
			Of.NumWet = 0;
			Of.Last = INDEX_NONE;
		}
		for (int32 b = 0; b < Used; ++b)
		{
			for (const FSomaFluidMarks::FHit& Hit : Marks.Batches[b].Hits[Share])
			{
				if (!Lies.IsValidIndex(Hit.Cloud) || !Lies[Hit.Cloud])
				{
					continue;
				}
				FSomaFluidSkinned& Each = *Lies[Hit.Cloud];
				FSomaFluidMarks::FDone& Of = Marks.Done[Share * Clouds + Hit.Cloud];
				const int32 Local = Hit.Vertex, Vertex = !Each.bOwn ? Local : Each.VertexOf.IsValidIndex(Local) ? Each.VertexOf[Local] : INDEX_NONE;
				const uint8 Liquid = uint8(Hit.Liquid);
				const float So = Hit.Much;
				if (!Each.Marked.IsValidIndex(Vertex))
				{
					continue;
				}
				if (!Each.Marked[Vertex] && Hit.bCovers)
				{
					Each.Marked[Vertex] = 1;
					Of.Touched.Add({ FSomaFluidMarks::Turn(b, Hit.Nth), Vertex, Liquid });
				}
				if (Is.IsApart(Liquid))
				{
					// (some of a liquid that is told from the rest lies there, and wets nothing)
					continue;
				}
				// (A place is wet with the liquid that wetted it last: one that comes over a place another liquid wetted
				// takes it over once it lies on it squarely. A stickier film stays there, unless the liquid that comes rinses it away.)
				const uint8 Was = Each.WetKind[Local];
				if (Each.Wet[Local] > 0.f && Was != Liquid && Was < 64 && LeavesFilms.IsValidIndex(Liquid) && ((LeavesFilms[Liquid] >> Was) & 1))
				{
					Of.LastAt = FSomaFluidMarks::Turn(b, Hit.Nth);
					Of.Last = int32(Liquid);
					continue;
				}
				if (Each.Wet[Local] <= 0.f || (Was != Liquid && So > 0.5f))
				{
					Each.WetKind[Local] = Liquid;
					if (!Of.Kinds.ContainsByPredicate([Liquid](const TPair<uint64, uint8>& Kind) { return Kind.Value == Liquid; }))
					{
						Of.Kinds.Emplace(FSomaFluidMarks::Turn(b, Hit.Nth), Liquid);
					}
				}
				if (So > 0.5f && Each.Washed.IsValidIndex(Local) && !(Plain.IsValidIndex(Each.WashedBy) && Plain.IsValidIndex(Liquid) && Plain[Liquid] == Plain[Each.WashedBy]))
				{
					// (it lies there again, or still: what is washed off there begins anew. The liquid that washes goes on over its own.)
					Each.Washed[Local] = 0.f;
				}
				if (So > Each.Wet[Local])
				{
					Of.NumWet += Each.Wet[Local] < 0.5f && So >= 0.5f ? 1 : 0;
					Each.Wet[Local] = So;
				}
				Of.LastAt = FSomaFluidMarks::Turn(b, Hit.Nth);
				Of.Last = int32(Liquid);
				// (and as sticky as the liquid that lies on it squarely: Stick)
				if (So > 0.5f && Each.Tack.IsValidIndex(Local))
				{
					const float Sticky = Sticks(Liquid);
					Each.Tack[Local] = Sticky;
					Each.Fresh[Local] = Sticky > 0.f ? 4 : 0;
				}
			}
		}
	}, NumHits < 4000 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
	// And what the shares did to each skin comes together, turn by turn.
	for (int32 c = 0; c < Clouds; ++c)
	{
		if (!Lies[c])
		{
			continue;
		}
		FSomaFluidSkinned& Each = *Lies[c];
		TArray<TPair<uint64, uint8>, TInlineAllocator<16>> Kinds;
		uint64 LastAt = 0;
		int32 Last = INDEX_NONE, Next[FSomaFluidMarks::Shares] = {};
		for (int32 Share = 0; Share < FSomaFluidMarks::Shares; ++Share)
		{
			const FSomaFluidMarks::FDone& Of = Marks.Done[Share * Clouds + c];
			Kinds.Append(Of.Kinds);
			Each.NumWet += Of.NumWet;
			if (Of.Last != INDEX_NONE && (Last == INDEX_NONE || Of.LastAt > LastAt))
			{
				LastAt = Of.LastAt;
				Last = Of.Last;
			}
		}
		Each.WetBy = Last != INDEX_NONE ? Last : Each.WetBy;
		Kinds.Sort([](const TPair<uint64, uint8>& A, const TPair<uint64, uint8>& B) { return A.Key < B.Key; });
		for (const TPair<uint64, uint8>& Kind : Kinds)
		{
			Each.Kinds.AddUnique(Kind.Value);
		}
		for (;;)
		{
			const FSomaFluidMarks::FDone::FFirst* First = nullptr;
			int32 From = 0;
			for (int32 Share = 0; Share < FSomaFluidMarks::Shares; ++Share)
			{
				const TArray<FSomaFluidMarks::FDone::FFirst>& Theirs = Marks.Done[Share * Clouds + c].Touched;
				if (Next[Share] < Theirs.Num() && (!First || Theirs[Next[Share]].At < First->At))
				{
					First = &Theirs[Next[Share]];
					From = Share;
				}
			}
			if (!First)
			{
				break;
			}
			++Next[From];
			Each.Touched.Add(First->Vertex);
			Each.TouchedBy.Add(First->Liquid);
		}
	}
	++Is.Frame;
	const double Paints = FPlatformTime::Seconds();
	PaintWet();
	Is.MarkMs[5] += 1000.0 * (FPlatformTime::Seconds() - Paints);
}

bool USomaFluidComponent::FilmByMap(int32 Liquid) const
{
	// The films of the liquids in the plugin's own look are painted into a map for each mesh (FSomaWetMap); a liquid
	// for which the game has materials of its own is shown in those (ShowWet).
	return FSomaWetMap::CanBe() && Liquids.IsValidIndex(Liquid) && Liquids[Liquid].bLeavesFilm && !Liquids[Liquid].WetMaterial && !Liquids[Liquid].WetOverMaterial
		&& State.IsValid() && State->Thick.IsValidIndex(Liquid) && State->Thick[Liquid] < 0.f;
}

/**
 * The map of what wets a skinned mesh, if it has none yet and can have one (FSomaWetMap). NumPlaces: how many vertices of it are known by where they are (what
 * is worn is known by that alone: until it has been fitted there is nothing to lay a map out by).
 */
static void SomaFluidLayMap(FSomaFluidSkinned& Each, USkinnedMeshComponent* Mesh, int32 NumPlaces)
{
	if (Each.bMapTried)
	{
		return;
	}
	// (laid out beside the game: before anything lies on the skin, mostly)
	Each.bMapTried = true;
	if (!Each.bOwn && Each.Owner.IsValid())
	{
		Each.Map = Each.Owner->LayMap(*Mesh, NumPlaces);
	}
	else if (Each.RefAt.Num() > 0)
	{
		Each.Map = FSomaWetMap::Of(Mesh, Each.Lod, Each.RefAt, Each.RefFaces, Each.Triangles, Each.VertexOf);
	}
}

/** Whether the film on a skin is painted into a map of its own: on a body's skin, on what the liquid poses itself, and on what is worn once it is known where that is (NumPlaces). */
static bool SomaFluidHasMap(const FSomaFluidSkinned& Each, int32 NumPlaces)
{
	return Each.bOwn || (Each.Owner.IsValid() && (Each.Owner->IsSkin() || (Each.Owner->IsWorn() && NumPlaces > 0)));
}

void USomaFluidComponent::PreparesCoats()
{
	FSomaFluidState& Is = *State;
	Is.bCoatsToCome = false;
	bool bAny = false;
	for (int32 k = 0; k < Liquids.Num() && !bAny; ++k)
	{
		// (a pool shows what it leaves on skin itself, coat and all, and its loose liquid leaves nothing of its own there: bOnFilm)
		bAny = Liquids[k].Look.CoatThick > 0.f && (FilmByMap(k) || (Liquids[k].bOnFilm && FSomaWetMap::CanBe()));
	}
	if (!bAny)
	{
		return;
	}
	// It takes a second or so for each mesh, on threads beside the game: so it is begun as soon as somebody is known, however far off. The film's map comes first, which the coat is laid out over. Both have the mesh read on the game's thread, some milliseconds at worst:
	// what would take more than one millisecond in one look is left for the next.
	const double Until = FPlatformTime::Seconds() + 0.001;
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		USkinnedMeshComponent* const Mesh = Each.Mesh.Get();
		const int32 NumPlaces = Each.NumVerts > 0 ? Each.NumVerts : Each.Made().At.Num();
		if (!Mesh || NumPlaces == 0 || !SomaFluidHasMap(Each, NumPlaces))
		{
			continue;
		}
		if (FPlatformTime::Seconds() < Until)
		{
			SomaFluidLayMap(Each, Mesh, NumPlaces);
			if (Each.Map.IsValid())
			{
				Each.Map->Prepares();
			}
		}
		Is.bCoatsToCome |= Each.Map.IsValid() ? !Each.Map->IsPrepared() : !Each.bMapTried;
	}
}

void USomaFluidComponent::PaintWet()
{
	// The film the liquid leaves on skin, by a map for each mesh: each place on it is as wet as what lies there makes
	// it, whichever mesh it is on, and with the liquid that lies there. Painted from where the skins were for the steps
	// the marks are of (TickOfStep), and only those that any of it was near.
	FSomaFluidState& Is = *State;
	const FSomaFluidMarks& Marks = Is.Marks;
	const FSomaFluidSolids& Lay = Is.SolidsOfStep();
	// (The shader tells sixteen liquids apart, each by a place in its table of channels. A level may have many more, so the places go to those that lie on skin in this frame, as they are come upon.)
	constexpr int32 MostAtOnce = 16;
	constexpr uint8 NoFilm = 255, NoPlace = 254;
	uint8 PlaceOf[256];
	FMemory::Memset(PlaceOf, NoFilm, sizeof(PlaceOf));
	bool bAny = false;
	for (int32 k = 0; k < FMath::Min(Liquids.Num(), int32(NoPlace)); ++k)
	{
		if (FilmByMap(k))
		{
			PlaceOf[k] = NoPlace;
			bAny = true;
		}
	}
	if (!bAny)
	{
		return;
	}
	TArray<FSomaFluidSkinned*, TInlineAllocator<8>> On;
	float Reaches = 0.f, Texel = 0.f;
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		USkinnedMeshComponent* Mesh = Each.Mesh.Get();
		if (!Mesh || !SomaFluidHasMap(Each, Each.NumVerts))
		{
			continue;
		}
		SomaFluidLayMap(Each, Mesh, Each.NumVerts);
		if (!Each.Map.IsValid() || !Each.Map->IsReady() || Each.NumVerts != Each.Map->NumVertices())
		{
			continue;
		}
		if (Each.Kinds.ContainsByPredicate([&PlaceOf](uint8 Kind) { return PlaceOf[Kind] != NoFilm; }))
		{
			// (what it has on it is drawn on, whether any of the liquid is near it now or not)
			Each.Map->Show();
		}
		if (Each.Cloud != INDEX_NONE && Lay.Clouds[Each.Cloud].At.Num() > 0)
		{
			On.Add(&Each);
			Reaches = FMath::Max(Reaches, Each.Map->Reaches());
			Texel = FMath::Max(Texel, Each.Map->TexelWide());
		}
	}
	if (On.Num() == 0)
	{
		return;
	}
	TSharedPtr<FSomaWetFeet, ESPMode::ThreadSafe>* Free = nullptr;
	for (TSharedPtr<FSomaWetFeet, ESPMode::ThreadSafe>& Each : Is.WetFeet)
	{
		if (!Each.IsValid() || Each.IsUnique())
		{
			Free = &Each;
			break;
		}
	}
	if (!Free)
	{
		Free = &Is.WetFeet[0];
		Free->Reset();
	}
	if (!Free->IsValid())
	{
		*Free = MakeShared<FSomaWetFeet, ESPMode::ThreadSafe>();
	}
	FSomaWetFeet& Feet = **Free;
	Feet.Reset();
	float Spreads[MostAtOnce] = {};
	int32 Given = 0;
	for (int32 b = 0; b < FMath::Min(Marks.Used, Marks.Feet.Num()); ++b)
	{
		for (const FSomaFluidMarks::FFoot& Foot : Marks.Feet[b])
		{
			uint8& Place = PlaceOf[Foot.Liquid];
			if (Place == NoPlace && Given < MostAtOnce)
			{
				Spreads[Given] = FMath::Clamp(Liquids[Foot.Liquid].Look.CoatSpreads, 0.7f, 50.f);
				Place = uint8(Given++);
			}
			if (Place < MostAtOnce)
			{
				Feet.Add(Foot.At, Foot.Faces, Foot.Much * Spreads[Place], Place);
			}
		}
	}
	if (Feet.At.Num() == 0)
	{
		return;
	}
	// (a particle wets a little further round than it reaches itself, and no less than the map can show)
	Feet.Radius = SomaFluidFilm::PaintsTo * FMath::Max(Is.Solver.Spacing, Texel);
	Feet.Sort(Reaches);
	for (FSomaFluidSkinned* Each : On)
	{
		FUintVector2 Channels(0xFFFFFFFFu, 0xFFFFFFFFu);
		for (int32 k = 0; k < FMath::Min(Liquids.Num(), int32(NoPlace)); ++k)
		{
			// (a liquid that has not touched this mesh takes up none of its four)
			if (PlaceOf[k] == NoFilm || !Each->Kinds.Contains(uint8(k)))
			{
				continue;
			}
			const uint32 Channel = Each->Map->ChannelOf(this, k, Liquids[k].Look, true, Liquids[k].FilmDriesIn);
			if (const uint32 Place = PlaceOf[k]; Place < uint32(MostAtOnce))
			{
				uint32& Word = Place < 8 ? Channels.X : Channels.Y;
				const uint32 Shift = 4u * (Place & 7u);
				Word = (Word & ~(15u << Shift)) | (Channel << Shift);
			}
		}
		const FSomaFluidPose* const Pose = Each->PoseIn(Is.TickOfStep());
		if (!Pose || (Channels.X == 0xFFFFFFFFu && Channels.Y == 0xFFFFFFFFu))
		{
			continue;
		}
		UE::Tasks::TTask<TArray<FVector3f>> Places = CVarSomaFluidFilmBeside.GetValueOnGameThread() != 0 ? Each->VerticesBeside(*Pose) : UE::Tasks::TTask<TArray<FVector3f>>();
		if (TArray<FVector3f> At; !Places.IsValid() && Each->Vertices(*Pose, At))
		{
			Places = UE::Tasks::MakeCompletedTask<TArray<FVector3f>>(MoveTemp(At));
		}
		if (Places.IsValid())
		{
			Each->Map->Paint(MoveTemp(Places), Free->ToSharedRef(), Channels);
		}
	}
}

/**
 * Where all the vertices of a skinned mesh are now, in the world less Origin: as they were found for the liquid in this tick or the last,
 * and found here if it has not looked at them (nothing of it is near). bWaits: as this frame has them, or else as the last one had them,
 * taken along to where the bones are now. Empty: there is no telling.
 */
static TArray<FVector3f> SomaFluidPlaces(FSomaFluidSkinned& Each, uint32 Ticks, const FVector& Origin, bool bWaits)
{
	TArray<FVector3f> Places;
	if (const FSomaFluidPose& Last = Each.Now(); Last.Tick == 0 || Last.Tick + 1 < Ticks || !Each.Vertices(Last, Places))
	{
		Each.VerticesNow(Origin, Places, bWaits);
	}
	return Places;
}

/** The same, each mesh's worked out once: for whoever goes over the skins several times while nothing moves, as is done some ten times where a ball of glue bursts on somebody. Only once the frame's pose is known. */
class FSomaFluidPlacesOnce
{
public:
	FSomaFluidPlacesOnce(const FSomaFluidState& In, bool bInWaits) : Is(In), bWaits(bInWaits) {}

	/** (good until another mesh's are asked for) */
	const TArray<FVector3f>& Of(FSomaFluidSkinned& Each)
	{
		const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
		if (const TArray<FVector3f>* Known = At.Find(Mesh))
		{
			return *Known;
		}
		// (This frame's skin is begun all the same, aside. Of a mesh that is drawn it is on its way as it is, but one that nobody sees would be taken in the shape that it had when it was last asked for, however
		// long ago that is. Not done for GetWetAt and GetWetOn, which a game may ask before the frame's pose is known: that skin would then be worked out, and drawn, as the frame before had it.)
		if (Mesh && !bWaits && !Each.bOwn)
		{
			Each.Begins();
		}
		return At.Add(Mesh, SomaFluidPlaces(Each, Is.Ticks, Is.Origin, bWaits));
	}

private:
	const FSomaFluidState& Is;
	const bool bWaits;
	TMap<const USkinnedMeshComponent*, TArray<FVector3f>> At;
};

float USomaFluidComponent::GetWetAt(const AActor* Of, FVector Place, float Within, FName& OutLiquid, float& OutSticky)
{
	FSomaSkinAbout Known;
	return GetWetOn(Of, Place, Within, Known, OutLiquid, OutSticky);
}

float USomaFluidComponent::GetWetOn(const AActor* Of, const FVector& Place, float Within, FSomaSkinAbout& Known, FName& OutLiquid, float& OutSticky)
{
	OutLiquid = NAME_None;
	OutSticky = 0.f;
	if (!State.IsValid() || !Of || Within <= 0.f)
	{
		return 0.f;
	}
	FSomaFluidState& Is = *State;
	// (nothing has come to any of it yet: no need to know where it is)
	if (!Is.Skinned.ContainsByPredicate([Of](const FSomaFluidSkinned& Each) { return (Each.Wet.Num() > 0 || Each.Tack.Num() > 0) && Each.Mesh.IsValid() && Each.Mesh->GetOwner() == Of; }))
	{
		return 0.f;
	}
	int32 Num = 0, Meshes = 0;
	double Wet = 0.0, Sticky = 0.0;
	TArray<double, TInlineAllocator<16>> OfEach;
	OfEach.SetNumZeroed(Liquids.Num());
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
		if (!Mesh || Mesh->GetOwner() != Of)
		{
			continue;
		}
		if (!Known.On.IsValidIndex(Meshes))
		{
			Known.On.AddDefaulted();
		}
		FSomaSkinAbout::FOn& On = Known.On[Meshes++];
		if (On.Mesh.Get() != Mesh || On.Of == INDEX_NONE || On.Of != Each.NumVerts)
		{
			const TArray<FVector3f> At = SomaFluidPlaces(Each, Is.Ticks, Is.Origin, WaitsForSkin());
			On.Mesh = Mesh;
			On.Of = At.Num() > 0 ? Each.NumVerts : INDEX_NONE;
			On.Vertices.Reset();
			const FVector3f About(Place - Is.Origin);
			for (int32 v = 0; v < At.Num(); ++v)
			{
				if (FVector3f::DistSquared(At[v], About) <= Within * Within)
				{
					On.Vertices.Add(v);
				}
			}
		}
		for (const int32 v : On.Vertices)
		{
			++Num;
			Sticky += Each.Tack.IsValidIndex(v) ? double(Each.Tack[v]) : 0.0;
			if (Each.Wet.IsValidIndex(v) && Each.Wet[v] > 0.f)
			{
				Wet += double(FMath::Min(Each.Wet[v], 1.f));
				if (OfEach.IsValidIndex(Each.WetKind[v]))
				{
					OfEach[Each.WetKind[v]] += double(Each.Wet[v]);
				}
			}
		}
	}
	Known.On.SetNum(Meshes);
	if (Num == 0)
	{
		return 0.f;
	}
	int32 Most = INDEX_NONE;
	for (int32 k = 0; k < OfEach.Num(); ++k)
	{
		Most = OfEach[k] > (Most == INDEX_NONE ? 0.0 : OfEach[Most]) ? k : Most;
	}
	OutLiquid = Most != INDEX_NONE ? Liquids[Most].Name : NAME_None;
	OutSticky = float(Sticky / double(Num));
	return float(Wet / double(Num));
}

/** How many of its vertices are wet. */
static int32 SomaFluidCountWet(const FSomaFluidSkinned& Each)
{
	int32 Wet = 0;
	for (const float Much : Each.Wet)
	{
		Wet += Much >= 0.5f ? 1 : 0;
	}
	return Wet;
}

/**
 * Each of its vertices' share of its surface (FSomaFluidSkinned::Area), of where they are: a third of each triangle that it is a corner of. Worked out once.
 * (Without any places there is no telling, as of a mesh that is drawn coarser than it is made: what is known of it stays.)
 */
void SomaFluidAreas(FSomaFluidSkinned& Each, TConstArrayView<FVector3f> At)
{
	const int32 Num = At.Num();
	if (Num == 0 || Each.Area.Num() == Num)
	{
		return;
	}
	Each.Area.Reset();
	Each.Area.SetNumZeroed(Num);
	for (int32 t = 0; t + 2 < Each.Triangles.Num(); t += 3)
	{
		const int32 A = int32(Each.Triangles[t]), B = int32(Each.Triangles[t + 1]), D = int32(Each.Triangles[t + 2]);
		if (A < Num && B < Num && D < Num)
		{
			const float Third = ((At[B] - At[A]) ^ (At[D] - At[A])).Size() / 6.f;
			Each.Area[A] += Third;
			Each.Area[B] += Third;
			Each.Area[D] += Third;
		}
	}
}

static void SomaFluidSeeksTouches(FSomaFluidSkinned::FTouchesSought& Sought)
{
	FSomaFluidSkinned::FTouchesBy& By = Sought.Is;
	const TConstArrayView<FVector3f> At = Sought.At;
	const int32 Num = At.Num();
	By.Of = Num;
	TArray<uint8> Speaks;
	SomaFluidSpeakers(At, Sought.Triangles, TConstArrayView<FSomaFluidSample>(), By.Apart, Speaks);
	TArray<int32> For;
	For.SetNumUninitialized(Num);
	for (int32 v = 0; v < Num; ++v)
	{
		For[v] = Speaks.Num() == 0 || Speaks[v] ? By.At.Add(v) : int32(INDEX_NONE);
	}
	if (By.At.Num() < Num)
	{
		// (each of the others goes with the nearest of them that faces much as it does: there is one, or it would speak for itself)
		TArray<FVector3f> Faces;
		Faces.SetNumZeroed(Num);
		for (int32 t = 0; t + 2 < Sought.Triangles.Num(); t += 3)
		{
			const int32 X = int32(Sought.Triangles[t]), Y = int32(Sought.Triangles[t + 1]), Z = int32(Sought.Triangles[t + 2]);
			if (X < Num && Y < Num && Z < Num)
			{
				const FVector3f Across = (At[Y] - At[X]) ^ (At[Z] - At[X]);
				Faces[X] += Across;
				Faces[Y] += Across;
				Faces[Z] += Across;
			}
		}
		FSomaFluidPointGrid Grid;
		Grid.Build(By.Apart, By.At, At);
		ParallelFor(TEXT("SomaFluidTouchesBy"), Num, 1024, [&By, &For, &Faces, &Grid, &Speaks, At](int32 v)
		{
			if (Speaks[v])
			{
				return;
			}
			const FVector3f Faced = Faces[v].GetSafeNormal(1.e-12f);
			float Nearest = TNumericLimits<float>::Max();
			int32 Best = INDEX_NONE;
			Grid.ForEachNear(At[v], By.Apart, [&](const FSomaFluidPointGrid::FPoint& Other)
			{
				const float Off = FVector3f::DistSquared(Other.At, At[v]);
				if ((Off < Nearest || (Off == Nearest && Other.Index < Best)) && (Faces[Other.Index].GetSafeNormal(1.e-12f) | Faced) > 0.4f)
				{
					Nearest = Off;
					Best = Other.Index;
				}
			});
			For[v] = -2 - Best;
		});
		for (int32 v = 0; v < Num; ++v)
		{
			if (For[v] < 0)
			{
				const int32 Best = -2 - For[v];
				For[v] = Best >= 0 ? For[Best] : By.At.Add(v);
			}
		}
	}
	By.For.SetNumZeroed(By.At.Num());
	By.SpeaksFrom.SetNumZeroed(By.At.Num() + 1);
	for (int32 v = 0; v < Num; ++v)
	{
		By.For[For[v]] += Sought.Area[v];
		++By.SpeaksFrom[For[v] + 1];
	}
	for (int32 n = 0; n < By.At.Num(); ++n)
	{
		By.SpeaksFrom[n + 1] += By.SpeaksFrom[n];
	}
	By.Speaks.SetNumUninitialized(Num);
	TArray<int32> Next;
	Next.SetNumUninitialized(By.At.Num());
	for (int32 n = 0; n < By.At.Num(); ++n)
	{
		By.Speaks[By.SpeaksFrom[n]] = By.At[n];
		Next[n] = By.SpeaksFrom[n] + 1;
	}
	for (int32 v = 0; v < Num; ++v)
	{
		if (By.At[For[v]] != v)
		{
			By.Speaks[Next[For[v]]++] = v;
		}
	}
}

void SomaFluidTouchesBy(FSomaFluidSkinned& Each, TConstArrayView<FVector3f> At)
{
	/** After so many looks they are taken up, done or not: however many cores there are, the same look has them. */
	constexpr int32 After = 4;
	const int32 Num = At.Num();
	SomaFluidAreas(Each, At);
	if (Each.TouchesBy.Of != Num)
	{
		FSomaFluidSkinned::FTouchesBy All;
		All.Of = Num;
		All.At.SetNumUninitialized(Num);
		for (int32 v = 0; v < Num; ++v)
		{
			All.At[v] = v;
		}
		All.Speaks = All.At;
		All.SpeaksFrom = All.At;
		All.SpeaksFrom.Add(Num);
		All.For = Each.Area;
		Each.TouchesBy = MoveTemp(All);
		const TSharedRef<FSomaFluidSkinned::FTouchesSought, ESPMode::ThreadSafe> Begun = MakeShared<FSomaFluidSkinned::FTouchesSought, ESPMode::ThreadSafe>();
		Begun->At = At;
		Begun->Triangles = Each.Triangles;
		Begun->Area = Each.Area;
		Begun->Task = UE::Tasks::Launch(TEXT("SomaFluidTouchesBy"), [Begun]() { SomaFluidSeeksTouches(*Begun); }, LowLevelTasks::ETaskPriority::BackgroundHigh);
		Each.Sought = Begun;
	}
	else if (Each.Sought.IsValid() && ++Each.Sought->Looks >= After)
	{
		Each.Sought->Task.Wait();
		Each.TouchesBy = MoveTemp(Each.Sought->Is);
		Each.Sought.Reset();
	}
}

void USomaFluidComponent::Splats(const FSomaOrbStruck& Orb)
{
	// What is thick does not run off as it bursts: what of it was stopped there lies flat about that place. On a body that is on the side that it came from. Off the floor or a wall it
	// splashes up on whoever is as near.
	const float Thick = Liquids.IsValidIndex(Orb.Liquid) ? Liquids[Orb.Liquid].Look.CoatSplat : 0.f;
	const double Covers = double(FMath::Max(Orb.Volume, 0.f)) / double(FMath::Max(Thick, 0.05f)), Round = FMath::Sqrt(Covers / UE_DOUBLE_PI);
	if (Thick <= 0.f || Round < 4.0 || !State.IsValid())
	{
		return;
	}
	struct FOn
	{
		AActor* Body = nullptr;
		double Near = 1.0;
	};
	TArray<FOn, TInlineAllocator<4>> On;
	if (Orb.Body)
	{
		if (State->Skinned.ContainsByPredicate([&Orb](const FSomaFluidSkinned& Each) { return Each.IsBareOf(Orb.Body); }))
		{
			On.Add({ Orb.Body, 1.0 });
		}
	}
	else
	{
		for (const FSomaFluidSkinned& Each : State->Skinned)
		{
			const USkinnedMeshComponent* Mesh = Each.Mesh.Get();
			AActor* Body = Mesh ? Mesh->GetOwner() : nullptr;
			Mesh = Each.IsBareOf(Body) ? Mesh : nullptr;
			const double Off = Mesh ? FMath::Sqrt(Mesh->Bounds.GetBox().ComputeSquaredDistanceToPoint(Orb.At)) : Round;
			if (Off < Round)
			{
				// (as near as the nearest of its meshes is)
				FOn* Known = On.FindByPredicate([Body](const FOn& One) { return One.Body == Body; });
				FOn& One = Known ? *Known : On.Add_GetRef({ Body, 0.0 });
				One.Near = FMath::Max(One.Near, 1.0 - Off / Round);
			}
		}
	}
	const FVector Faces = Orb.Faces.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	const FVector Along = Orb.Body ? (Orb.Going.GetSafeNormal() - Faces).GetSafeNormal(UE_SMALL_NUMBER, FVector::DownVector) : Faces;
	const double Before = Orb.Body ? 30.0 : 8.0, Rises = Orb.Body ? 0.4 : 0.75, Least = Orb.Body ? 4.0 : 0.0;
	const FVector From = Orb.At - Along * Before;
	FVector Aside, Across;
	Along.FindBestAxisVectors(Aside, Across);
	const float Seen = GetFilmSeenFrom(Orb.Liquid);
	// (Given to them once all of it is found: whoever hears that somebody is washed may take the liquid away.)
	TArray<TPair<TWeakObjectPtr<AActor>, FSomaLiquidWash>> Leaves;
	for (const FOn& One : On)
	{
		FSomaFluidPlacesOnce Places(*State, WaitsForSkin());
		// (from where the skin begins on the way that it came: whoever walks has gone on since it struck, a hand's breadth and more, toward it or away)
		double First = Before;
		double Nearest = UE_DOUBLE_BIG_NUMBER;
		for (double Within = 0.35 * Round; Orb.Body && Within <= 1.5 * Round && Nearest >= UE_DOUBLE_BIG_NUMBER; Within *= 2.0)
		{
			for (FSomaFluidSkinned& Each : State->Skinned)
			{
				if (Each.IsBareOf(One.Body))
				{
					for (const FVector3f& At : Places.Of(Each))
					{
						const FVector Off = FVector(At) + State->Origin - From;
						const double Far = Off | Along;
						Nearest = Far >= -0.5 * Before && (Off - Far * Along).SizeSquared() < FMath::Square(Within) ? FMath::Min(Nearest, Far) : Nearest;
					}
				}
			}
			First = Nearest < UE_DOUBLE_BIG_NUMBER ? Nearest : First;
		}
		// Where some of it lies already it goes over that, and out beyond: a second litre on the same place covers as much more, all about the first. So it is as wide as it takes for three fifths
		// of it to lie on skin that had none. (The rest goes by, or lies on the rest.)
		constexpr int32 Rings = 32;
		constexpr double WidestBy = 1.8, Stays = 0.6;
		double Bare[Rings] = {};
		for (FSomaFluidSkinned& Each : State->Skinned)
		{
			if (!Each.IsBareOf(One.Body))
			{
				continue;
			}
			const TArray<FVector3f>& At = Places.Of(Each);
			SomaFluidAreas(Each, At);
			for (int32 v = 0; v < At.Num(); ++v)
			{
				const FVector Off = FVector(At[v]) + State->Origin - From;
				const double Far = Off | Along;
				const double Out = FMath::Max((Off - Far * Along).Size(), Orb.Body ? 0.0 : (Far - Before) / Rises);
				const int32 Ring = int32(Out / (WidestBy * Round) * Rings);
				const bool bHas = Each.Wet.IsValidIndex(v) && Each.WetKind.IsValidIndex(v) && Each.WetKind[v] == uint8(Orb.Liquid) && Each.Wet[v] >= Seen;
				if (Far >= (Orb.Body ? First - 1.0 : 0.0) && Ring < Rings && !bHas && (!Orb.Body || Far < First + Rises * Round + Least))
				{
					Bare[Ring] += double(Each.Area[v]);
				}
			}
		}
		double Lies = 0.0, Wide = WidestBy * Round;
		for (int32 r = 0; r < Rings; ++r)
		{
			Lies += Bare[r];
			if (Lies >= Stays * Covers * One.Near)
			{
				Wide = FMath::Max(0.5 * Round, WidestBy * Round * double(r + 1) / Rings);
				break;
			}
		}
		const auto Lays = [&](const FVector2D& Off, double Radius, double High)
		{
			FSomaLiquidWash& By = Leaves.Emplace_GetRef(One.Body, FSomaLiquidWash()).Value;
			By.With = Liquids[Orb.Liquid].Name;
			By.From = From + Along * (First - Before) + Aside * Off.X + Across * Off.Y;
			By.To = By.From + Along * (Before + High);
			By.Radius = float(0.9 * Radius);
			By.Fades = float(0.2 * Radius);
			By.Streaks = Orb.Body ? 3.f : 8.f;
		};
		// (a round one, and tongues all about it: no two orbs leave the same)
		FRandomStream Any(7919 * (Orb.Orb + 1));
		const double Up = Rises * (Orb.Body ? Round : Wide) + Least;
		Lays(FVector2D::ZeroVector, 0.85 * Wide, Up);
		constexpr int32 Tongues = 7;
		for (int32 n = 0; n < Tongues; ++n)
		{
			const double Turn = UE_DOUBLE_TWO_PI * (double(n) + Any.FRandRange(-0.35f, 0.35f)) / Tongues;
			Lays(FVector2D(FMath::Cos(Turn), FMath::Sin(Turn)) * (Wide * double(Any.FRandRange(0.7f, 1.1f))), Wide * double(Any.FRandRange(0.2f, 0.42f)), Up);
		}
	}
	for (const TPair<TWeakObjectPtr<AActor>, FSomaLiquidWash>& Each : Leaves)
	{
		if (AActor* Body = State.IsValid() ? Each.Key.Get() : nullptr)
		{
			WashOver(Body, Each.Value);
		}
	}
}

void USomaFluidComponent::Washes(double Now)
{
	// Something runs over bodies, clean as a rule: what lies on them there goes over to it and runs off with it, and what their skin and what
	// they wear are wet with, and how sticky that leaves them, goes place by place, as much of it as each wash says.
	FSomaFluidState& Is = *State;
	FSomaFluidSolver& Sim = Is.Solver;
	// (The map of what wets a mesh is one for all that wets it. The world's own loose liquid puts on it what has been washed; what is
	// by itself, as a creature made of liquid is, only knows that its own has gone.)
	const USomaFluidComponent* Worlds = Of(this, false);
	const bool bPaints = !Worlds || Worlds == this;
	const TArray<TPair<TWeakObjectPtr<const AActor>, FSomaLiquidWash>> Washing = MoveTemp(Is.Washing);
	Is.Washing.Reset();
	FSomaFluidPlacesOnce Places(Is, WaitsForSkin());
	for (const TPair<TWeakObjectPtr<const AActor>, FSomaLiquidWash>& One : Washing)
	{
		const AActor* Whose = One.Key.Get();
		const FSomaLiquidWash& By = One.Value;
		if (!Whose)
		{
			continue;
		}
		int32 With = By.With.IsNone() ? INDEX_NONE : FindLiquid(By.With);
		FSomaLiquid Known;
		if (With == INDEX_NONE && bPaints && !By.With.IsNone() && USomaLiquids::PresetByName(By.With.ToString(), Known))
		{
			With = AddLiquidOf(Known);
		}
		// (What runs down over them may be sticky itself. Glue that comes down on somebody leaves them so. Or all it leaves is its film.)
		const bool bItSticks = Liquids.IsValidIndex(With) && Liquids[With].Behaviour.Sticks > 0.f, bFilmAlone = bItSticks && !By.bLeavesSticky;
		const float Sticky = bFilmAlone ? 0.f : LeavesSticky(With);
		const TArray<int32, TInlineAllocator<16>> Plain = SomaFluidPlain(Liquids);
		TArray<bool, TInlineAllocator<16>> Goes, Joins;
		for (int32 k = 0; k < Liquids.Num(); ++k)
		{
			// (one that takes off every other, but doesn't rinse, leaves a stickier one where it is)
			const bool bStays = By.Off.Num() == 0 && Liquids.IsValidIndex(With) && !Liquids[With].Behaviour.TakesAlong(Liquids[k].Behaviour);
			Goes.Add(k != With && !bStays && By.TakesOff(Liquids[k].Name));
			Joins.Add(k != With && !Goes[k] && Plain.IsValidIndex(With) && Plain[k] == Plain[With]);
		}
		TArray<int32, TInlineAllocator<8>> Its;
		for (const FSomaFluidSkinned& Each : Is.Skinned)
		{
			if (const USkinnedMeshComponent* Mesh = Each.Mesh.Get(); Mesh && Mesh->GetOwner() == Whose)
			{
				Its.Add(Each.Number);
			}
		}
		// One particle after another, as chance has it. (Not what a pull holds, which is somebody's own body, nor what is still in a pipe, nor what lies on somebody else.)
		const FSomaFluidSolids& Lay = Is.SolidsOfStep();
		FSomaFluidHolds Holds(Sim);
		for (int32 i = FMath::Min(Sim.Num(), Sim.Touches.Num()) - 1; i >= 0; --i)
		{
			if (!Goes.IsValidIndex(Sim.Kind[i]) || !Goes[Sim.Kind[i]])
			{
				continue;
			}
			const float Share = By.At(FVector(Sim.At[i]) + Is.Origin);
			if (Share <= 0.f || Holds.By(i) != INDEX_NONE || Sim.InPipe(i))
			{
				continue;
			}
			const int32 On = Sim.Touches[i].Solid;
			if ((On != INDEX_NONE && Lay.IsCloud(On) && Lay.Clouds.IsValidIndex(On) && !Its.Contains(Lay.Clouds[On].Tag)) || Is.Rinses.FRand() >= Share)
			{
				continue;
			}
			if (With != INDEX_NONE)
			{
				Sim.Kind[i] = uint8(With);
				Sim.Age[i] = 1.e-3f;
			}
			else
			{
				Sim.Remove(i);
			}
		}
		for (FSomaFluidSkinned& Each : Is.Skinned)
		{
			USkinnedMeshComponent* Mesh = Each.Mesh.Get();
			if (!Mesh || Mesh->GetOwner() != Whose || (!bPaints && Each.Wet.Num() == 0))
			{
				continue;
			}
			const TArray<FVector3f>& At = Places.Of(Each);
			const int32 Num = At.Num();
			if (Num == 0)
			{
				continue;
			}
			if (Each.Washed.Num() != Num || Now - Each.WashedAt > 1.0 || Now < Each.WashedAt || Each.WashedBy != With)
			{
				// (it begins: whatever there is on each place now is all of it)
				Each.Washed.Init(0.f, Num);
				Each.WashedBy = With;
			}
			Each.Wet.SetNumZeroed(FMath::Max(Num, Each.Wet.Num()));
			Each.WetKind.SetNumZeroed(FMath::Max(Num, Each.WetKind.Num()));
			if (Sticky > 0.f && Each.Tack.Num() < Num)
			{
				Each.Tack.SetNumZeroed(Num);
			}
			std::atomic<bool> bMore{ false };
			SomaFluidInRuns(TEXT("SomaFluidWash"), Num, [&Each, &At, &By, &Goes, &Joins, &bMore, &Is, With, Sticky, bFilmAlone](int32, int32 First, int32 End)
			{
				bool bAny = false;
				for (int32 v = First; v < End; ++v)
				{
					float& Gone = Each.Washed[v];
					const int32 Kind = Each.WetKind[v];
					const bool bOther = Each.Wet[v] > 0.f && Kind != With;
					// (What lies there may be the same liquid out of a pool: drops of it, on this place and not on the skin between this and the next. The two run together: what is painted closes there too, and the place stays as they left it.)
					const bool bJoins = bOther && Joins.IsValidIndex(Kind) && Joins[Kind];
					if (bOther && !bJoins ? !Goes.IsValidIndex(Kind) || !Goes[Kind] : Gone >= 1.f)
					{
						continue;
					}
					const float Share = By.At(FVector(At[v]) + Is.Origin);
					if (Share <= 0.f)
					{
						continue;
					}
					bAny = true;
					Gone += (1.f - Gone) * Share;
					Gone = Gone > 0.985f ? 1.f : Gone;
					if (bJoins)
					{
						continue;
					}
					// (its film takes nothing of that off)
					if (!bFilmAlone && Each.Tack.IsValidIndex(v))
					{
						const float Left = FMath::Lerp(Each.Tack[v], Sticky, Share);
						Each.Tack[v] = Gone >= 1.f ? Sticky : Left < 0.03f ? 0.f : Left;
					}
					if (!bFilmAlone && Sticky <= 0.f && Each.Fresh.IsValidIndex(v))
					{
						Each.Fresh[v] = 0;
					}
					if (With == INDEX_NONE)
					{
						Each.Wet[v] = Gone >= 1.f ? 0.f : Each.Wet[v] * (1.f - Share);
					}
					else if (!bOther || Gone >= 0.5f)
					{
						// (a place is wet with one liquid, as far as this knows: with the clean one from when that is the most of it)
						Each.WetKind[v] = uint8(With);
						Each.Wet[v] = FMath::Max(Each.Wet[v], Gone);
					}
				}
				if (bAny)
				{
					bMore.store(true, std::memory_order_relaxed);
				}
			});
			if (!bMore.load())
			{
				if (Each.Kinds.Num() == 0)
				{
					// (it is not in the water at all)
					Each.Wet.Reset();
					Each.WetKind.Reset();
				}
				continue;
			}
			Each.WashedAt = Now;
			Each.bWashDue = bPaints;
			Each.NumWet = SomaFluidCountWet(Each);
			if (With != INDEX_NONE)
			{
				Each.Kinds.AddUnique(uint8(With));
				Each.WetBy = With;
			}
			else if (Each.NumWet == 0 && !bPaints && !Each.Wet.ContainsByPredicate([](float Much) { return Much > 0.02f; }))
			{
				// (nothing of this is left on it: what is there now is another's)
				SomaFluidUnwet(Each, this, true);
			}
		}
		HasWashed(Whose, Sticky);

	}
}

void USomaFluidComponent::TakesFilms()
{
	FSomaFluidState& Is = *State;
	const USomaFluidComponent* Worlds = Of(this, false);
	const bool bPaints = (!Worlds || Worlds == this) && FSomaWetMap::CanBe();
	const TArray<FSomaFluidState::FTaking> Taking = MoveTemp(Is.Taking);
	Is.Taking.Reset();
	FSomaFluidPlacesOnce Places(Is, WaitsForSkin());
	for (const FSomaFluidState::FTaking& One : Taking)
	{
		const USkinnedMeshComponent* On = One.On.Get();
		FSomaFluidSkinned* Each = !On ? nullptr : Is.Skinned.FindByPredicate([On](const FSomaFluidSkinned& Skin) { return Skin.Mesh.Get() == On; });
		if (!Each || (!bPaints && Each->Wet.Num() == 0))
		{
			continue;
		}
		TArray<bool, TInlineAllocator<16>> Goes;
		for (const FSomaLiquid& Liquid : Liquids)
		{
			const FName Plain = FSomaLiquidWash::OutOfPool(Liquid.Name);
			Goes.Add(One.Names.ContainsByPredicate([Plain](FName Name) { return FSomaLiquidWash::OutOfPool(Name) == Plain; }));
		}
		TArray<float> Gone;
		Gone.SetNumZeroed(bPaints ? Places.Of(*Each).Num() : 0);
		for (const TPair<int32, float>& Place : One.From)
		{
			const int32 v = Place.Key;
			const bool bWet = Each->Wet.IsValidIndex(v) && Each->Wet[v] > 0.f;
			if (bWet && (!Goes.IsValidIndex(Each->WetKind[v]) || !Goes[Each->WetKind[v]]))
			{
				// (another one lies there by now, and that stays)
				continue;
			}
			const float Stays = 1.f - FMath::Clamp(Place.Value, 0.f, 1.f);
			if (bWet)
			{
				Each->Wet[v] = Each->Wet[v] * Stays > 0.02f ? Each->Wet[v] * Stays : 0.f;
				if (Each->Tack.IsValidIndex(v))
				{
					Each->Tack[v] = Each->Tack[v] * Stays > 0.03f ? Each->Tack[v] * Stays : 0.f;
				}
				if (Each->Fresh.IsValidIndex(v))
				{
					Each->Fresh[v] = 0;
				}
			}
			if (Gone.IsValidIndex(v))
			{
				Gone[v] = 1.f - Stays;
			}
		}
		Each->NumWet = SomaFluidCountWet(*Each);
		if (Gone.Num() > 0)
		{
			SomaFluidLayMap(*Each, Each->Mesh.Get(), Gone.Num());
			if (Each->Map.IsValid() && Each->Map->IsReady())
			{
				Each->Map->PaintVertices(MoveTemp(Gone), FSomaWetMap::NoChannel);
			}
		}
	}
}

void USomaFluidComponent::DriesOn()
{
	FSomaFluidState& Is = *State;
	FSomaFluidSolver& Sim = Is.Solver;
	const FSomaFluidSolids& Lay = Is.SolidsOfStep();
	for (FSomaFluidState::FDryOn& One : Is.DryOn)
	{
		if (!One.bNow)
		{
			continue;
		}
		One.bNow = false;
		One.Was = 0.f;
		const AActor* Whose = One.Of.Get();
		TArray<bool, TInlineAllocator<16>> Goes;
		for (const FSomaLiquid& Liquid : Liquids)
		{
			const FName Plain = FSomaLiquidWash::OutOfPool(Liquid.Name);
			Goes.Add(One.Names.ContainsByPredicate([Plain](FName Name) { return FSomaLiquidWash::OutOfPool(Name) == Plain; }));
		}
		TArray<int32, TInlineAllocator<8>> Its;
		for (const FSomaFluidSkinned& Each : Is.Skinned)
		{
			if (const USkinnedMeshComponent* Mesh = Each.Mesh.Get(); Mesh && Whose && Mesh->GetOwner() == Whose)
			{
				Its.Add(Each.Number);
			}
		}
		if (Its.Num() == 0 || !Goes.Contains(true))
		{
			continue;
		}
		const auto IsOn = [&Lay, &Its](int32 Solid) { return Lay.IsCloud(Solid) && Lay.Clouds.IsValidIndex(Solid) && Its.Contains(Lay.Clouds[Solid].Tag); };
		FSomaFluidHolds Holds(Sim);
		for (int32 i = FMath::Min(Sim.Num(), Sim.Touches.Num()) - 1; i >= 0; --i)
		{
			if (!Goes.IsValidIndex(Sim.Kind[i]) || !Goes[Sim.Kind[i]] || !(IsOn(Sim.Touches[i].Solid) || (Sim.Rides[i] > 0.05f && IsOn(Sim.RideSolid[i]))))
			{
				continue;
			}
			if (Sim.Age[i] <= One.Fresh)
			{
				One.Was += Sim.Volume();
			}
			else if (One.Share > 0.f && Holds.By(i) == INDEX_NONE && Is.Dries.FRand() < One.Share)
			{
				Sim.Remove(i);
				++Is.Dried;
			}
		}
	}
}

void USomaFluidComponent::DryFilms(float DeltaTime, double Now)
{
	// What has been washed is put on the maps of what wets each mesh, thirty times a second; and a film that dries (FilmDriesIn) gets thinner, five times a second.
	FSomaFluidState& Is = *State;
	Is.DropsDryFor += DeltaTime;
	if (Is.DropsDryFor >= 0.2f)
	{
		// (The drops of it that still hang on somebody, or lie about, go before that, one here and one there: as long as one lies on a place that stays wet.)
		TArray<float, TInlineAllocator<16>> In, Goes;
		bool bAny = false;
		for (const FSomaLiquid& Liquid : Liquids)
		{
			In.Add(Liquid.bLeavesFilm ? FMath::Max(Liquid.FilmDriesIn, 0.f) : 0.f);
			Goes.Add(In.Last() > 0.f ? 1.f - FMath::Exp(-6.f * Is.DropsDryFor / In.Last()) : 0.f);
			bAny |= In.Last() > 0.f;
		}
		Is.DropsDryFor = 0.f;
		FSomaFluidSolver& Sim = Is.Solver;
		FSomaFluidHolds Holds(Sim);
		for (int32 i = bAny ? Sim.Num() - 1 : -1; i >= 0; --i)
		{
			const int32 Kind = Sim.Kind[i];
			if (In.IsValidIndex(Kind) && In[Kind] > 0.f && Sim.Age[i] > 0.25f * In[Kind] && Holds.By(i) == INDEX_NONE && Is.Dries.FRand() < Goes[Kind])
			{
				Sim.Remove(i);
				++Is.Dried;
			}
		}
	}
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		USkinnedMeshComponent* Mesh = Each.Mesh.Get();
		if (!Mesh)
		{
			continue;
		}
		// (without a renderer there is nothing to show it on)
		Each.bWashDue &= FSomaWetMap::CanBe();
		if (Each.bWashDue && (Now - Each.WashPaintedAt >= 0.03 || Now < Each.WashPaintedAt))
		{
			SomaFluidLayMap(Each, Mesh, Each.Washed.Num());
			if (Each.Map.IsValid() && Each.Map->IsReady())
			{
				// (all that has gone since it began, each time: a place is as clean as that, however often it is said)
				const bool bLeaves = Each.WashedBy != INDEX_NONE && FilmByMap(Each.WashedBy);
				Each.Map->PaintVertices(TArray<float>(Each.Washed), bLeaves ? Each.Map->ChannelOf(this, Each.WashedBy, Liquids[Each.WashedBy].Look, true, Liquids[Each.WashedBy].FilmDriesIn) : FSomaWetMap::NoChannel);
				Each.WashPaintedAt = Now;
				Each.bWashDue = false;
			}
			else if (!Each.Map.IsValid() || Each.Map->Fails())
			{
				Each.bWashDue = false;
			}
		}
		if (Each.Washed.Num() > 0 && !Each.bWashDue && (Now - Each.WashedAt > 1.0 || Now < Each.WashedAt))
		{
			// It is over. What has gone wholly has no more of the map's four; and with nothing left it is as it was before it was ever wet.
			Each.Washed.Reset();
			bool bLeft[256] = {};
			bool bAny = false;
			for (int32 v = 0; v < Each.Wet.Num(); ++v)
			{
				if (Each.Wet[v] > 0.02f)
				{
					bLeft[Each.WetKind[v]] = bAny = true;
				}
			}
			if (!bAny)
			{
				SomaFluidUnwet(Each, this, true);
				continue;
			}
			const TArray<int32, TInlineAllocator<16>> Plain = SomaFluidPlain(Liquids);
			for (int32 k = Each.Kinds.Num() - 1; k >= 0; --k)
			{
				// (what has run together with the same liquid out of a pool is there for as long as that is)
				if (!Each.Kinds.ContainsByPredicate([&Plain, &bLeft, Its = Each.Kinds[k]](uint8 Kind) { return bLeft[Kind] && (Kind == Its || (Plain.IsValidIndex(Kind) && Plain.IsValidIndex(Its) && Plain[Kind] == Plain[Its])); }))
				{
					if (Each.Map.IsValid())
					{
						Each.Map->Dry(this, Each.Kinds[k], true);
					}
					if (Each.Owner.IsValid())
					{
						Each.Owner->Unwets(Each.Kinds[k]);
					}
					Each.Kinds.RemoveAt(k);
				}
			}
		}
		if (Each.Wet.Num() == 0 || !Each.Kinds.ContainsByPredicate([this](uint8 Kind) { return Liquids.IsValidIndex(Kind) && Liquids[Kind].FilmDriesIn > 0.f; }))
		{
			continue;
		}
		if (Now - Each.WashedAt < 0.5)
		{
			Each.Drying = 0.f;
			continue;
		}
		Each.Drying += DeltaTime;
		if (Each.Drying < 0.2f)
		{
			continue;
		}
		const float For = Each.Drying;
		Each.Drying = 0.f;
		bool bWet = false;
		TArray<float, TInlineAllocator<16>> Less;
		for (const FSomaLiquid& Liquid : Liquids)
		{
			Less.Add(Liquid.FilmDriesIn > 0.f ? For / Liquid.FilmDriesIn : 0.f);
		}
		for (int32 v = 0; v < Each.Wet.Num(); ++v)
		{
			float& Much = Each.Wet[v];
			if (Much > 0.f)
			{
				Much = FMath::Max(Much - (Less.IsValidIndex(Each.WetKind[v]) ? Less[Each.WetKind[v]] : 0.f), 0.f);
				bWet |= Much > 0.f;
			}
		}
		if (!bWet)
		{
			SomaFluidUnwet(Each, this, true);
			continue;
		}
		Each.NumWet = SomaFluidCountWet(Each);
		for (int32 k = 0; k < Less.Num() && Each.Map.IsValid(); ++k)
		{
			if (Less[k] > 0.f && Each.Kinds.Contains(uint8(k)))
			{
				Each.Map->Dries(this, Less[k], k);
			}
		}
	}
}

void USomaFluidComponent::ShowWet()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidShowsWet);
	// What the liquid has left on skin: a film over a body's wet skin, in the material of the liquid that wetted
	// each place last (a film for each liquid, over its own places); and a coat over a head that is a mesh of its
	// own once most of it is wet, the whole of it in the material of the liquid that lay on it last.
	// (Nothing here reads the liquid itself, only what Mark left on the skins: so it does not wait for a step that
	// is being worked out beside the game, and can be done while one is.)
	if (!State.IsValid())
	{
		return;
	}
	FSomaFluidState& Is = *State;
	for (FSomaFluidSkinned& Each : Is.Skinned)
	{
		if (Each.NumWet == 0)
		{
			continue;
		}
		UMaterialInterface* WetOverMaterial = WetOverMaterials.IsValidIndex(Each.WetBy) ? WetOverMaterials[Each.WetBy].Get() : nullptr;
		// (what is in the mesh's map is shown by that: PaintWet)
		const bool bByMap = Each.Map.IsValid() && !Each.Map->Fails();
		if (!ShowsWetOn(Each, bByMap) && Each.bOwn)
		{
			// (one coat for the mesh, whatever wets it, wet where it has been wetted: see SomaWetCoat. A material
			// that knows no places is told the whole of it: fully wet once most of it has been wetted.)
			USkinnedMeshComponent* Mesh = Each.Mesh.Get();
			if (!Mesh || !WetOverMaterial || (bByMap && FilmByMap(Each.WetBy)))
			{
				continue;
			}
			SomaWetCoat::FTold Says;
			Says.Material = WetOverMaterial;
			Says.Whole = Each.Wet.Num() > 0 ? FMath::Clamp(1.6f * float(Each.NumWet) / float(Each.Wet.Num()), 0.f, 1.f) : 0.f;
			if (Each.Wet.Num() == Each.RefAt.Num())
			{
				Says.At = Each.RefAt;
				Says.Wet = Each.Wet;
				Says.Triangles = Each.Triangles;
			}
			// (the look of the liquid that lay there last, and again when that look is changed)
			if (Liquids.IsValidIndex(Each.WetBy) && !Liquids[Each.WetBy].WetOverMaterial && Is.Thick[Each.WetBy] < 0.f)
			{
				Says.Look = &Liquids[Each.WetBy].Look;
				Says.bLookLeft = true;
				Says.bLookNew = Each.CoatBy != Each.WetBy;
			}
			Says.bByPlace = bWetByPlace;
			const UWorld* World = GetWorld();
			SomaWetCoat::Tell(Mesh, this, Says, World ? World->GetTimeSeconds() : 0.0);
			Each.CoatBy = Each.WetBy;
			Each.Shown = Says.Whole;
		}
	}
}

USomaFluidSurfaceComponent* USomaFluidComponent::MakesSurface()
{
	AActor* Holds = GetOwner();
	if (!Holds)
	{
		return nullptr;
	}
	USomaFluidSurfaceComponent* Drawn = NewObject<USomaFluidSurfaceComponent>(Holds);
	Drawn->SetMobility(EComponentMobility::Movable);
	Drawn->SetUsingAbsoluteLocation(true);
	Drawn->SetUsingAbsoluteRotation(true);
	Drawn->SetUsingAbsoluteScale(true);
	// (drawn after a film on wet skin, which it lies on)
	Drawn->SetTranslucentSortPriority(1);
	Drawn->SetHiddenInGame(bKeptBack);
	return Drawn;
}

USomaFluidSurfaceComponent* USomaFluidComponent::DrawnBy(int32 Kind)
{
	USomaFluidSurfaceComponent* Drawn = Skins[Kind];
	if (!Drawn)
	{
		Drawn = MakesSurface();
		if (!Drawn)
		{
			return nullptr;
		}
		if (Materials.IsValidIndex(Kind) && Materials[Kind])
		{
			Drawn->SetMaterial(0, Materials[Kind]);
		}
		Drawn->SetLooksSolid(Liquids.IsValidIndex(Kind) && Liquids[Kind].bLooksSolid);
		Drawn->RegisterComponent();
		Skins[Kind] = Drawn;
	}
	return Drawn;
}

void USomaFluidComponent::HandChipSkin(int32 Kind, const TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe>& Skin, const FBox& Box, const FVector& OriginWas)
{
	USomaFluidSurfaceComponent* Drawn = State.IsValid() && Skins.IsValidIndex(Kind) && State->Skinned0.IsValidIndex(Kind) ? DrawnBy(Kind) : nullptr;
	if (!Drawn)
	{
		return;
	}
	Drawn->SetWorldLocation(OriginWas);
	Drawn->SetChipSkin(Skin, Skin.IsValid() ? Box : FBox(ForceInit));
	State->Skinned0[Kind] = Skin.IsValid() ? 1 : 0;
}

void SomaFluidViews(const UWorld* World, FSomaFluidViews& Out, bool bNotBehind)
{
	Out.Reset();
	if (!World || !World->IsGameWorld())
	{
		return;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* Player = It->Get();
		const ULocalPlayer* Local = Player ? Player->GetLocalPlayer() : nullptr;
		if (!Local)
		{
			continue;
		}
		FViewport* In = Local->ViewportClient ? Local->ViewportClient->Viewport : nullptr;
		FSceneViewProjectionData Sees;
		FMatrix Shows = FMatrix::Identity;
		// (worn on the head: each eye sees something else)
		if (In && !(GEngine && GEngine->IsStereoscopic3D(In)) && Local->GetProjectionData(In, Sees))
		{
			Shows = Sees.ComputeViewProjectionMatrix();
		}
		else if (!FApp::CanEverRender() && Player->PlayerCameraManager)
		{
			// (a game that draws nothing, as tests are played, has no window: it goes by what its camera would show, so that what it plays is what a game that draws does)
			FMatrix View, Projection;
			UGameplayStatics::GetViewProjectionMatrix(Player->PlayerCameraManager->GetCameraCacheView(), View, Projection, Shows);
		}
		else
		{
			Out.Reset();
			return;
		}
		GetViewFrustumBounds(Out.AddDefaulted_GetRef(), Shows, bNotBehind);
	}
}

/**
 * How much there is of each liquid, and which get a new skin in this frame (NumOf, WantsSkin). One that no player has
 * before them keeps the skin it has, and so does one that has been behind something for a while. Now and then it gets a
 * new one all the same: that has to have grown with the liquid, and what is seen in the first frame or two after it
 * has come out from behind a wall is an old one. (The players' cameras are where they will be for this frame: they are
 * moved before what ticks after the work of the frame. So what comes into view by a turn of the camera has a new skin
 * by then.) What else looks at it, a mirror or a picture in the picture, is known by its having been drawn.
 */
static void SomaFluidWhoSees(const UWorld* World, FSomaFluidState& Is, TConstArrayView<TObjectPtr<USomaFluidSurfaceComponent>> Drawn, int32 Kinds, bool bOne, float Dt)
{
	const FSomaFluidSolver& Sim = Is.Solver;
	Is.NumOf.Init(0, Kinds);
	Is.WantsSkin.Init(1, Kinds);
	if (Is.InViewSince.Num() != Kinds)
	{
		Is.InViewSince.Init(-1.0, Kinds);
	}
	struct FOf
	{
		FBox3f Box = FBox3f(ForceInit);
		int32 Num = 0;
	};
	TArray<FOf> InRuns;
	InRuns.SetNum(Kinds * SomaFluidRuns(Sim.Num()));
	SomaFluidInRuns(TEXT("SomaFluidOfEach"), Sim.Num(), [&Sim, &InRuns, Kinds, bOne, Dt](int32 Which, int32 First, int32 End)
	{
		for (int32 i = First; i < End; ++i)
		{
			if (Sim.Kind[i] < Kinds)
			{
				FOf& Its = InRuns[Which * Kinds + (bOne ? 0 : Sim.Kind[i])];
				++Its.Num;
				Its.Box += Sim.At[i];
				Its.Box += Sim.At[i] + Sim.Going[i] * Dt;
			}
		}
	});
	TArray<FBox3f, TInlineAllocator<16>> Round;
	Round.Init(FBox3f(ForceInit), Kinds);
	for (int32 n = 0; n < InRuns.Num(); ++n)
	{
		Is.NumOf[n % Kinds] += InRuns[n].Num;
		Round[n % Kinds] += InRuns[n].Box;
	}
	FSomaFluidViews Views;
	if (CVarSomaFluidSkinUnseen.GetValueOnGameThread() == 0)
	{
		SomaFluidViews(World, Views);
	}
	if (Views.Num() == 0)
	{
		return;
	}
	const double Now = World->GetTimeSeconds(), Beyond = 10.0 * Sim.Spacing + 200.0 * Dt + 10.0;
	for (int32 k = 0; k < Kinds; ++k)
	{
		if (Is.NumOf[k] == 0)
		{
			Is.InViewSince[k] = -1.0;
			continue;
		}
		const FVector Middle = FVector(Round[k].GetCenter()) + Is.Origin, Half = FVector(Round[k].GetExtent()) + FVector(Beyond);
		const bool bInView = Views.ContainsByPredicate([&Middle, &Half](const FConvexVolume& Each) { return Each.IntersectBox(Middle, Half); });
		if (!bInView)
		{
			Is.InViewSince[k] = -1.0;
		}
		else if (Is.InViewSince[k] < 0.0 || Is.InViewSince[k] > Now)
		{
			Is.InViewSince[k] = Now;
		}
		const USomaFluidSurfaceComponent* Its = Drawn.IsValidIndex(k) ? Drawn[k].Get() : nullptr;
		const uint32 Since = Its ? uint32(GFrameCounter) - Its->LastDrawnIn() : MAX_uint32;
		const bool bNow = bInView ? Now - Is.InViewSince[k] < 0.25 || Since <= 15u || (Is.Ticks + uint32(k)) % 4 == 0 : Since <= 3u || (Is.Ticks + uint32(k)) % 16 == 0;
		Is.WantsSkin[k] = bNow ? 1 : 0;
	}
}

void USomaFluidComponent::AskChipSkins()
{
	FSomaFluidState& Is = Has();
	FSomaFluidSolver& Sim = Is.Solver;
	const int32 Kinds = Materials.Num(), Look = CVarSomaFluidBeads.GetValueOnGameThread();
	Sim.bShapesOnChip = Sim.bOnChip && Look == 0;
	Is.bChipSkins = Sim.bShapesOnChip && bDraws && CVarSomaFluidGpuSkin.GetValueOnGameThread() != 0 && CVarSomaFluidParts.GetValueOnGameThread() == 0;
	Sim.bShapesBack = Sim.bShapesOnChip && !Is.bChipSkins;
	// A skin that has come near to all it has room for gets more before it runs short: one that is short is drawn with
	// holes in it, and where the game does not wait for the chip that is only known when it has been drawn.
	for (int32 n = 0; n < Sim.ChipSkins.Num() && n < Sim.ChipSkinsSaid.Num(); ++n)
	{
		const FSomaFluidGpuSkinSaid& Said = Sim.ChipSkinsSaid[n];
		const int32 Which = Sim.ChipSkins[n].Which;
		if (!Is.ChipSkin.IsValidIndex(Which) || !Is.ChipSkin[Which].IsValid() || Is.ChipSkin[Which] != Sim.ChipSkins[n].To)
		{
			continue;
		}
		const FSomaFluidGpuSkin& Had = *Is.ChipSkin[Which];
		const auto Near = [](uint32 Needs, uint32 Has) { return uint64(Needs) * 10 > uint64(Has) * 7; };
		if (!Said.bShort && !Near(Said.Blocks, Had.MostBlocks) && !Near(Said.Pairs, Had.MostPairs) && !Near(Said.Corners, Had.MostCorners) && !Near(Said.Squares, Had.MostSquares))
		{
			continue;
		}
		// (what was cut off early says too little of what comes after it: that gets half as much again as it had at the least)
		const bool bBlocks = Said.Blocks > Had.MostBlocks, bPairs = bBlocks || Said.Pairs > Had.MostPairs;
		const auto Room = [&Near](uint32 Needs, uint32 Has, bool bMore) { return FMath::Max(Near(Needs, Has) ? Needs + Needs : Has, bMore ? Has + Has / 2 : Has); };
		Is.ChipSkin[Which] = MakeShared<FSomaFluidGpuSkin, ESPMode::ThreadSafe>(Room(Said.Blocks, Had.MostBlocks, false), Room(Said.Pairs, Had.MostPairs, bBlocks),
			Room(Said.Corners, Had.MostCorners, bPairs), Room(Said.Squares, Had.MostSquares, bPairs), Had.bOfEvery, Had.bVeined, Had.bCut);
		++Is.ChipMended;
		Is.ChipShort += Said.bShort ? 1 : 0;
	}
	Sim.ChipSkins.Reset();
	Sim.ChipSkinsSaid.Reset();
	Is.ChipAsked.Init(0, Kinds);
	Is.ChipSkin.SetNum(Kinds);
	if (bDraws)
	{
		SomaFluidWhoSees(GetWorld(), Is, Skins, Kinds, bDrawnAsOne && Kinds > 0 && DressAsOne() != nullptr, GetWorld()->GetDeltaSeconds());
	}
	if (!Is.bChipSkins)
	{
		return;
	}
	Sim.ChipCell = SomaFluidCellOf(SkinCell, Sim.Spacing);
	Sim.bChipEvenLayers = CVarSomaFluidEven.GetValueOnGameThread() != 0;
	Sim.bChipCold = Is.Cold.NumCold > 0;
	if (const APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		// (a quarter of all the blocks there can be ahead of where the player looks from: what is before them counts for more than what is behind)
		FVector From;
		FRotator Way;
		Player->GetPlayerViewPoint(From, Way);
		Sim.ChipSeen = FVector3f(From + FVector(Way.Vector().X, Way.Vector().Y, 0.0) * (512.0 * 8.0 * Sim.ChipCell) - Is.Origin);
	}
	// (drawn as one body: the first one's skin is over all of them)
	const bool bOne = bDrawnAsOne && Kinds > 0 && DressAsOne() != nullptr;
	Sim.ChipLooks = bOne ? Is.LookShares : TArray<float>();
	const TArray<int32>& Of = Is.NumOf;
	for (int32 k = 0; k < Kinds; ++k)
	{
		if (Of[k] == 0)
		{
			continue;
		}
		// (a first guess, by how it comes out for a coat of a few layers: what turns out too small is made anew, larger.
		// And again when there is much more of it at once.)
		const uint32 Blocks = 2048u + uint32(Of[k]) / 8u, Pairs = 16384u + uint32(Of[k]) * 6u;
		const bool bVeined = IsVeined(bOne ? INDEX_NONE : k), bCut = IsCutOut(bOne ? INDEX_NONE : k);
		if (!Is.ChipSkin[k].IsValid() || Is.ChipSkin[k]->MostBlocks < Blocks / 2 || Is.ChipSkin[k]->MostPairs < Pairs / 2 || Is.ChipSkin[k]->bOfEvery != bOne || Is.ChipSkin[k]->bVeined != bVeined || Is.ChipSkin[k]->bCut != bCut)
		{
			Is.ChipSkin[k] = MakeShared<FSomaFluidGpuSkin, ESPMode::ThreadSafe>(Blocks, Pairs, Blocks * 96u, Blocks * 96u, bOne, bVeined, bCut);
		}
		if (Is.SkinComes.IsValidIndex(k) && Is.SkinComes[k].Blocks > 0 && Is.SkinTakes.IsValidIndex(k))
		{
			// (what lay still has come back to it: it takes what its skins took besides, and at once)
			const FSomaFluidGpuSkinSaid &Comes = Is.SkinComes[k], &Takes = Is.SkinTakes[k];
			const FSomaFluidGpuSkin& Has = *Is.ChipSkin[k];
			const auto Room = [](uint32 Needs, uint32 Had) { return Needs + Needs / 5 > Had ? Needs + Needs / 2 : Had; };
			const uint32 Most[4] = { Room(Comes.Blocks + Takes.Blocks, Has.MostBlocks), Room(Comes.Pairs + Takes.Pairs, Has.MostPairs), Room(Comes.Corners + Takes.Corners, Has.MostCorners), Room(Comes.Squares + Takes.Squares, Has.MostSquares) };
			if (Most[0] > Has.MostBlocks || Most[1] > Has.MostPairs || Most[2] > Has.MostCorners || Most[3] > Has.MostSquares)
			{
				Is.ChipSkin[k] = MakeShared<FSomaFluidGpuSkin, ESPMode::ThreadSafe>(Most[0], Most[1], Most[2], Most[3], bOne, bVeined, bCut);
			}
		}
		if (!Is.WantsSkin[k] && Is.ChipSkin[k]->bWritten)
		{
			++Is.SkinsLeft;
			continue;
		}
		Is.WantsSkin[k] = 1;
		++Is.SkinsMade;
		Is.ChipAsked[k] = 1;
		FSomaFluidGpuFrame::FSkin& Asked = Sim.ChipSkins.AddDefaulted_GetRef();
		Asked.Which = k;
		Asked.To = Is.ChipSkin[k];
	}
	Is.SkinComes.Reset();
}

void USomaFluidComponent::MendChipSkins()
{
	FSomaFluidState& Is = Has();
	FSomaFluidSolver& Sim = Is.Solver;
	if (!Sim.bWasOnChip)
	{
		Is.bChipSkins = false;
		return;
	}
	for (int32 Tries = 0; Is.bChipSkins && Tries < 6; ++Tries)
	{
		bool bAgain = false;
		for (int32 n = 0; n < Sim.ChipSkins.Num() && n < Sim.ChipSkinsSaid.Num(); ++n)
		{
			const FSomaFluidGpuSkinSaid& Said = Sim.ChipSkinsSaid[n];
			if (!Said.bShort)
			{
				continue;
			}
			// (as much as it said it needed and half as much again. What was cut off early says too little of what comes
			// after it, so each is at least half as large again as it was where the one before it was short.)
			const FSomaFluidGpuSkin& Had = *Sim.ChipSkins[n].To;
			const auto Room = [](uint32 Needs, uint32 Has, bool bMore) { return FMath::Max(Needs > Has ? Needs + Needs / 2 : Has, bMore ? Has + Has / 2 : Has); };
			const bool bBlocks = Said.Blocks > Had.MostBlocks, bPairs = bBlocks || Said.Pairs > Had.MostPairs;
			const bool bNone = !bPairs && Said.Corners <= Had.MostCorners && Said.Squares <= Had.MostSquares;
			const uint32 Blocks = Room(Said.Blocks, Had.MostBlocks, bNone);
			Sim.ChipSkins[n].To = Is.ChipSkin[Sim.ChipSkins[n].Which] = MakeShared<FSomaFluidGpuSkin, ESPMode::ThreadSafe>(Blocks, Room(Said.Pairs, Had.MostPairs, bPairs),
				Room(Said.Corners, Had.MostCorners, bPairs), Room(Said.Squares, Had.MostSquares, bPairs), Had.bOfEvery, Had.bVeined, Had.bCut);
			bAgain = true;
		}
		if (!bAgain)
		{
			return;
		}
		Sim.ShapesOnChipAgain();
		++Is.ChipMended;
	}
}

void USomaFluidComponent::HandSkin(int32 Kind, const TSharedPtr<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe>& Mesh, const FBox& Box, const FVector& OriginWas)
{
	USomaFluidSurfaceComponent* Drawn = State.IsValid() && Skins.IsValidIndex(Kind) && State->Skinned0.IsValidIndex(Kind) ? DrawnBy(Kind) : nullptr;
	if (!Drawn)
	{
		return;
	}
	const bool bAny = Mesh.IsValid() && Mesh->Vertices.Num() > 0;
	Drawn->SetWorldLocation(OriginWas);
	Drawn->SetSurface(Mesh, bAny ? Box : FBox(ForceInit));
	State->Skinned0[Kind] = bAny ? 1 : 0;
}

/** How much there was of the skins that the graphics chip made, as far as it has said so. */
static void SomaFluidSkinsSaid(FSomaFluidState& Is)
{
	if (Is.Solver.ChipSkinsSaid.Num() > 0)
	{
		Is.SkinTriangles = 0;
		Is.SkinBlocks = 0;
		Is.SkinTakes.SetNum(Is.ChipSkin.Num());
		for (int32 n = 0; n < Is.Solver.ChipSkinsSaid.Num(); ++n)
		{
			const FSomaFluidGpuSkinSaid& Said = Is.Solver.ChipSkinsSaid[n];
			Is.SkinTriangles += 2 * int32(Said.Squares);
			Is.SkinBlocks += int32(Said.Blocks);
			if (Is.Solver.ChipSkins.IsValidIndex(n) && Is.SkinTakes.IsValidIndex(Is.Solver.ChipSkins[n].Which))
			{
				Is.SkinTakes[Is.Solver.ChipSkins[n].Which] = Said;
			}
		}
	}
}

void USomaFluidComponent::Draw()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidDraws);
	// With soma.FluidBeads, each particle as a blob: a ball flattened where it lies at the liquid's surface or thin on
	// something, drawn out where it is in a string (the engine's ball is a metre across). The blobs there are more of
	// than particles are kept out of sight, far under the liquid and next to nothing across.
	// (Steps that are on the graphics chip are not waited for: what is read here is the liquid as it was sent.)
	if (!State.IsValid())
	{
		return;
	}
	FSomaFluidState& Is = *State;
	const FSomaFluidSolver& Sim = Is.Solver;
	const int32 Kinds = Materials.Num();
	Is.BlobAt.SetNum(Kinds);
	Is.Shown.SetNumZeroed(Kinds);
	for (TArray<FTransform>& Each : Is.BlobAt)
	{
		Each.Reset();
	}
	const int32 Look = CVarSomaFluidBeads.GetValueOnGameThread();
	// (drawn as one body: the first liquid's skin is over all of them, and the others have none)
	UMaterialInterface* One = bDrawnAsOne && Kinds > 0 ? DressAsOne() : nullptr;
	if (Kinds > 0 && (One != nullptr) != Is.bWasAsOne)
	{
		Is.bWasAsOne = One != nullptr;
		if (USomaFluidSurfaceComponent* First = DrawnBy(0))
		{
			First->SetMaterial(0, One ? One : Materials[0].Get());
		}
	}
	// One smooth skin over each liquid: made on the graphics chip, or worked out here and handed whole to what draws it.
	Is.Skin.SetNum(Kinds);
	Is.Skinned0.SetNumZeroed(Kinds);
	const bool bShows = bDraws && SomaFluidShows(), bSkin = bShows && Look != 1 && Sim.Num() > 0;
	if (bSkin && Is.bChipSkins && Is.ChipAsked.Num() == Kinds)
	{
		// They are made, or will be before anything is drawn: what draws them is told where they are, and how far they can
		// reach round the particles.
		// (Where the steps are still on the chip: round where each was when it was sent and where it will be if it goes on
		// as it was going, with room for how far the frame's steps can turn it from that.)
		TArray<FBox3f, TInlineAllocator<16>> Round;
		Round.Init(FBox3f(ForceInit), Kinds);
		const float Goes = Sim.HasOnChip() ? Sim.LastWent : 0.f;
		TArray<FBox3f> InRuns;
		InRuns.Init(FBox3f(ForceInit), Kinds * SomaFluidRuns(Sim.Num()));
		SomaFluidInRuns(TEXT("SomaFluidDrawnIn"), Sim.Num(), [&Sim, &InRuns, Kinds, Goes, bOne = One != nullptr](int32 Which, int32 First, int32 End)
		{
			for (int32 i = First; i < End; ++i)
			{
				if (Sim.Kind[i] < Kinds)
				{
					FBox3f& Its = InRuns[Which * Kinds + (bOne ? 0 : Sim.Kind[i])];
					Its += Sim.At[i];
					Its += Sim.At[i] + Sim.Going[i] * Goes;
				}
			}
		});
		for (int32 n = 0; n < InRuns.Num(); ++n)
		{
			Round[n % Kinds] += InRuns[n];
		}
		const double Beyond = 5.0 * Sim.Spacing + 4.0 * Sim.ChipCell + 200.0 * Goes;
		for (int32 k = 0; k < Kinds; ++k)
		{
			// (one that has not been asked for because nobody sees it: the one it has, and where it would be)
			const bool bHas = Is.ChipAsked[k] || (Is.NumOf[k] > 0 && !Is.WantsSkin[k]);
			if (bHas || Is.Skinned0[k])
			{
				HandChipSkin(k, bHas ? Is.ChipSkin[k] : nullptr, FBox(FVector(Round[k].Min), FVector(Round[k].Max)).ExpandBy(Beyond), Is.Origin);
			}
		}
		SomaFluidSkinsSaid(Is);
	}
	else
	{
		Is.SkinTriangles = 0;
		Is.SkinBlocks = 0;
		TArray<uint16> Chills;
		if (bSkin && Is.Cold.NumCold > 0)
		{
			Chills.SetNumUninitialized(Sim.Num());
			SomaFluidInRuns(TEXT("SomaFluidChills"), Sim.Num(), [&Chills, &Sim](int32 Which, int32 First, int32 End)
			{
				for (int32 i = First; i < End; ++i)
				{
					Chills[i] = uint16(Sim.ColdnessOf(i)) + (Sim.IsSet(i) ? FSomaFluidSurface::SetInCold : uint16(0));
				}
			});
		}
		for (int32 k = 0; k < Kinds; ++k)
		{
			if ((!bSkin || (One && k > 0)) && !Is.Skinned0[k])
			{
				continue;
			}
			FSomaFluidSurface& Surface = Is.Skin[k];
			const bool bHasOne = bSkin && (!One || k == 0);
			if (bHasOne && Is.Skinned0[k] && Is.WantsSkin.IsValidIndex(k) && !Is.WantsSkin[k] && Is.NumOf[k] > 0)
			{
				++Is.SkinsLeft;
				continue;
			}
			Is.SkinsMade += bHasOne ? 1 : 0;
			if (bHasOne)
			{
				Surface.CellSize = SomaFluidCellOf(SkinCell, Sim.Spacing);
				Surface.Parts = CVarSomaFluidParts.GetValueOnGameThread();
				Surface.bEvenLayers = CVarSomaFluidEven.GetValueOnGameThread() != 0;
				if (One)
				{
					Surface.KindLooks = Is.LookShares;
				}
				Surface.Build(Sim.Shaped, Sim.Layered, Sim.Kind, One ? FSomaFluidSurface::AnyKind : uint8(k), IsVeined(One ? INDEX_NONE : k) ? TConstArrayView<uint16>(Sim.Veins) : TConstArrayView<uint16>(), Chills,
					IsCutOut(One ? INDEX_NONE : k) ? FSomaFluidCutOut{ Sim.CutFrom, Sim.At, Sim.Spacing } : FSomaFluidCutOut());
			}
			const int32 Has = bHasOne ? Surface.Corners.Num() : 0;
			if (Has == 0 && !Is.Skinned0[k])
			{
				continue;
			}
			TSharedPtr<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> Mesh = MakeShared<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe>();
			if (Has > 0)
			{
				SomaFluidSkinMesh(Surface, *Mesh);
				Is.SkinTriangles += Surface.Indices.Num() / 3;
				Is.SkinBlocks += Surface.BlocksUsed;
			}
			HandSkin(k, Mesh, Has > 0 ? FBox(FVector(Surface.Around.Min), FVector(Surface.Around.Max)) : FBox(ForceInit), Is.Origin);
		}
	}
	if (bShows && Look != 0)
	{
		const float Base = 0.78f * Sim.Spacing;
		for (int32 i = 0; i < Sim.Num(); ++i)
		{
			if (Is.BlobAt.IsValidIndex(Sim.Kind[i]) && !Sim.InPipe(i))
			{
				const FVector3f& Spread = Sim.DrawSpread[i];
				const FVector3f Radii = Spread.IsZero() ? FVector3f(0.55f * Sim.Spacing)
					: FVector3f(Base * FMath::Clamp(Spread.X, 0.3f, 1.3f), Base * FMath::Clamp(Spread.Y, 0.3f, 1.3f), Base * FMath::Clamp(Spread.Z, 0.3f, 1.3f));
				Is.BlobAt[Sim.Kind[i]].Add(FTransform(FQuat(Sim.DrawTurn[i]), FVector(Sim.DrawAt[i]) + Is.Origin, FVector(Radii) / 50.0));
			}
		}
	}
	const FTransform Away(FQuat::Identity, Is.Origin - FVector(0.0, 0.0, 30000.0), FVector(0.0001));
	for (int32 k = 0; k < Kinds; ++k)
	{
		TArray<FTransform>& At = Is.BlobAt[k];
		if (At.Num() == 0 && Is.Shown[k] == 0)
		{
			continue;
		}
		UInstancedStaticMeshComponent* Drawn = Blobs[k];
		if (!Drawn)
		{
			AActor* Holds = GetOwner();
			UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
			if (!Holds || !Ball)
			{
				continue;
			}
			Drawn = NewObject<UInstancedStaticMeshComponent>(Holds);
			Drawn->SetStaticMesh(Ball);
			Drawn->SetMobility(EComponentMobility::Movable);
			Drawn->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Drawn->SetCastShadow(false);
			Drawn->SetUsingAbsoluteLocation(true);
			Drawn->SetUsingAbsoluteRotation(true);
			Drawn->SetUsingAbsoluteScale(true);
			// (drawn after a film on wet skin, which it lies on)
			Drawn->SetTranslucentSortPriority(1);
			Drawn->RegisterComponent();
			if (Materials[k])
			{
				Drawn->SetMaterial(0, Materials[k]);
			}
			Blobs[k] = Drawn;
		}
		const int32 Need = At.Num(), Have = Drawn->GetInstanceCount();
		if (Need > Have)
		{
			TArray<FTransform> More;
			More.Init(Away, ((Need - Have + 511) / 512) * 512);
			Drawn->AddInstances(More, false, true);
		}
		while (At.Num() < Drawn->GetInstanceCount())
		{
			At.Add(Away);
		}
		Drawn->BatchUpdateInstancesTransforms(0, At, true, true, true);
		Is.Shown[k] = Need;
	}
}

void USomaFluidComponent::TendRested()
{
	FSomaFluidState& Is = *State;
	for (FSomaFluidState::FRested& Each : Is.RestedOf)
	{
		Each.bThere = false;
	}
	const bool bDrawn = bDraws, bTraced = CVarSomaFluidTrace.GetValueOnGameThread() > 0;
	Is.Away.ForEachStill([this, &Is, bDrawn, bTraced](int32 Number, FSomaFluidSolver& Keeps)
	{
		FSomaFluidState::FRested* Its = Is.RestedOf.FindByPredicate([Number](const FSomaFluidState::FRested& Each) { return Each.Number == Number; });
		if (!Its || !bDrawn)
		{
			return;
		}
		Its->bThere = true;
		// (Asked for three ticks ago, the chip has done it by now, as a rule, and it is not waited for.)
		if (Its->AskedIn == 0 || Is.Ticks - Its->AskedIn < 3)
		{
			return;
		}
		Its->AskedIn = 0;
		const bool bSaid = Keeps.TakesFromChip() && Keeps.ChipSkinsSaid.Num() == Its->Skins.Num();
		bool bShort = false, bLoose = false;
		for (int32 n = 0; bSaid && n < Its->Skins.Num(); ++n)
		{
			const FSomaFluidGpuSkinSaid& Said = Keeps.ChipSkinsSaid[n];
			const FSomaFluidGpuSkin& Had = *Its->Skins[n].Is;
			Its->Skins[n].Takes = Said;
			bShort |= Said.bShort;
			bLoose |= uint64(Had.MostCorners) * 2 > uint64(Said.Corners) * 3 || uint64(Had.MostPairs) * 2 > uint64(Said.Pairs) * 3;
			if (bTraced)
			{
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidr t=%.3f  the skin of liquid %d in still piece %d: %u blocks (room for %u), %u parts (%u), %u corners (%u), %u squares (%u)%s"), *GetPathName(), GetWorld()->GetTimeSeconds(), Its->Skins[n].Kind, Number,
					Said.Blocks, Had.MostBlocks, Said.Pairs, Had.MostPairs, Said.Corners, Had.MostCorners, Said.Squares, Had.MostSquares, Said.bShort ? TEXT(", and SHORT of room") : TEXT(""));
			}
		}
		if (bSaid && (bShort || (bLoose && !Its->bFits)))
		{
			for (FSomaFluidState::FRested::FSkin& Skin : Its->Skins)
			{
				// (the same places take the same room, but for what the order they are summed in may turn; what was cut short says too little of what comes after that)
				const FSomaFluidGpuSkin& Had = *Skin.Is;
				const auto Room = [&Skin](uint32 Takes, uint32 Has) { return Skin.Takes.bShort ? FMath::Max(Takes, Has) + FMath::Max(Takes, Has) / 2 : Takes + Takes / 32 + 64; };
				Skin.Is = MakeShared<FSomaFluidGpuSkin, ESPMode::ThreadSafe>(Room(Skin.Takes.Blocks, Had.MostBlocks), Room(Skin.Takes.Pairs, Had.MostPairs), Room(Skin.Takes.Corners, Had.MostCorners), Room(Skin.Takes.Squares, Had.MostSquares), Had.bOfEvery, Had.bVeined, Had.bCut);
				Skin.bFresh = true;
			}
			Its->bFits = !bShort;
			Its->bMakes = true;
		}
	});
	// Those that are awake again, or gone: what draws them is free for others, and the liquid they are in again needs room for what they took.
	for (int32 n = Is.RestedOf.Num() - 1; n >= 0; --n)
	{
		if (Is.RestedOf[n].bThere)
		{
			continue;
		}
		if (bTraced)
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidr t=%.3f  still piece %d is awake, or gone"), *GetPathName(), GetWorld()->GetTimeSeconds(), Is.RestedOf[n].Number);
		}
		for (const FSomaFluidState::FRested::FSkin& Skin : Is.RestedOf[n].Skins)
		{
			if (Skin.Is.IsValid())
			{
				if (Is.SkinComes.Num() <= Skin.Kind)
				{
					Is.SkinComes.SetNum(Skin.Kind + 1);
				}
				const bool bSaid = Skin.Takes.Blocks > 0 && !Skin.Takes.bShort;
				FSomaFluidGpuSkinSaid& Comes = Is.SkinComes[Skin.Kind];
				Comes.Blocks += bSaid ? Skin.Takes.Blocks : Skin.Is->MostBlocks;
				Comes.Pairs += bSaid ? Skin.Takes.Pairs : Skin.Is->MostPairs;
				Comes.Corners += bSaid ? Skin.Takes.Corners : Skin.Is->MostCorners;
				Comes.Squares += bSaid ? Skin.Takes.Squares : Skin.Is->MostSquares;
			}
			if (USomaFluidSurfaceComponent* By = Rested.IsValidIndex(Skin.By) ? Rested[Skin.By].Get() : nullptr)
			{
				By->SetSurface(MakeShared<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe>(), FBox(ForceInit));
			}
		}
		Is.RestedOf.RemoveAtSwap(n);
	}
}

void USomaFluidComponent::DrawRested()
{
	FSomaFluidState& Is = *State;
	if (Is.Away.NumPieces() == 0 || !bDraws)
	{
		return;
	}
	// (where nobody ever sees it, it gets no skin; how it lies is found anew here all the same, for its first step once it is awake again goes by that)
	const bool bShows = SomaFluidShows();
	const int32 Kinds = Materials.Num();
	UMaterialInterface* One = bDrawnAsOne && Kinds > 0 ? DressAsOne() : nullptr;
	Is.Away.ForEachStill([&](int32 Number, FSomaFluidSolver& Keeps)
	{
		FSomaFluidState::FRested* Its = Is.RestedOf.FindByPredicate([Number](const FSomaFluidState::FRested& Each) { return Each.Number == Number; });
		if (!Its)
		{
			Its = &Is.RestedOf.AddDefaulted_GetRef();
			Its->Number = Number;
			if (CVarSomaFluidTrace.GetValueOnGameThread() > 0)
			{
				const FBox3f Lies = Keeps.Bounds();
				const FVector From = FVector(Lies.Min) + Is.Origin, To = FVector(Lies.Max) + Is.Origin;
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidr t=%.3f  still piece %d is drawn as it lies: %d particles, from %.0f %.0f %.0f to %.0f %.0f %.0f"), *GetPathName(), GetWorld()->GetTimeSeconds(), Number, Keeps.Num(), From.X, From.Y, From.Z, To.X, To.Y, To.Z);
			}
		}
		// (it is to look otherwise by now: how much of each look there is in a liquid is made into its skin)
		if (One && Its->LooksMade != Is.LooksMade)
		{
			constexpr int32 Most = FSomaFluidSurface::MostLooks;
			Its->LooksMade = Is.LooksMade;
			Its->bMakes |= Keeps.Kind.ContainsByPredicate([&](uint8 k)
			{
				const int32 Last = (k + 1) * Most - 1;
				return !Its->Shares.IsValidIndex(Last) || !Is.LookShares.IsValidIndex(Last) || FMemory::Memcmp(&Its->Shares[k * Most], &Is.LookShares[k * Most], Most * sizeof(float)) != 0;
			});
		}
		Its->bMakes |= Its->bShown != bShows || Its->bAsOne != (One != nullptr) || Its->Skins.ContainsByPredicate([this, One](const FSomaFluidState::FRested::FSkin& Each) { return Each.Is.IsValid() && (Each.Is->bVeined != IsVeined(One ? INDEX_NONE : Each.Kind) || Each.Is->bCut != IsCutOut(One ? INDEX_NONE : Each.Kind)); });
		if (Its->bMakes)
		{
			Its->bMakes = false;
			Its->bAsOne = One != nullptr;
			Its->bShown = bShows;
			Its->Shares = One ? Is.LookShares : TArray<float>();
			// Which liquids there are in it, and where each lies.
			TArray<FBox3f, TInlineAllocator<16>> Round;
			Round.Init(FBox3f(ForceInit), Kinds);
			for (int32 i = 0; i < Keeps.Num(); ++i)
			{
				if (Keeps.Kind[i] < Kinds)
				{
					Round[One ? 0 : Keeps.Kind[i]] += Keeps.At[i];
				}
			}
			decltype(Its->Skins) Had = MoveTemp(Its->Skins);
			Its->Skins.Reset();
			Keeps.AsIn(Is.Solver);
			Keeps.ChipLooks = Its->Shares;
			Keeps.ChipSkins.Reset();
			for (int32 k = 0; k < Kinds; ++k)
			{
				if (!Round[k].IsValid || !bShows)
				{
					continue;
				}
				FSomaFluidState::FRested::FSkin* Was = Had.FindByPredicate([k](const FSomaFluidState::FRested::FSkin& Each) { return Each.Kind == k; });
				FSomaFluidState::FRested::FSkin& Skin = Its->Skins.Add_GetRef(Was ? *Was : FSomaFluidState::FRested::FSkin());
				Skin.Kind = k;
				if (!Is.bChipSkins)
				{
					continue;
				}
				const bool bVeined = IsVeined(One ? INDEX_NONE : k), bCut = IsCutOut(One ? INDEX_NONE : k);
				if (!Skin.Is.IsValid() || Skin.Is->bOfEvery != Its->bAsOne || Skin.Is->bVeined != bVeined || Skin.Is->bCut != bCut || !Skin.bFresh)
				{
					// (as much as the whole liquid took a frame ago; or as much as its own took, which was more; or what there is on the average)
					const uint32 Num = uint32(Keeps.Num());
					FSomaFluidGpuSkinSaid Takes = Skin.Is.IsValid() && Skin.Is->bOfEvery == Its->bAsOne ? Skin.Takes : Is.SkinTakes.IsValidIndex(k) ? Is.SkinTakes[k] : FSomaFluidGpuSkinSaid();
					if (Takes.Blocks == 0 || Takes.bShort)
					{
						Takes.Blocks = 2048u + Num / 8u;
						Takes.Pairs = 16384u + Num * 6u;
						Takes.Corners = Takes.Squares = Takes.Blocks * 96u;
					}
					Skin.Is = MakeShared<FSomaFluidGpuSkin, ESPMode::ThreadSafe>(Takes.Blocks + 64u, Takes.Pairs + 64u, Takes.Corners + 64u, Takes.Squares + 64u, Its->bAsOne, bVeined, bCut);
				}
				Skin.bFresh = false;
				FSomaFluidGpuFrame::FSkin& Asked = Keeps.ChipSkins.AddDefaulted_GetRef();
				Asked.Which = k;
				Asked.To = Skin.Is;
			}
			const bool bOnChip = Is.bChipSkins && Keeps.ShapesAtRest(true);
			if (!bOnChip)
			{
				Keeps.ShapesAtRest(false, bShows);
			}
			Its->AskedIn = bOnChip ? Is.Ticks : 0;
			Is.SkinsMade += bShows ? 1 : 0;
			const double Beyond = 5.0 * Keeps.Spacing + 4.0 * Keeps.ChipCell;
			for (FSomaFluidState::FRested::FSkin& Skin : Its->Skins)
			{
				if (!Rested.IsValidIndex(Skin.By))
				{
					// (one that draws nothing now)
					const auto Draws = [&Is](int32 Nth) { return Is.RestedOf.ContainsByPredicate([Nth](const FSomaFluidState::FRested& Each) { return Each.Skins.ContainsByPredicate([Nth](const FSomaFluidState::FRested::FSkin& Skin) { return Skin.By == Nth; }); }); };
					int32 Free = 0;
					while (Free < Rested.Num() && Draws(Free))
					{
						++Free;
					}
					Skin.By = Free < Rested.Num() ? Free : Rested.Add(nullptr);
				}
				USomaFluidSurfaceComponent* By = Rested[Skin.By];
				if (!By)
				{
					By = Rested[Skin.By] = MakesSurface();
					if (!By)
					{
						continue;
					}
					By->SetMaterial(0, One ? One : Materials[Skin.Kind].Get());
					By->RegisterComponent();
				}
				By->SetLooksSolid(!One && Liquids.IsValidIndex(Skin.Kind) && Liquids[Skin.Kind].bLooksSolid);
				By->SetWorldLocation(Is.Origin);
				if (bOnChip)
				{
					By->SetChipSkin(Skin.Is, FBox(FVector(Round[Skin.Kind].Min), FVector(Round[Skin.Kind].Max)).ExpandBy(Beyond));
					continue;
				}
				Skin.Is.Reset();
				FSomaFluidSurface Surface;
				Surface.CellSize = FMath::Clamp(CVarSomaFluidCell.GetValueOnGameThread(), 0.25f, 2.f) * FMath::Max(Keeps.Spacing, 0.02f);
				Surface.bEvenLayers = CVarSomaFluidEven.GetValueOnGameThread() != 0;
				Surface.KindLooks = Its->Shares;
				Surface.Build(Keeps.Shaped, Keeps.Layered, Keeps.Kind, One ? FSomaFluidSurface::AnyKind : uint8(Skin.Kind), IsVeined(One ? INDEX_NONE : Skin.Kind) ? TConstArrayView<uint16>(Keeps.Veins) : TConstArrayView<uint16>(), {},
					IsCutOut(One ? INDEX_NONE : Skin.Kind) ? FSomaFluidCutOut{ Keeps.CutFrom, Keeps.At, Keeps.Spacing } : FSomaFluidCutOut());
				const TSharedPtr<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe> Mesh = MakeShared<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe>();
				if (Surface.Corners.Num() > 0)
				{
					SomaFluidSkinMesh(Surface, *Mesh);
				}
				By->SetSurface(Mesh, Surface.Corners.Num() > 0 ? FBox(FVector(Surface.Around.Min), FVector(Surface.Around.Max)) : FBox(ForceInit));
			}
			// (a liquid that is not in it any more)
			for (const FSomaFluidState::FRested::FSkin& Was : Had)
			{
				USomaFluidSurfaceComponent* By = Rested.IsValidIndex(Was.By) && !Its->Skins.ContainsByPredicate([&Was](const FSomaFluidState::FRested::FSkin& Each) { return Each.By == Was.By; }) ? Rested[Was.By].Get() : nullptr;
				if (By)
				{
					By->SetSurface(MakeShared<FSomaFluidSurfaceMesh, ESPMode::ThreadSafe>(), FBox(ForceInit));
				}
			}
		}
		for (const FSomaFluidState::FRested::FSkin& Skin : Its->Skins)
		{
			USomaFluidSurfaceComponent* By = Rested.IsValidIndex(Skin.By) ? Rested[Skin.By].Get() : nullptr;
			UMaterialInterface* Wears = One ? One : Materials[Skin.Kind].Get();
			if (By && Wears && By->GetMaterial(0) != Wears)
			{
				By->SetMaterial(0, Wears);
			}
		}
	});
}

bool USomaFluidComponent::MayRestUnseen() const
{
	// (what is traced by rays may show what no player has before them, in a mirror or a wet floor)
	static const IConsoleVariable* ByRays = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing"));
	const int32 Asked = CVarSomaFluidAway.GetValueOnGameThread();
	return Asked != 0 && bRestsUnseen && (Asked > 1 || !(IsRayTracingEnabled() && ByRays && ByRays->GetInt() != 0));
}

bool USomaFluidComponent::MayRestSeen() const
{
	// (its particles drawn as balls, for looking at them, are drawn from those that are worked out)
	return CVarSomaFluidAway.GetValueOnGameThread() != 0 && CVarSomaFluidStill.GetValueOnGameThread() != 0 && bRestsSeen && CVarSomaFluidBeads.GetValueOnGameThread() == 0;
}

void USomaFluidComponent::LooksWhoSees(FSomaFluidAbout& Out) const
{
	const UWorld* World = GetWorld();
	Out.bNobodySees = CVarSomaFluidAway.GetValueOnGameThread() > 1;
	Out.Now = World->GetTimeSeconds();
	Out.Origin = State->Origin;
	SomaFluidViews(World, Out.Views, true);
	Out.MaySee = MaySee();
}

void USomaFluidComponent::LooksAbout(FSomaFluidAbout& Out) const
{
	FSomaFluidState& Is = *State;
	const UWorld* World = GetWorld();
	LooksWhoSees(Out);
	Out.bUnseenGoes = MayRestUnseen();
	Out.bStillGoes = MayRestSeen();
	Out.DriesIn = DriesIn;
	Out.Clock = Is.Clock;
	// (Somebody who flies or slides is there in a few frames: the box round each reaches as far on as it will have gone in a fifth of a second.)
	TMap<TWeakObjectPtr<const UPrimitiveComponent>, FVector> Middles;
	const double Since = Out.Now - Is.NearAt;
	const auto Nears = [&Out, &Is, &Middles, Since](const UPrimitiveComponent* Its)
	{
		const FBox Box = Its->Bounds.GetBox();
		const FVector* Was = Since > 1.e-4 && Since < 0.5 ? Is.NearWas.Find(Its) : nullptr;
		Out.Near.Add(Was ? Box + Box.ShiftBy(((Box.GetCenter() - *Was) * (0.2 / Since)).GetClampedToMaxSize(400.0)) : Box);
		Middles.Add(Its, Box.GetCenter());
	};
	for (const FSomaFluidSkinned& Each : Is.Skinned)
	{
		if (const USkinnedMeshComponent* Mesh = Each.Mesh.Get())
		{
			Nears(Mesh);
		}
	}
	for (const FSomaFluidDrawn& Each : Is.Drawn)
	{
		const UProceduralMeshComponent* Mesh = Each.Mesh.Get();
		if (Mesh && Mesh->IsRegistered() && Mesh->GetVisibleFlag())
		{
			Nears(Mesh);
		}
	}
	Is.NearWas = MoveTemp(Middles);
	Is.NearAt = Out.Now;
	for (const FSomaFluidState::FPull& Pull : Is.Pulls)
	{
		for (const FSomaFluidPull::FRod& Rod : Pull.Is.Rods)
		{
			Out.Near.Add(FBox(FVector(Rod.A), FVector(Rod.A)).ExpandBy(double(Rod.WideA)) + FBox(FVector(Rod.B), FVector(Rod.B)).ExpandBy(double(Rod.WideB)));
		}
	}
	Is.Wanted.RemoveAll([Now = Out.Now](const TPair<FBox, double>& Each) { return Now - Each.Value > 1.0 || Now < Each.Value; });
	for (const TPair<FBox, double>& Each : Is.Wanted)
	{
		Out.Near.Add(Each.Key);
	}
	Out.PutIn = Is.PutIn;
	Out.Stands = [this](const FBox& In, TMap<uint64, FSomaFluidBeside>& Is) { Stands(In, Is); };
	Out.Movable = [this, &Is, World](const FBox& In, TArray<const UPrimitiveComponent*>& Found)
	{
		TArray<FOverlapResult> Hits;
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(SomaFluidMovable), false);
		World->OverlapMultiByObjectType(Hits, In.GetCenter(), FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllDynamicObjects), FCollisionShape::MakeBox(In.GetExtent()), Params);
		for (const FOverlapResult& Hit : Hits)
		{
			const UPrimitiveComponent* Comp = Hit.GetComponent();
			if (Comp && Comp->Mobility == EComponentMobility::Movable && SomaFluidStops(Is, Passes, Comp))
			{
				Found.AddUnique(Comp);
			}
		}
	};
	if (Is.Pools.Num() > 0)
	{
		Out.IsUnder = [&Is](const FVector& At)
		{
			return Is.Pools.ContainsByPredicate([&At](const TWeakObjectPtr<USomaLiquidComponent>& Each) { return Each.IsValid() && Each->IsUnder(At); });
		};
	}
}

void USomaFluidComponent::TickBegins(float DeltaTime)
{
	FSomaFluidState& Is = *State;
	const FSomaFluidSolver& Sim = Is.Solver;
	const double Now = GetWorld()->GetTimeSeconds();
	const float Dt = FMath::Min(DeltaTime, 0.1f);
	++Is.Ticks;
	// What is put away and is to be back in this frame is known before what is solid is looked for: that is looked for round it too (SomaFluidAway.h).
	const bool bMayRest = MayRestUnseen() || MayRestSeen(), bDrainsNew = Is.DrainsThen != Is.DrainsMade + Is.Drains.Num();
	FSomaFluidAbout& About = Is.About;
	About = FSomaFluidAbout();
	if (Is.Away.NumPieces() > 0 || (bMayRest && Sim.Num() > 0 && Is.Away.IsDue(Now)))
	{
		const double From = FPlatformTime::Seconds();
		LooksAbout(About);
		// (what is on the graphics chip is as it was before that; and a sixtieth of a second more, for what is pushed on meanwhile)
		Is.Away.Asks(Sim, About, (Is.bStepAsked ? Is.DtAsked : 0.f) + Dt + 1.f / 60.f, !bMayRest || bDrainsNew);
		if (DriesIn > 0.f && Now - Is.DriedAt >= 0.25)
		{
			// (Nobody sees it dry: it is gone when it would have been. What lies in sight is to be back for that, and draws together as it dries.)
			Is.Dried += Is.Away.TakesOut([Gone = 1.5f * DriesIn](const FSomaFluidSolver& In, int32 i, float For) { return In.Age[i] > 0.f && In.Age[i] + For > Gone; }, Now);
			Is.Away.Wakes([Since = DriesIn](FSomaFluidSolver& Keeps, float For) { return Keeps.Age.ContainsByPredicate([Since, For](float Age) { return Age > 0.f && Age + For > Since; }); }, Now);
			Is.DriedAt = Now;
		}
		Is.Away.TookMs += 1000.0 * (FPlatformTime::Seconds() - From);
	}
	Is.DrainsThen = Is.DrainsMade + Is.Drains.Num();
	Is.PutIn.Reset();
}

void USomaFluidComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UWorld* World = GetWorld();
	if (!World || DeltaTime <= 0.f)
	{
		return;
	}
	// (one that is made for drops that are still to come, a splash's, looks who is there from the start all the same: the first of them aren't to find skins that nobody has read)
	FSomaFluidState& Is = State.IsValid() ? *State : Has();
	// (whoever is told of something before this is done may take the liquid out of the world, and this with it: until then what it goes by is there)
	const TSharedPtr<FSomaFluidState> Lasts = State;
	FSomaFluidSolver& Sim = Is.Solver;
	const double Began = FPlatformTime::Seconds(), Now = World->GetTimeSeconds();
	if (Is.TickedAt > 0.0)
	{
		Is.WholeMs += 1000.0 * (Began - Is.TickedAt);
		++Is.WholeFrames;
	}
	Is.TickedAt = Began;
	// (Another liquid's tick may have begun this one's already, and found what is solid to it along with its own: GathersTogether.)
	const bool bAhead = Is.bGathered;
	if (!bAhead)
	{
		TickBegins(DeltaTime);
	}
	Is.bGathered = false;
	// (once all else in here is done: whoever is told may do anything to the liquid)
	ON_SCOPE_EXIT
	{
		HasTicked();
		TellsOfPushes();
		TellsOfOrbs();
		TellsOfCold();
	};
	const auto HasGone = [&]() { return State != Lasts || !IsRegistered(); };
	const float Dt = FMath::Min(DeltaTime, 0.1f);
	// The parts of a tick, each timed. (What the bodies took to work out their skin, as they do once a frame whoever asks, is not counted.)
	double GatherMs = 0.0, DrawMs = 0.0;
	const auto Gathers = [&]()
	{
		const double From = FPlatformTime::Seconds(), SkinBefore = Is.SkinMs;
		Gather(DeltaTime);
		Is.SkinMsFrame = Is.SkinMs - SkinBefore;
		GatherMs += 1000.0 * (FPlatformTime::Seconds() - From) - Is.SkinMsFrame;
	};
	const auto Tells = [&]()
	{
		// What the last steps left: marked on what it lies on, and told to whom it matters.
		const double From = FPlatformTime::Seconds();
		Mark();
		const double Marks1 = FPlatformTime::Seconds();
		TellGrip();
		const double Marks2 = FPlatformTime::Seconds();
		Stick(Now);
		const double Marks3 = FPlatformTime::Seconds();
		TellEyes(Now, Dt);
		const double Marks4 = FPlatformTime::Seconds();
		Is.MarkMs[0] += 1000.0 * (Marks1 - From);
		Is.MarkMs[1] += 1000.0 * (Marks2 - Marks1);
		Is.MarkMs[2] += 1000.0 * (Marks3 - Marks2);
		Is.MarkMs[3] += 1000.0 * (Marks4 - Marks3);
		Is.StepMs[1] += 1000.0 * (Marks4 - From);
	};
	const auto ShowsWet = [&]()
	{
		const double From = FPlatformTime::Seconds();
		ShowWet();
		const double Took = 1000.0 * (FPlatformTime::Seconds() - From);
		Is.MarkMs[4] += Took;
		Is.StepMs[1] += Took;
	};
	const auto SaysAway = [&]()
	{
		FSomaFluidAway& Away = Is.Away;
		if (Away.NumPieces() > 0 || Sim.Num() > 0)
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluida t=%.2f  %d particles are put away, in %d pieces, %d of them lying still, drawn as they lie: %d pieces went in the last second, and %d came back about to be seen, %d for somebody near, %d since something moved, %d told to; of the rest %d are seen, %d near somebody, %d touched or held, %d moving, %d wait; it took %.3f ms a frame"),
				*GetPathName(), Now, Away.Num(), Away.NumPieces(), Away.NumStill(), Away.Went, Away.Came[0], Away.Came[1], Away.Came[2], Away.Came[3], Away.AwakeFor[0], Away.AwakeFor[1], Away.AwakeFor[2], Away.AwakeFor[3], Away.AwakeFor[4],
				Away.TookMs / double(FMath::Max(Is.WholeFrames, 1)));
		}
		Away.Went = 0;
		FMemory::Memzero(Away.Came);
		Away.TookMs = 0.0;
	};
	const auto Draws = [&]()
	{
		const double From = FPlatformTime::Seconds();
		Draw();
		DrawMs += 1000.0 * (FPlatformTime::Seconds() - From);
	};
	const bool bMayRest = MayRestUnseen() || MayRestSeen();
	FSomaFluidAbout& About = Is.About;
	// The last frame's steps, if they were sent to the graphics chip, are taken up: waited for, if they are not done.
	bool bStepCame = false;
	Is.bGatheredSince = bAhead;
	if (Is.bStepAsked)
	{
		double Waited = 0.0, Marked = 0.0;
		if (!bAhead && Sim.Num() > 0)
		{
			// The chip is still at it, as a rule, and has the last frame to draw when it is done. What is solid to the next
			// steps is found meanwhile, and packed for it; and what these leave is marked when the next have been sent.
			// So those are on their way as soon as it is known where these left the liquid, and are there when the chip has
			// drawn that frame. (Found and marked in between, they came late, and the chip stood still until then.)
			// (All that for every liquid whose steps are on the chip with these: GathersTogether.)
			const double From = FPlatformTime::Seconds(), SkinBefore = Is.SkinMs;
			GathersTogether(DeltaTime, Waited, Marked);
			Is.SkinMsFrame = Is.SkinMs - SkinBefore;
			GatherMs += FMath::Max(1000.0 * (FPlatformTime::Seconds() - From) - Is.SkinMsFrame - Waited - Marked, 0.0);
			Is.bGathered = false;
		}
		const double WaitFrom = FPlatformTime::Seconds();
		SomaFluidSettled(Is);
		Is.bStepAsked = false;
		// (from now on there is room or there isn't: what might have gone for what was to come goes as that comes in)
		Is.RoomToCome = 0;
		bStepCame = true;
		Waited += 1000.0 * (FPlatformTime::Seconds() - WaitFrom);
		Is.WaitedMs += Waited;
		Is.StepMs[0] += Waited;
		SomaFluidSkinsSaid(Is);
		++Is.StepsCame;
		if (Is.bGatheredSince)
		{
			const double From = FPlatformTime::Seconds();
			if (Sim.Num() != Is.MarkedOf)
			{
				// (some of it has been taken out since that was found: whoever has been washed is not to be wet with that again)
				Is.Marks.Find(Sim, Is.SolidsWere, Is.Frame);
			}
			LooksAtOrbs(Is.SolidsWere);
			Marked += 1000.0 * (FPlatformTime::Seconds() - From);
			Is.MarkMs[0] += Marked;
			Is.StepMs[1] += Marked;
		}
	}
	else
	{
		Is.Marks.bFound = false;
	}
	// What the last steps pushed whom with. (Asked each frame, also when there were none: a push that has ended is to run out.)
	Is.Pushes.Gives(Sim.PushOf, Is.bGatheredSince, DeltaTime, this, Is.Pushed);
	Sim.PushOf.Reset();
	if (HasGone())
	{
		// (a blow has had somebody go down, and whoever was told of that has taken the liquid out of the world)
		return;
	}
	if (const int32 Were = Sim.Num(); Is.Away.Comes(Sim, About))
	{
		Is.Woken += Sim.Num() - Were;
		// (seen from now on as what has only just come into view is: it has a new skin in each frame at first)
		Is.InViewSince.Init(-1.0, Is.InViewSince.Num());
		Is.Drying.Comes();
	}
	TendRested();
	const auto Finds = [&]()
	{
		// (now and then; and at once when a component draws something else than it did)
		if (Now - Is.FoundAt > 0.5 || Now < Is.FoundAt || Is.Skinned.ContainsByPredicate([](const FSomaFluidSkinned& Each) { return Each.HasChanged(); }))
		{
			Is.FoundAt = Now;
			FindThings();
		}
	};
	if (Is.Washing.Num() > 0 || Is.Taking.Num() > 0)
	{
		if (Sim.Num() == 0 && !Is.bGatheredSince)
		{
			Finds();
		}
		TakesFilms();
		Washes(Now);
	}
	if (Is.DryOn.ContainsByPredicate([](const FSomaFluidState::FDryOn& Each) { return Each.bNow; }))
	{
		DriesOn();
	}
	DryFilms(DeltaTime, Now);
	Rejoins();
	if (Is.Poured.Num() > 0)
	{
		// What was asked for while that step was being worked out goes in now.
		TArray<FSomaFluidPoured> Came = MoveTemp(Is.Poured);
		Is.Poured.Reset();
		if (bAhead && Came.Num() > Is.PouredThen)
		{
			// (Not what has been asked for since another liquid's tick found what is solid to this one: what there is round that is not known. It goes in the next time.)
			Is.Poured.Append(Came.GetData() + Is.PouredThen, Came.Num() - Is.PouredThen);
			Came.SetNum(Is.PouredThen);
		}
		MakeRoomFor(Came.Num());
		for (const FSomaFluidPoured& One : Came)
		{
			Is.Throwing = One.Thrown;
			Is.Cutting = One.CutFrom;
			Is.PutsCold = One.Cold;
			Is.PutsStays = One.Stays;
			Is.PutsOn = One.Lies;
			AddParticle(One.Liquid, One.At, One.Velocity, One.LeavesIn);
			Is.Throwing = 0;
			Is.Cutting.Reset();
			Is.PutsCold = Is.PutsStays = 0.f;
			Is.PutsOn = FSomaFluidLain();
		}
	}
	Is.ThreadMs[0] += FPlatformTime::ToMilliseconds(GGameThreadTime);
	Is.ThreadMs[1] += FPlatformTime::ToMilliseconds(GRenderThreadTime);
	Is.ThreadMs[2] += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
	if (Now - Is.SaidAt >= 1.0 || Now < Is.SaidAt)
	{
		// (what is said is read from the liquid, and its counts are cleared: here, where no step is being worked out)
		Is.SolidsReady();
		if (CVarSomaFluidTrace.GetValueOnGameThread() > 0 && Is.Frames > 0)
		{
			const double Each = 1.0 / double(Is.Frames);
			const FBox3f Lies = Sim.Bounds();
			int32 Clouds = 0;
			for (int32 c = 0; c < Is.Solids.NumClouds; ++c)
			{
				Clouds += Is.Solids.Clouds[c].At.Num() > 0 ? 1 : 0;
			}
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluid t=%.2f  %d particles (%.0f cm3): %d on bodies, %d on things, %d in the air; %d gone into pools, %d down drains, %d to make room, %d out of the world; it lies from %.0f to %.0f cm high, %.0f by %.0f cm across; fastest %.0f cm/s, densest %.2f, %d steps a frame, %d rounds of evening out in one at the most; solid to it: %d points of %d skinned meshes, %d shapes, %d meshes of the level; %.2f ms a frame (%.2f at the most): finding what is solid %.2f, the steps %.2f, drawing %.2f (its skin: %d triangles, from %d blocks of its grid) (and %.2f ms a frame in which the bodies worked out their skin, as they do once a frame whoever asks); of the %.1f skinned meshes that come into a box round all of it %.1f a frame were asked where their skin is"),
				*GetPathName(), Now, Sim.Num(), Sim.VolumeOfAll(), Is.OnBodies, Is.OnThings, Is.InAir, Is.IntoPools, Is.IntoDrains, Is.ForRoom, Is.FellOut,
				double(Lies.Min.Z) + Is.Origin.Z, double(Lies.Max.Z) + Is.Origin.Z, Lies.Max.X - Lies.Min.X, Lies.Max.Y - Lies.Min.Y, Sim.Fastest, Sim.Densest, Sim.LastSteps, Sim.LastRounds,
				Is.NumPoints, Clouds, Is.Solids.Shapes.Num(), Is.Solids.Surfaces.Num(), (Is.PartMs[0] + Is.PartMs[1] + Is.PartMs[2]) * Each, Is.Most, Is.PartMs[0] * Each, Is.PartMs[1] * Each, Is.PartMs[2] * Each, Is.SkinTriangles, Is.SkinBlocks, Is.SkinMs * Each,
				double(Is.SkinsHere) * Each, double(Is.SkinsAsked) * Each);
			// (where the steps' time went: the solver's own parts, then what follows a step)
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluids t=%.2f  the steps: %.2f ms a frame in the solver (neighbours %.2f, bareness and cohesion %.2f, setting up the evening out %.2f, its rounds %.2f (%.1f a step), moving %.2f, crowding %.2f, the rest %.2f; %.1f steps a frame), %.2f marking and wetting, %.2f shaping; a whole frame of the game took %.2f ms by the clock; %d frames' steps came from the graphics chip, for which the game waited %.2f ms a frame; the liquid went on for %.0f%% of the frames' time; of what lay on a solid %.0f a frame went with the point of a mesh it lay on, %.0f with what was found where its place would be, and %.1f were left behind, the fastest taken along at %.0f cm/s; by the engine's count the game's own thread %.2f ms, the drawing thread %.2f, the graphics card %.2f; of the marking and wetting: marking skin %.2f (%.2f of it putting its films on the maps), grip %.2f, sticking %.2f, eyes %.2f, showing wet %.2f"),
				*GetPathName(), Now, Is.StepMs[0] * Each, 1000.0 * Sim.Spent[0] * Each, 1000.0 * Sim.Spent[1] * Each, 1000.0 * Sim.Spent[2] * Each, 1000.0 * Sim.Spent[3] * Each, double(Sim.RoundsDone) / double(FMath::Max(Sim.StepsDone, 1)),
				1000.0 * Sim.Spent[4] * Each, 1000.0 * Sim.Spent[6] * Each, 1000.0 * Sim.Spent[7] * Each, double(Sim.StepsDone) * Each, Is.StepMs[1] * Each, Is.StepMs[2] * Each, Is.WholeMs / double(FMath::Max(Is.WholeFrames, 1)), Is.StepsCame, Is.WaitedMs * Each, 100.0 * Sim.WentFor / FMath::Max(Sim.AskedFor, 1.e-6), double(Sim.RodeBy[1]) * Each, double(Sim.RodeBy[2]) * Each, double(Sim.RodeBy[3]) * Each, FMath::Sqrt(Sim.RodeFastest), Is.ThreadMs[0] * Each, Is.ThreadMs[1] * Each, Is.ThreadMs[2] * Each, Is.MarkMs[0] * Each, Is.MarkMs[5] * Each, Is.MarkMs[1] * Each, Is.MarkMs[2] * Each, Is.MarkMs[3] * Each, Is.MarkMs[4] * Each);
			{
				float Lowest = 0.f, Highest = 0.f;
				Sim.GetPressures(Lowest, Highest);
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluids t=%.2f  the pressure: %.2f ms a frame, %.1f rounds a step; as high as a column of the liquid %.1f cm deep at the most, and drawn on by as much as one of %.1f cm; %d times some of it was shut in with no way out"),
					*GetPathName(), Now, 1000.0 * Sim.Spent[5] * Each, double(Sim.PressRounds) / double(FMath::Max(Sim.StepsDone, 1)), Highest / 980.f, -Lowest / 980.f, Sim.PressSteady);
			}
			if (Sim.bOnChip)
			{
				int32 ChipFrames = 0;
				const double ChipMs = FSomaFluidGpu::TakeChipMs(ChipFrames);
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidg t=%.2f  the steps are taken on the graphics chip%s%s%s: %.2f ms a frame handing over and taking back, %.2f setting the work out (the drawing thread), %.2f standing still for it; the chip itself was busy with it for %.2f ms a frame"),
					*GetPathName(), Now, Sim.bChipAhead ? TEXT(", and taken up a frame later") : TEXT(""), Sim.bWasOnChip ? TEXT("") : TEXT(" (but were not: "), Sim.bWasOnChip ? TEXT("") : *(Sim.WhyNotOnChip + TEXT(")")), 1000.0 * Sim.ChipSpent[0] * Each, 1000.0 * Sim.ChipSpent[1] * Each, 1000.0 * Sim.ChipSpent[2] * Each,
					ChipMs / double(FMath::Max(ChipFrames, 1)));
				if (Sim.ChipTimed > 0)
				{
					const double Of = 1000.0 / double(Sim.ChipTimed);
					UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidg t=%.2f  in turn: the drawing thread took them up %.2f ms after they were sent and had set them out %.2f later; the chip was done with what it had before %.2f ms after that, and with them %.2f later; the game asked for them %.2f ms after it had sent them, had them %.2f after the chip was done, and had sent the next %.2f after that"),
						*GetPathName(), Now, Sim.ChipTimes[0] * Of, Sim.ChipTimes[1] * Of, Sim.ChipTimes[2] * Of, Sim.ChipTimes[3] * Of, Sim.ChipTimes[4] * Of, Sim.ChipTimes[5] * Of, Sim.ChipTimes[6] * Of);
					FMemory::Memzero(Sim.ChipTimes);
					Sim.ChipTimed = 0;
				}
				if (Is.bChipSkins)
				{
					for (int32 n = 0; n < Sim.ChipSkins.Num() && n < Sim.ChipSkinsSaid.Num(); ++n)
					{
						const FSomaFluidGpuSkinSaid& Said = Sim.ChipSkinsSaid[n];
						const FSomaFluidGpuSkin& Room = *Sim.ChipSkins[n].To;
						UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidg t=%.2f  the skin of liquid %d is made there: %u blocks (room for %u), %u parts in them (%u), %u corners (%u), %u squares (%u)%s; given more room %d times (%d of them after it was drawn short of it)"),
							*GetPathName(), Now, Sim.ChipSkins[n].Which, Said.Blocks, Room.MostBlocks, Said.Pairs, Room.MostPairs, Said.Corners, Room.MostCorners, Said.Squares, Room.MostSquares, Said.bShort ? TEXT(", and SHORT of room") : Said.bFar ? TEXT(", and some of it lies too far off to have one") : TEXT(""), Is.ChipMended, Is.ChipShort);
					}
				}
				Is.ChipMended = Is.ChipShort = 0;
			}
			if (CVarSomaFluidRoom.GetValueOnGameThread() == 2)
			{
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidr t=%.2f  with soma.FluidRoom 1 %d times a particle would have had a point of a skin or of a drawn surface within reach that was left out; the furthest that such a point lay out of where its bones have it: %.1f cm (less than nothing: there was none, near any of it)"),
					*GetPathName(), Now, Is.Marks.Missed, Is.SkinsMissed);
			}
			if (const FSomaFluidOff& Off = Is.SkinsOff; Off.Num > 0)
			{
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidw t=%.2f  it has not waited for skins and clothes: %d of their places near it were off where they came to be by %.3f cm on the whole and %.2f at the most, off their surface by %.3f and %.2f (of %s, where that went at %.0f cm/s, and lay %.2f cm from where its bones have it, a tick before %.2f), %d of them by more than a millimetre, %d by more than five; of the %d known a tick before, by %.3f and %.2f, and by %.3f and %.2f had what they were off then been added"),
					*GetPathName(), Now, Off.Num, Off.Sum / double(Off.Num), Off.Most, Off.SumOut / double(Off.Num), Off.MostOut, *Off.Whose.ToString(), Off.Went, Off.Lay, Off.LayBefore, Off.NumOut, Off.NumFar,
					Off.NumOn, Off.SumOf / FMath::Max(1, Off.NumOn), Off.MostOf, Off.SumOn / FMath::Max(1, Off.NumOn), Off.MostOn);
			}
			for (const FSomaFluidPushes::FBody& Body : Is.Pushes.Bodies)
			{
				if (Body.SaidPush > 5.0 || Body.SaidBlow > 0.0)
				{
					UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidf t=%.2f  in the last second it pushed %s with up to %.0f N that went on, and gave it blows of %.1f kg m/s in all (the last on %s), of %.1f that the liquid lost on it as it did"),
						*GetPathName(), Now, *GetNameSafe(Body.Mesh.IsValid() ? Body.Mesh->GetOwner() : nullptr), Body.SaidPush, 0.01 * Body.SaidBlow, *Body.SaidMost.ToString(), 0.01 * Body.SaidLost);
				}
			}
			if (Is.Cold.NumCold > 0)
			{
				FBox3f Set(ForceInit);
				for (int32 i = 0; i < Sim.Num(); ++i)
				{
					Set += Sim.IsSet(i) ? FBox3f(Sim.At[i], Sim.At[i]) : FBox3f(ForceInit);
				}
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidc t=%.2f  %d particles are cold, and %d of them set, from %.1f to %.1f cm high; it took %.2f ms in the last frame"),
					*GetPathName(), Now, Is.Cold.NumCold, Is.Cold.NumSet, Set.IsValid ? double(Set.Min.Z) + Is.Origin.Z : 0.0, Set.IsValid ? double(Set.Max.Z) + Is.Origin.Z : 0.0, Is.Cold.TookMs);
			}
			SaysAway();
			if (Is.SkinsLeft > 0)
			{
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidn t=%.2f  %d skins made of it, and %d not, since nobody sees it"), *GetPathName(), Now, Is.SkinsMade, Is.SkinsLeft);
			}
			Is.SkinsMade = Is.SkinsLeft = 0;
			if (Is.Drawn.Num() > 0)
			{
				int32 Reads = 0, Speak = 0;
				for (const FSomaFluidDrawn& Has : Is.Drawn)
				{
					Reads += Has.Reader.NumReads();
					Speak += Has.Reader.Shape().Speaking.Num() + Has.Reader.Shape().Samples.Num();
				}
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidd t=%.2f  drawn and solid to it: %d sections of meshes, %d points of them near the liquid; in the last second the fastest of those moved at %.0f cm/s as it was drawn, and at %.0f cm/s as the liquid took it (what it kept up over %d frames); their shapes were read %d times so far, and %d points speak for them"),
					*GetPathName(), Now, Is.Drawn.Num(), Is.DrawnPoints, Is.DrawnCame, Is.DrawnTook, FSomaFluidDrawn::Back, Reads, Speak);
				if (Is.DrawnUnder > 0 || Is.SkinsUnder > 0)
				{
					UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidu t=%.2f  under something else that is solid to it, and so not solid themselves: %d places of those sections, and %d corners of skins"), *GetPathName(), Now, Is.DrawnUnder, Is.SkinsUnder);
				}
			}
		}
		Is.SaidAt = Now;
		Is.Frames = 0;
		Is.Pushes.Forgets();
		Is.Most = 0.0;
		Is.DrawnCame = 0.f;
		Is.DrawnTook = 0.f;
		// (soma.FluidTrace=2: a few of the particles as they are, and what is solid to them)
		if (CVarSomaFluidTrace.GetValueOnGameThread() > 0 && Sim.Num() > 0 && SomaFluidShows() && !(Sim.bWasOnChip && Sim.bShapesOnChip))
		{
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidl t=%.2f  %d of its particles lie in layers, each spread %.2f cm wide (%.2f to %.2f), %d of them less than 1.9 spacings; %d within a spacing of the solid, %d within two, %d within three, %d further; the place under one lies %.3f cm off where its neighbours have the solid (those further off: %.3f), its way %.1f degrees off theirs (%.1f); %d of them have nothing of the layer over them, and the layer is %.3f cm thick at those, which what each one's own neighbours make of it is %.3f cm off"),
				*GetPathName(), Now, Sim.SaidLayers, Sim.SaidReachMean, Sim.SaidReachLeast, Sim.SaidReachMost, Sim.SaidNarrowed, Sim.SaidDeep[0], Sim.SaidDeep[1], Sim.SaidDeep[2], Sim.SaidDeep[3],
				Sim.SaidFootOff[0], Sim.SaidFootOff[1], Sim.SaidTurnOff[0], Sim.SaidTurnOff[1], Sim.SaidOpen, Sim.SaidThick, Sim.SaidThickRough);
		}
		if (CVarSomaFluidTrace.GetValueOnGameThread() > 1)
		{
			for (int32 Nth = 0; Nth < 8 && Sim.Num() > 0; ++Nth)
			{
				const int32 i = FMath::Min((Sim.Num() * Nth) / 8, Sim.Num() - 1);
				const FSomaFluidTouch& Touch = Sim.Touches[i];
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidp %d: %.2f cm high, going %.1f %.1f %.1f cm/s, %d near it, lain %.2f s; nearest solid %d (%s) %.3f cm off, facing %.2f %.2f %.2f, going %.1f %.1f %.1f"),
					*GetPathName(), i, double(Sim.At[i].Z) + Is.Origin.Z, Sim.Going[i].X, Sim.Going[i].Y, Sim.Going[i].Z, int32(Sim.Neighbours[i]), Sim.Lain[i], Touch.Solid,
					Touch.Solid == INDEX_NONE ? TEXT("none") : Is.SolidsOfStep().IsCloud(Touch.Solid) ? TEXT("skin") : Is.SolidsOfStep().IsSurface(Touch.Solid) ? TEXT("mesh") : TEXT("shape"),
					Touch.Distance, Touch.Faces.X, Touch.Faces.Y, Touch.Faces.Z, Touch.Going.X, Touch.Going.Y, Touch.Going.Z);
			}
			for (int32 Nth = 0; Nth < FMath::Min(Is.Solids.Shapes.Num(), 6); ++Nth)
			{
				const FSomaFluidSolids::FShape& Shape = Is.Solids.Shapes[Nth];
				UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluids %d: kind %d at %.1f %.1f %.1f (height %.1f), half %.1f %.1f %.1f, radius %.1f, half length %.1f, %d planes, round %.1f, going %.1f %.1f %.1f, turning %.2f %.2f %.2f"),
					*GetPathName(), Nth, int32(Shape.Kind), Shape.Middle.X, Shape.Middle.Y, Shape.Middle.Z, double(Shape.Middle.Z) + Is.Origin.Z, Shape.Half.X, Shape.Half.Y, Shape.Half.Z, Shape.Radius, Shape.HalfLength,
					Shape.PlaneNum, Shape.Round, Shape.Going.X, Shape.Going.Y, Shape.Going.Z, Shape.Turning.X, Shape.Turning.Y, Shape.Turning.Z);
			}
		}
		Is.PartMs[0] = Is.PartMs[1] = Is.PartMs[2] = 0.0;
		Is.StepMs[0] = Is.StepMs[1] = Is.StepMs[2] = 0.0;
		Is.WholeMs = 0.0;
		Is.WholeFrames = 0;
		Is.StepsCame = 0;
		Is.WaitedMs = 0.0;
		Is.ThreadMs[0] = Is.ThreadMs[1] = Is.ThreadMs[2] = 0.0;
		Is.MarkMs[0] = Is.MarkMs[1] = Is.MarkMs[2] = Is.MarkMs[3] = Is.MarkMs[4] = Is.MarkMs[5] = 0.0;
		for (double& SpentIn : Sim.Spent)
		{
			SpentIn = 0.0;
		}
		Sim.ChipSpent[0] = Sim.ChipSpent[1] = Sim.ChipSpent[2] = 0.0;
		Sim.RoundsDone = Sim.StepsDone = Sim.PressRounds = Sim.PressSteady = 0;
		Sim.WentFor = Sim.AskedFor = 0.0;
		Sim.RodeBy[0] = Sim.RodeBy[1] = Sim.RodeBy[2] = Sim.RodeBy[3] = 0;
		Sim.RodeFastest = 0.f;
		Is.SkinMs = 0.0;
		Is.SkinsHere = Is.SkinsAsked = Is.Marks.Missed = 0;
		Is.SkinsMissed = -1.f;
		Is.SkinsOff = FSomaFluidOff();
	}
	if (Sim.Num() == 0)
	{
		for (FSomaFluidState::FPull& Pull : Is.Pulls)
		{
			Pull.Has = Pull.Takes = 0.f;
		}
		Is.Cold.Forgets();
		// (nothing loose: nothing is looked for, and what was drawn is put away; what it left on skin stays, and
		// what of that is sticky still sticks. Where the skins were is let go: by the time there is liquid again they have moved on.)
		Is.Jumps.Reset();
		if (Is.SolidsIn != 0)
		{
			Is.SolidsIn = Is.SolidsWereIn = Is.SolidsThenIn = 0;
			for (FSomaFluidSkinned& Each : Is.Skinned)
			{
				Each.Forgets();
			}
		}
		TellGrip();
		const bool bSticky = IsSticking();
		if (bSticky || Is.Away.NumPieces() > 0)
		{
			// (who is about is to be known for what is put away as well)
			Finds();
		}
		else if (const bool bAll = Is.Skinned.Num() > 0 && !Is.bCoatsToCome && !Is.Skinned.ContainsByPredicate([](const FSomaFluidSkinned& Each) { return !Each.WasRead(); }); Now - Is.FoundAt > (bAll ? 2.0 : 0.5) || Now < Is.FoundAt)
		{
			// (and beforehand for the first drop of it that is to come: FindThings has their skins read)
			Is.FoundAt = Now;
			FindThings();
		}
		if (bSticky)
		{
			Stick(Now);
		}
		TellEyes(Now, Dt);
		ShowWet();
		Draw();
		DrawRested();
		CostMs = float(1000.0 * (FPlatformTime::Seconds() - Began));
		if (CVarSomaFluidTrace.GetValueOnGameThread() > 0 && (Now - Is.SaidAt >= 1.0 || Now < Is.SaidAt))
		{
			// (with no liquid about: what a frame of the game takes without it, to set the rest against)
			SaysAway();
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluids t=%.2f  no liquid: a whole frame of the game took %.2f ms by the clock"), *GetPathName(), Now, Is.WholeMs / double(FMath::Max(Is.WholeFrames, 1)));
			Is.SaidAt = Now;
			Is.WholeMs = 0.0;
			Is.WholeFrames = 0;
		}
		return;
	}
	if (!Is.bGatheredSince)
	{
		Finds();
	}
	if (bStepCame && !Is.bGatheredSince)
	{
		// What the steps left, marked on what it lies on: before anything is taken from it or added, and before what is
		// solid is found afresh (its particles say what they touch by what was solid to those steps).
		Tells();
	}
	KeepPulls(Dt);
	KeepCold(Dt);
	OnBeforeSteps.Broadcast(Dt);
	if (HasGone())
	{
		// (it has been taken out of the world by somebody who was told)
		return;
	}
	MakeRoom();
	TakeBack();
	if (bMayRest && Sim.Num() > 0 && Is.Away.IsDue(Now) && About.Stands)
	{
		// What nobody sees and nothing is near goes: as the last steps left it, before the next.
		const double From = FPlatformTime::Seconds();
		const FSomaFluidSolids& Touched = Is.SolidsOfStep();
		int32 LoosePart = 0;
		bool bLoose = false;
		About.Clock = Is.Clock;
		// (A liquid whose film dries has its drops dry up as well, and that goes by what is worked out: DryFilms. So they are, for the little while that they lie.)
		TArray<bool, TInlineAllocator<16>> Dries;
		for (const FSomaLiquid& Liquid : Liquids)
		{
			Dries.Add(Liquid.bLeavesFilm && Liquid.FilmDriesIn > 0.f);
		}
		FSomaFluidHolds Holds(Sim);
		const bool bAnyStill = Is.Away.Goes(Sim, About, [&](int32 i)
		{
			const FSomaFluidTouch& Touch = Sim.Touches[i];
			// (nor would what is cold thaw while it is away, or what is set for a while be let go of)
			if (Sim.Cold[i] > 0.f || (Sim.IsSet(i) && !Sim.IsSetForGood(i)) || Sim.Thrown[i] != 0 || Holds.By(i) != INDEX_NONE || (Dries.IsValidIndex(Sim.Kind[i]) && Dries[Sim.Kind[i]]) || Is.IsApart(Sim.Kind[i]))
			{
				return true;
			}
			if (Touch.Solid == INDEX_NONE)
			{
				return false;
			}
			if (const int32 Part = Touched.PartOf(Touch); Part != LoosePart)
			{
				LoosePart = Part;
				bLoose = Is.Pushes.IsLoose(Part, Is.bGatheredSince);
			}
			return bLoose || !Touch.Going.IsZero() || Touched.IsCloud(Touch.Solid);
		});
		if (bAnyStill)
		{
			// (drawn by a skin of its own from this frame on, and so to be gone from the others' in the same)
			Is.InViewSince.Init(-1.0, Is.InViewSince.Num());
		}
		Is.Away.TookMs += 1000.0 * (FPlatformTime::Seconds() - From);
	}
	Is.SolidsReady();
	if (Sim.Num() > 0)
	{
		if (!Is.bGatheredSince)
		{
			Gathers();
		}
		// (once all of them have come in: what was asked for after another liquid's tick had begun this one's comes with the next)
		if (Is.CutOut.Contains(uint8(2)) && !Is.Poured.ContainsByPredicate([](const FSomaFluidPoured& One) { return One.CutFrom.IsSet(); }))
		{
			const int32 Out = Is.LeavesOut();
			UE_CLOG(Out > 0, LogSomaLiquid, Log, TEXT("%s: %d particles of what has melted stood in something else that is solid, and are left out"), *GetPathName(), Out);
		}
		Sim.Rubs = FMath::Clamp(Rubs, 0.f, 2.f);
		Sim.Gravity = FVector3f(Gravity);
		Sim.StrandsShut = FMath::Clamp(StrandsShut, 0.f, 1.f);
		Sim.CoatWeighs = FMath::Clamp(CoatWeighs, 0.f, 1.f);
		Sim.MostPressRounds = FMath::Clamp(MostPressRounds, 1, 400);
		if (Sim.CoatWeighs <= 0.f && Sim.Fastest < PushesFrom)
		{
			// (all of it slow: nobody would feel what it pushes with, and it is not worked out)
			Is.Solids.MostPart = 0;
		}
		Is.Pushes.Fastest = Sim.Fastest;
		Sim.Pulls.SetNum(Is.Pulls.Num());
		Is.PullsOfStep.SetNum(Is.Pulls.Num());
		for (int32 n = 0; n < Is.Pulls.Num(); ++n)
		{
			Sim.Pulls[n] = Is.Pulls[n].Is;
			Is.PullsOfStep[n] = Is.Pulls[n].Number;
			for (FSomaFluidPull::FRod& Rod : Sim.Pulls[n].Rods)
			{
				Rod.A = FVector3f(FVector(Rod.A) - Is.Origin);
				Rod.B = FVector3f(FVector(Rod.B) - Is.Origin);
			}
		}
		if (const float StepRate = CVarSomaFluidStepRate.GetValueOnGameThread(); StepRate > 0.f)
		{
			Sim.StepsASecond = StepRate;
			Sim.MostSteps = 16;
		}
		else
		{
			// A step no longer than a particle takes to fall half its own width from rest: for particles of 6 mm a
			// 57th of a second, one step to a frame at sixty frames a second; of 4 mm a 70th, two. (A liquid of
			// particles so fine that this asks for more than 110 steps a second keeps to 110, and is
			// run finer with soma.FluidStepRate.) And more while it is quick: FSomaFluidSolver::GoesAtMost.
			Sim.StepsASecond = Sim.FewestSteps();
			// (While an orb strikes, more: OrbSteps.)
			const bool bStrikes = Is.Orbs.IsStriking(Sim, Is.Clock, Dt, [this](const FVector& From, const FVector& To, double Radius) { return IsInWay(From, To, Radius); });
			// (a component that asks for a single one is left with that)
			const int32 Told = MostSteps > 1 ? CVarSomaFluidMostSteps.GetValueOnGameThread() : 0;
			Sim.MostSteps = FMath::Clamp(Told > 0 ? Told : FMath::Max(MostSteps, bStrikes ? OrbSteps : 1), 1, 16);
		}
		const float MayBe = CVarSomaFluidMayBeQuick.GetValueOnGameThread();
		Sim.MayBeQuick = MayBe >= 0.f ? MayBe : MayBeQuick;
		const float Lags = CVarSomaFluidMayLag.GetValueOnGameThread();
		Sim.MayLag = FMath::Clamp(Lags >= 0.f ? Lags : MayLag, 0.f, 0.5f);
		Sim.bOnChip = CVarSomaFluidGpu.GetValueOnGameThread() != 0;
		Sim.ChecksChipEvery = CVarSomaFluidGpuCheck.GetValueOnGameThread();
		Sim.bPartByPart = CVarSomaFluidGpuParts.GetValueOnGameThread() != 0;
		Sim.bTimesChip = CVarSomaFluidGpuTimes.GetValueOnGameThread() != 0;
		const double Reckoned = double(Sim.WillGo(Dt));
		Is.Clock += Reckoned;
		const double StepFrom = FPlatformTime::Seconds();
		AskChipSkins();
		// (sent and not waited for only if all of what is drawn of it is made there too)
		Sim.bChipAhead = Is.bChipSkins && CVarSomaFluidGpuWaits.GetValueOnGameThread() == 0;
		Sim.Step(Dt, Is.Solids);
		// (as far as it has gone on: how fast it is beside what carries it is known only in there)
		Is.Clock += double(Sim.LastWent) - Reckoned;
		if (!Sim.HasOnChip())
		{
			MendChipSkins();
		}
		if (Sim.bOnChip && !Sim.bWasOnChip && !Is.bSaidWhyNot)
		{
			Is.bSaidWhyNot = true;
			UE_LOG(LogSomaLiquid, Display, TEXT("%s: the loose liquid is worked out on the processor, which takes many times as long: %s"), *GetPathName(), *Sim.WhyNotOnChip);
		}
		const double StepTo = FPlatformTime::Seconds();
		Is.StepMs[0] += 1000.0 * (StepTo - StepFrom);
		if (Sim.HasOnChip())
		{
			// On the graphics chip, which does them before it draws this frame. The game goes on, and takes up what
			// they leave at the next frame.
			Is.bStepAsked = true;
			Is.DtAsked = Dt;
			Is.CountAsked = Sim.Num();
			Is.LooseAsked = Sim.VolumeOfAll();
		}
		else
		{
			// (soma.FluidTrace 3: a frame longer than a tenth of a second and the eight after it, each as it went:
			// how long it was, how the liquid on solids was taken along, and how fast the solids were going)
			{
				static int32 LongFramesLeft = 0;
				if (DeltaTime > 0.11f)
				{
					LongFramesLeft = 9;
				}
				if (LongFramesLeft > 0 && CVarSomaFluidTrace.GetValueOnGameThread() >= 3)
				{
					--LongFramesLeft;
					float SolidFastest = 0.f;
					int32 SolidPoints = 0, SolidStill = 0;
					for (int32 Cloud = 0; Cloud < Is.Solids.NumClouds; ++Cloud)
					{
						for (const FVector3f& Goes : Is.Solids.Clouds[Cloud].Going)
						{
							SolidFastest = FMath::Max(SolidFastest, Goes.SizeSquared());
							SolidStill += Goes.IsNearlyZero(1.e-4f) ? 1 : 0;
						}
						SolidPoints += Is.Solids.Clouds[Cloud].Going.Num();
					}
					int32 OnSolid = 0;
					for (int32 i = 0; i < Sim.Num(); ++i)
					{
						OnSolid += Sim.Touches[i].Solid != INDEX_NONE ? 1 : 0;
					}
					UE_LOG(LogSomaLiquid, Display, TEXT("%s: fluidh t=%.3f  a frame of %.0f ms (the liquid's %.0f): taken along by point %d, by search %d, left %d, not riding %d, the fastest %.0f cm/s; its solids %d points, %d of them still, the fastest %.0f cm/s; %d of %d particles touch a solid after it; a body carried %.1f cm, %d particles put there with it"),
						*GetPathName(), Now, 1000.f * DeltaTime, 1000.f * Dt, Sim.RodeLast[1], Sim.RodeLast[2], Sim.RodeLast[3], Sim.RodeLast[0], Sim.RodeLastFastest,
						SolidPoints, SolidStill, FMath::Sqrt(SolidFastest), OnSolid, Sim.Num(), Is.JumpedLast, Sim.JumpedLast);
				}
			}
			if (Is.bGatheredSince)
			{
				// (the steps before these were on the chip, and what they left is not marked yet)
				Tells();
				Is.bGatheredSince = false;
			}
			Tells();
			ShowsWet();
			const double ShapeFrom = FPlatformTime::Seconds();
			Sim.Shape(SomaFluidShows(), &Is.Solids);
			Is.StepMs[2] += 1000.0 * (FPlatformTime::Seconds() - ShapeFrom);
		}
	}
	Draws();
	DrawRested();
	if (Is.bGatheredSince)
	{
		// What the last steps left, now that the next are with the chip. (And what there is to lie on is looked for after
		// that: it is there for the frame to come.)
		Tells();
		Finds();
	}
	if (bStepCame)
	{
		ShowsWet();
	}
	CostMs = float(FMath::Max(1000.0 * (FPlatformTime::Seconds() - Began) - Is.SkinMsFrame, 0.0));
	Is.SkinMsFrame = 0.0;
	Is.PartMs[0] += GatherMs;
	Is.PartMs[1] += FMath::Max(double(CostMs) - GatherMs - DrawMs, 0.0);
	Is.PartMs[2] += DrawMs;
	Is.Most = FMath::Max(Is.Most, double(CostMs));
	++Is.Frames;
}
