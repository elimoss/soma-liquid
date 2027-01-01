#pragma once

#include "CoreMinimal.h"
#include "Templates/RefCounting.h"
#include <atomic>

class FRDGPooledBuffer;
class FRHICommandListImmediate;

/**
 * The loose liquid's steps on the graphics chip (SomaFluidStep.usf): the same steps as FSomaFluidSolver::Substep.
 * What it is given and gives back is plain arrays of four numbers to a place, as the chip has them.
 */

/** One liquid, as its steps go by it (FSomaFluidStuff). */
struct FSomaFluidGpuStuff
{
	float Viscosity = 0.f;
	float Coheres = 0.f;
	float Clings = 0.f;
	float Drags = 0.f;
	float Pins = 0.f;
	float Stays = 0.f;
	float Wets = 0.f;
	/** Its strands: how stiff, for how long they remember, how far they are drawn until they are taut and until they break, how long they take to knit. */
	float Springs = 0.f;
	float Remembers = 0.f;
	float Stretches = 0.f;
	float Tears = 0.f;
	float Knits = 0.f;
};

/** What is solid (FSomaFluidSolids): a cloud of points of a surface that changes shape. */
struct FSomaFluidGpuCloud
{
	/** Where its points' parts begin (FSomaFluidGpuSolids::Parts), by the numbers they have in it. */
	uint32 PartFirst = 0;
	float Spare0 = 0.f;
	float Spare1 = 0.f;
	float Cell = 1.f;
	FIntVector3 Cells = FIntVector3(0, 0, 0);
	float Covers = 1.2f;
	FVector3f Least = FVector3f::ZeroVector;
	uint32 StartFirst = 0;
	FVector3f Most = FVector3f::ZeroVector;
	uint32 PointFirst = 0;
};
/** A mesh that keeps its shape. */
struct FSomaFluidGpuSurface
{
	FVector3f Low = FVector3f::ZeroVector;
	float Cell = 1.f;
	FIntVector3 Cells = FIntVector3(0, 0, 0);
	uint32 StartFirst = 0;
	FVector3f Least = FVector3f::ZeroVector;
	uint32 ListFirst = 0;
	FVector3f Most = FVector3f::ZeroVector;
	uint32 CornerFirst = 0;
	FVector3f Going = FVector3f::ZeroVector;
	float Spare0 = 0.f;
	FVector3f Turning = FVector3f::ZeroVector;
	float Spare1 = 0.f;
	FVector3f Middle = FVector3f::ZeroVector;
	float Spare2 = 0.f;
};
/** A ball (0), a box (1), a rod with round ends (2) or a hull (3). */
struct FSomaFluidGpuShape
{
	FVector3f Middle = FVector3f::ZeroVector;
	uint32 Kind = 0;
	FVector4f Turn = FVector4f(0.f, 0.f, 0.f, 1.f);
	FVector3f Half = FVector3f::ZeroVector;
	float Radius = 0.f;
	FVector3f Going = FVector3f::ZeroVector;
	float HalfLength = 0.f;
	FVector3f Turning = FVector3f::ZeroVector;
	uint32 PlaneFirst = 0;
	FVector3f Least = FVector3f::ZeroVector;
	uint32 PlaneNum = 0;
	FVector3f Most = FVector3f::ZeroVector;
	uint32 Spare = 0;
};

struct FSomaFluidGpuSolids
{
	TArray<FSomaFluidGpuCloud> Clouds;
	/** All clouds' cells one after the other (where each cell's points begin, and where the last one's end), and their points in the order of the cells (w of At: which point of its cloud it is, as bits). */
	TArray<uint32> CloudStart;
	TArray<FVector4f> CloudAt;
	TArray<FVector4f> CloudFaces;
	TArray<FVector4f> CloudGoing;
	TArray<FSomaFluidGpuSurface> Surfaces;
	TArray<uint32> SurfaceStart;
	TArray<uint32> SurfaceList;
	TArray<FVector4f> SurfaceCorners;
	TArray<FSomaFluidGpuShape> Shapes;
	TArray<FVector4f> Planes;
	/** Which shapes may be near a place (FSomaFluidSolids::FShapeCells). */
	FVector3f ShapesLow = FVector3f::ZeroVector;
	float ShapesPer = 1.f;
	FIntVector3 ShapesCells = FIntVector3(1, 1, 1);
	TArray<uint32> ShapesNear;
	/** Which part of a body each of them is of (FSomaFluidSolids::FCloud::Part): the points of all clouds, by their own numbers, each cloud's from PointFirst on; and from PartsAfter on the surfaces and the shapes. None: nobody is to be told what the liquid pushes them with. */
	TArray<uint32> Parts;
	uint32 PartsAfter = 0;
};

/**
 * The skin of one liquid as the chip makes it (SomaFluidSkin.usf) and draws it: its corners' places, ways and what is
 * behind them, its triangles, and how many there are. Of a fixed size: one that turns out too small says so, and is
 * made anew (by a new one of these). Its buffers are the drawing thread's.
 */
class SOMALIQUIDSHADERS_API FSomaFluidGpuSkin
{
public:
	/** How many looks a skin over every liquid tells apart (FSomaFluidSurface::MostLooks). */
	static constexpr uint32 MostLooks = 8;
	/**
	 * bInOfEvery: a skin over every liquid at once, whose corners also say how much of what is there has each look. bInVeined: its corners say
	 * where they lie among the veins of the liquid as well (FSomaFluidSolver::Veins): two more numbers of each in Behind. bInCut: they say where they were in
	 * what the liquid was cut out of (FSomaFluidSolver::CutFrom): the last four numbers of each.
	 */
	FSomaFluidGpuSkin(uint32 InBlocks, uint32 InPairs, uint32 InCorners, uint32 InSquares, bool bInOfEvery = false, bool bInVeined = false, bool bInCut = false);
	~FSomaFluidGpuSkin();
	/** Makes the buffers, if they are not there yet. */
	void Make_RenderThread();
	/** The same, with nothing in them: it is drawn, and there is nothing to be seen (USomaLiquidMaterials::MakesReady). */
	void MakeEmpty_RenderThread(FRHICommandListImmediate& RHICmdList);

	/** How much there is room for: blocks of the grid, parts of particles in blocks, corners and squares of the skin. */
	const uint32 MostBlocks;
	const uint32 MostPairs;
	const uint32 MostCorners;
	const uint32 MostSquares;
	/** Whether it is over every liquid, whether any of what it is over has veins, and whether any was cut out of something; and how many numbers Behind has to a corner. */
	const bool bOfEvery;
	const bool bVeined;
	const bool bCut;
	const uint32 EachBehind;
	TRefCountPtr<FRDGPooledBuffer> Place;
	TRefCountPtr<FRDGPooledBuffer> Ways;
	TRefCountPtr<FRDGPooledBuffer> Behind;
	/**
	 * The colour of each corner, in the order of an FColor but with sixteen bits to a part: red and green full where nothing is cold, less red the colder the liquid is there, and less green the further it is set solid.
	 * Its blue and what it hides aren't seen: they say how fast the liquid goes there (SomaLiquidGoes.ush), for whatever smooths the picture over several frames.
	 */
	TRefCountPtr<FRDGPooledBuffer> Tint;
	TRefCountPtr<FRDGPooledBuffer> Index;
	TRefCountPtr<FRDGPooledBuffer> Args;
	/** Whether anything has been written yet: until then there is nothing to be drawn. */
	std::atomic<bool> bWritten{ false };
};

/** What there was of one liquid's skin when it was made: how much was needed, and whether any was left out for want of room. */
struct FSomaFluidGpuSkinSaid
{
	uint32 Blocks = 0;
	uint32 Pairs = 0;
	uint32 Corners = 0;
	uint32 Squares = 0;
	/** It had too little room, and has holes. */
	bool bShort = false;
	/** Some of its liquid lies further off than its blocks can be counted (see BlockBase), and has no skin. */
	bool bFar = false;
};

/** What a frame's steps go by. */
struct FSomaFluidGpuFrame
{
	/** How many steps (none: the liquid is only shaped, as it is). */
	int32 Steps = 1;
	/** How many steps the frame has, where only the first of them are asked for (FSomaFluidSolver::ChecksChip). */
	int32 OfSteps = 0;
	/** How long each step is (s), and how long the one was before them that the liquid's pressures are from (0: there was none). */
	float Dt = 1.f / 60.f;
	float LastDt = 0.f;
	/** How long the step before them was, for the strands that were drawn out in it (s; 0: there was none). */
	float StepWas = 0.f;
	float Spacing = 0.6f;
	float RestCrowd = 1.f;
	float Rubs = 0.1f;
	float TopSpeed = 600.f;
	FVector3f Gravity = FVector3f(0.f, 0.f, -980.f);
	/** One more than the highest number of a part that is to be told what the liquid pushes it with (none: nobody is), how much of what lies on it weighs on it (FSomaFluidSolver::CoatWeighs), how much a particle of each liquid counts for there (g), and how finely it is summed (so many to one: the push, how it turns, what it brings). */
	int32 NumPushed = 0;
	float CoatWeighs = 0.f;
	TArray<float> PushMasses;
	FVector3f PushPer = FVector3f(1.f, 1.f, 1.f);
	/** Whether any of it springs back (FSomaFluidSolver::SeesStrands), and how hard that draws together where it lies loosely (StrandsShut). */
	bool bStrands = false;
	float StrandsShut = 1.f;
	/** What draws some of it to a place besides that (FSomaFluidPull): four places a pull, and after those of all of them four a rod, as SomaFluidPull.ush has them; how many pulls; and how long before the frame's end its first step begins (s). */
	TArray<FVector4f> Pulls;
	int32 NumPulls = 0;
	float PullsFrom = 0.f;
	/** Whether any of them draws what it holds toward the middle of that (FSomaFluidPull::bToItsMiddle): then each step begins by reckoning where that is. */
	bool bMiddles = false;
	/** The most rounds a step's equations may take: those of how hard the liquid is to shear, and those of its pressure, each of the two times a step. */
	int32 MostRounds = 40;
	int32 MostPressRounds = 60;
	/** How exactly they are solved (FSomaFluidSolver::PressEnough, HoldEnough). */
	float PressEnough = 0.03f;
	float HoldEnough = 0.06f;
	/** With so much of that left at most, a patch of particles rests for the remaining rounds (FSomaFluidSolver::LetsRest). */
	float LetsRest = 0.25f;
	/** How little may come of the way of a round of the pressure's, for its length, before the rest of them go in steady steps (FSomaFluidSolver::LeastDoes). */
	float LeastDoes = 1.e-3f;
	/** Whether each part of each step is asked for by itself, for the engine's profiler to tell what it takes (slower on the whole). */
	bool bPartByPart = false;
	/** Whether it is watched when the work is sent, begun and done (FSomaFluidGpuLeft::AskedAt and the rest): a task of its own looks, for fault finding. */
	bool bTimes = false;
	/** The ways out from a particle along which it is looked whether anything lies next to it, 32 of them (FSomaFluidWays): the x of all, four to a place, then the y, then the z. */
	FVector4f Ways[24];
	TArray<FSomaFluidGpuStuff> Stuffs;
	/** After the steps: what each particle is drawn as and what of it lies on something (FSomaFluidSolver::Shape). */
	bool bShapes = false;
	/** And whether what they are drawn as is wanted back (the skin is made of it on the chip): for comparing, or for a skin made on the processor. */
	bool bShapesBack = false;
	/** Whether which particles lie near each is wanted back: a fifth of all that is, and only for work that goes on on the processor. */
	bool bNearBack = false;
	/** And after that the skins: of which liquid each is, and where it goes. None but those named are made. */
	struct FSkin
	{
		int32 Which = 0;
		TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> To;
	};
	TArray<FSkin> Skins;
	/** For a skin over every liquid (FSkin::Which is no matter then): how much of each look there is in each liquid, two of these to a liquid. */
	TArray<FVector4f> KindLooks;
	/** How wide the skin's grid is (cm), the block of eight cells all others are counted from (none lies before it), and whether films are evened out. */
	float Cell = 0.45f;
	FIntVector3 BlockBase = FIntVector3(0, 0, 0);
	bool bEvenLayers = true;
	/** Whether any of the liquid is cold: then the skins say how cold it is at each of their corners (FSomaFluidGpuSkin::Tint). */
	bool bCold = false;
};

/** The liquid, as it is given to the steps. */
struct FSomaFluidGpuLiquid
{
	/** How many of those near a particle are kept. */
	static constexpr int32 MostNear = 40;

	/** Where each is (w: how long it has been in the world; less than nothing: how long until it leaves the pipe it comes out of), how it goes (w: which liquid, as bits). */
	TArray<FVector4f> At;
	TArray<FVector4f> Going;
	/** What the evening out of speeds did to it in the last step (w: how thick the liquid lies there); how what it lies on goes (w: how long it has lain still). */
	TArray<FVector4f> Sheared;
	TArray<FVector4f> Carried;
	/** Where a liquid has strands (FSomaFluidGpuFrame::bStrands): three places to a particle for how they are drawn out, and how fast each really went in the last step (w: how much of them held). */
	TArray<FVector4f> Strands;
	TArray<FVector4f> Ran;
	/**
	 * How far what each lies on takes it along over the whole frame (cm); w: where it lies among its liquid's veins, 0 if it has none (FSomaFluidSolver::Veins), and
	 * 65,536 times how much of it has dried up, in 255ths.
	 */
	TArray<FVector4f> CarriedOn;
	/** What it touches: which way that faces (w: how far off), how it goes (w: which solid, and how much that bends there: OnAs in SomaFluidCommon.ush, as bits), and which part of it. */
	TArray<FVector4f> TouchFaces;
	TArray<FVector4f> TouchGoing;
	/**
	 * What else it touches, in a corner or a slit, two places a particle, told alike (none: further off
	 * than anything is); the pressure as the last step left it, for the weight of the liquid and for the evened speeds, and
	 * how hard it drove the particle (w: what that pressure has been of late), two places each; and (y) how crowded it lay.
	 */
	TArray<FVector4f> AlsoFaces;
	TArray<FVector4f> AlsoGoing;
	TArray<FVector2f> PressHas;
	TArray<FVector4f> PressDrive;
	TArray<FVector2f> Crowding;
	/** Where somebody is to be told of a push: how far off what each leans on is, through the liquid (cm), and which part that is of (as bits). */
	TArray<FVector2f> Leans;
	/** Where any was cut out of something: where each was in that, and a number of its own (FSomaFluidSolver::CutFrom). No step goes by it, only a skin that is to say so. */
	TArray<FVector4f> CutFrom;
};

/** The liquid as the steps have left it: seen where the chip wrote it, for as long as those steps (FSomaFluidGpuRun) are held on to. */
struct FSomaFluidGpuLeft
{
	/** As in FSomaFluidGpuLiquid. */
	TConstArrayView<FVector4f> At;
	TConstArrayView<FVector4f> Going;
	TConstArrayView<FVector4f> Sheared;
	TConstArrayView<FVector4f> Carried;
	TConstArrayView<FVector4f> Strands;
	TConstArrayView<FVector4f> Ran;
	TConstArrayView<FVector4f> TouchFaces;
	TConstArrayView<FVector4f> TouchGoing;
	/** Which part of the solid it touches. */
	TConstArrayView<uint32> TouchPart;
	/** Which lie near each (the n-th of particle i at NearAt; only if that was asked for) and how many; how crowded each is (y); how bare each lies (w). */
	static int32 NearAt(int32 i, int32 n) { return ((i >> 5) * FSomaFluidGpuLiquid::MostNear + n) * 32 + (i & 31); }
	TConstArrayView<uint32> Near;
	TConstArrayView<uint32> NearNum;
	TConstArrayView<FVector2f> Crowding;
	TConstArrayView<FVector4f> WasGoing;
	/** As in FSomaFluidGpuLiquid. */
	TConstArrayView<FVector4f> AlsoFaces;
	TConstArrayView<FVector4f> AlsoGoing;
	TConstArrayView<FVector2f> PressHas;
	TConstArrayView<FVector4f> PressDrive;
	TConstArrayView<FVector2f> Leans;
	/** And what each part was pushed with: seven numbers to each, by the parts' numbers (FSomaFluidSolver::FPush: Push, Turns and Brings). */
	TArray<double> Pushed;
	/**
	 * If it was shaped: what each lies on (which way that faces, w: how far over it), how that goes (w: how much of
	 * the particle lies so), which solid it is (with how much that bends there, as in TouchGoing) and which part of it; how
	 * thick the liquid is there (y).
	 */
	TConstArrayView<FVector4f> Lies;
	TConstArrayView<FVector4f> LiesGoing;
	TConstArrayView<FIntVector2> LiesOn;
	TConstArrayView<FVector4f> Deep;
	/** And if that was wanted back: what each is drawn as (FSomaFluidBlob and FSomaFluidLayer, laid out as SomaFluidShape.usf has them). */
	TConstArrayView<FVector4f> BlobAt;
	TConstArrayView<FVector4f> BlobWide;
	TConstArrayView<FVector4f> BlobSkew;
	TConstArrayView<FVector4f> LayerOn;
	TConstArrayView<FVector4f> LayerFaces;
	TConstArrayView<FVector4f> LayerDeep;
	/** Of the skins asked for, in the same order. */
	TArray<FSomaFluidGpuSkinSaid> SkinsSaid;
	/** The most rounds of evening out in a step of the frame, and all of its steps' together. */
	int32 MostRoundsUsed = 0;
	int32 RoundsUsed = 0;
	/** And of working out the pressure: the most in one of the two times a step, and all together. */
	int32 MostPressRoundsUsed = 0;
	int32 PressRoundsUsed = 0;
	/** How many times it had to go on in steady steps: something was shut in (FSomaFluidSolver::PressSteady). */
	int32 PressSteady = 0;
	/** How long the drawing thread took to set the work out for the chip, and how long the game stood still for it when it was taken back (s). */
	double SentIn = 0.0;
	double WaitedFor = 0.0;
	/**
	 * With FSomaFluidGpuFrame::bTimes, by the clock (s): when the game sent it, when the drawing thread took it up and when
	 * it had sent it on, when the chip was done with what it had been given before and when with this, and when the game
	 * asked for it back.
	 */
	double AskedAt = 0.0;
	double SetOutAt = 0.0;
	double SentAt = 0.0;
	double ClearAt = 0.0;
	double ThereAt = 0.0;
	double WantedAt = 0.0;
};

/** A frame's steps that have been sent to the chip: what they were given, and where what they leave comes to. */
class FSomaFluidGpuRun;

class SOMALIQUIDSHADERS_API FSomaFluidGpu
{
public:
	/** Whether the liquid can be worked out on the graphics chip here (there is one, and it takes such shaders); if not, why. */
	static bool CanRun(FString* OutWhy = nullptr);
	/**
	 * Has the plugin's programs for the graphics chip made ready there, all of them, so that the first drops do not have to wait for them. On a Mac each is only made as it is first
	 * asked for, one after another, and where the system does not have them from an earlier run that is most of a second; elsewhere it does nothing, and in all cases only once in a run.
	 * From the game thread, which goes on at once. Better called while a level is made than while it is played: the pictures of the next frames wait for it. (soma.FluidMakesReady)
	 */
	static void MakesReady();
	/**
	 * Sends a frame's steps to the graphics chip, with the shaping of the liquid and the making of its skins there, if
	 * those are asked for. From the game thread, which goes on at once. It goes to the chip with the next Goes, which has
	 * it done before what is drawn after that. Nothing: it cannot, and what was given is as it was.
	 */
	static TSharedPtr<FSomaFluidGpuRun, ESPMode::ThreadSafe> Send(FSomaFluidGpuFrame& Frame, FSomaFluidGpuSolids& Solids, FSomaFluidGpuLiquid& Liquid);
	/**
	 * Has all that was sent since the last time go to the chip, together: what several liquids want of it is worked out
	 * side by side then, in about the time of the one that takes longest (soma.FluidGpuBeside). From the game thread, once
	 * the frame's last liquid has sent its own and before the frame is drawn; Take calls it if it is asked sooner.
	 */
	static void Goes();
	/** Waits until the chip has done them, if it has not yet, and shows what they left. From the game thread; or from any, once IsDone has said yes. False: they were not done. */
	static bool Take(FSomaFluidGpuRun& Run, FSomaFluidGpuLeft& OutLeft);
	/** From the game thread: the drawing thread has sent them off by now, and IsDone may be asked from then on. */
	static bool IsSent(FSomaFluidGpuRun& Run);
	/** From any thread: the chip has done them. (No, as long as neither IsSent nor Waits has been asked.) */
	static bool IsDone(const FSomaFluidGpuRun& Run);
	/** From the game thread: waits until the chip has done them. */
	static void Waits(FSomaFluidGpuRun& Run);
	/** How long the chip itself was busy with the liquid since this was last asked (ms), and over how many frames: told by the engine's profiler, a few frames late. */
	static double TakeChipMs(int32& OutFrames);
};
