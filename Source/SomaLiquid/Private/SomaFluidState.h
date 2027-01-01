#pragma once

#include "Async/ParallelFor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "CoreMinimal.h"
#include "Engine/OverlapResult.h"
#include "Math/RandomStream.h"
#include "PhysicsEngine/BodyInstance.h"
#include "ProceduralMeshComponent.h"
#include "SomaFluidAway.h"
#include "SomaFluidCold.h"
#include "SomaFluidComponent.h"
#include "SomaFluidDrying.h"
#include "SomaFluidGpu.h"
#include "SomaFluidGround.h"
#include "SomaFluidLimbs.h"
#include "SomaFluidOrbs.h"
#include "SomaFluidPushes.h"
#include "SomaFluidRoom.h"
#include "SomaFluidSkins.h"
#include "SomaFluidSolver.h"
#include "SomaFluidSurface.h"
#include "SomaLiquidComponent.h"
#include "SomaWetMap.h"

#include <atomic>

// What a USomaFluidComponent has of the liquid while there is any. For itself, and for a class made on top of it that has bodies of its own (USomaFluidComponent::FindSkins and what follows it).

/** A skinned mesh the liquid can lie on, and how wet and sticky the liquid has left it. */
struct FSomaFluidSkinned : FSomaFluidSkin
{
	/** It is this actor's own skin, and not something that they wear. */
	bool IsSkinOf(const AActor* Of) const { return Of && Mesh.IsValid() && Mesh->GetOwner() == Of && (Owner.IsValid() ? Owner->IsSkin() : bOwn); }
	/** Nobody wears it: it is somebody's own skin, or another mesh of theirs besides, as a head is. What lies on the one goes on over the others. */
	bool IsBare() const { return Owner.IsValid() ? !Owner->IsWorn() : bOwn; }
	bool IsBareOf(const AActor* Of) const { return Of && Mesh.IsValid() && Mesh->GetOwner() == Of && IsBare(); }
	/** The tick in which it was last near where the liquid is, its bounds then (the world's space), and which body of that tick's it is of (FSomaFluidState::Bodies). */
	uint32 HereIn = 0;
	FBox BoundsWas = FBox(ForceInit);
	int32 BodyOf = INDEX_NONE;
	/** Its own number among all there have been (the tag of its clouds); and which of the clouds it was to the steps whose marks were put on it last (Mark). */
	int32 Number = INDEX_NONE;
	int32 Cloud = INDEX_NONE;
	/** The vertices liquid lay on in the last frame, which liquid on each, and a mark for each vertex that is in the list. */
	TArray<int32> Touched;
	TArray<uint8> TouchedBy;
	TArray<uint8> Marked;
	/** How wet liquid has left each of its vertices, which liquid last, and how many are wet. */
	TArray<float> Wet;
	int32 NumWet = 0;
	int32 WetBy = INDEX_NONE;
	/** Which liquid wetted each of its vertices last, and every liquid that has wetted any of them. */
	TArray<uint8> WetKind;
	TArray<uint8> Kinds;
	/** A mesh posed here (a head): how wet it was last said to be as a whole. (Its coat is SomaWetCoat's: one for the mesh, whatever wets it.) */
	float Shown = 0.f;
	/** Which liquid's look the coat has been given (a liquid drawn in the plugin's own materials). */
	int32 CoatBy = INDEX_NONE;
	/** The map of what it is wetted with, for the liquids in the plugin's own look (FSomaWetMap: made once, or found not to be possible). */
	TSharedPtr<FSomaWetMap> Map;
	bool bMapTried = false;
	/** For how long it has moved in this frame (s: USomaFluidComponent::MovedFor), asked before the rest of a gathering. */
	float MovedIn = 0.f;
	/** The body that it is part of, as that is pushed (USomaFluidComponent::LimbsOf), and which part of that each of its vertices is of (FSomaFluidPushes::Numbers). */
	TSharedPtr<FSomaFluidLimbs> Limbs;
	bool bLimbsSought = false;
	TArray<int32> PartOf;
	/**
	 * How sticky liquid has left each of its vertices: the Sticks of what wetted it last, less as it dries.
	 * Empty while nothing sticky has been on it. And each vertex's share of its surface (cm2).
	 */
	TArray<float> Tack;
	TArray<float> Area;
	/**
	 * Where on it is looked for what sticks (SomaFluidTouchesBy): some of its vertices, so few that where they lie close (hands, feet, a face) no two that face much the
	 * same way are nearer than Apart, each with the ones that it speaks for. Theirs are those in Speaks from SpeaksFrom[n] to SpeaksFrom[n + 1], itself first; and For is how much
	 * of the surface all of those have together (cm2). Worked out once, beside the game's thread: for the first few looks each of its vertices speaks for itself (Sought).
	 */
	struct FTouchesBy
	{
		static constexpr float Apart = 1.f;
		TArray<int32> At;
		TArray<float> For;
		TArray<int32> SpeaksFrom;
		TArray<int32> Speaks;
		int32 Of = 0;
	};
	FTouchesBy TouchesBy;
	struct FTouchesSought
	{
		TArray<FVector3f> At;
		TArray<uint32> Triangles;
		TArray<float> Area;
		FTouchesBy Is;
		UE::Tasks::FTask Task;
		int32 Looks = 0;
	};
	TSharedPtr<FTouchesSought, ESPMode::ThreadSafe> Sought;
	/** For each vertex, how many more looks it counts as having the liquid itself on it, and not just the film the liquid left (Stick). */
	TArray<uint8> Fresh;
	/**
	 * While it is washed (Washes): of what each of its vertices was wet with when that began, how much has gone (0 to 1); by which
	 * liquid; when it was last; and when that was last put on its map, and whether there is more of it since.
	 */
	TArray<float> Washed;
	int32 WashedBy = INDEX_NONE;
	double WashedAt = -1.e9;
	double WashPaintedAt = -1.e9;
	bool bWashDue = false;
	/** For how long what it is wet with has dried since that was last seen to (s: DryFilms). */
	float Drying = 0.f;
};

/** One section of a mesh that is drawn afresh each frame and is solid to the liquid as it is drawn (USomaFluidComponent::LiesOnTag). */
struct FSomaFluidDrawn
{
	/** How many frames back a place on it is looked at, for how it moves. */
	static constexpr int32 Back = 4;
	TWeakObjectPtr<UProceduralMeshComponent> Mesh;
	int32 Piece = 0;
	/** Its corners as they were drawn, in the mesh's own space, and the way it faces at each. */
	TArray<FVector3f> Local;
	TArray<FVector3f> LocalFaces;
	/**
	 * Its corners as they were drawn a frame ago, two frames ago and so on; where the mesh's space was in the
	 * liquid's at each; one over how long the frame was that each was drawn in; and how many of them there are.
	 */
	TArray<FVector3f> Past[Back];
	FMatrix44f SpacePast[Back];
	float OverDtPast[Back] = {};
	int32 NumPast = 0;
	/** How fast the fastest of its places was taken to move, as it was looked at last (cm/s): of those near the liquid, and of one corner in sixteen of all of it. */
	float Went = 0.f;
	/** For how long none of those has moved at all, nor the mesh itself (s); and how long that has to be for it to be a thing that stands (FSomaFluidSolids::FCloud::bStands). */
	float Stood = 0.f;
	static constexpr float Stands = 0.25f;
	/** What is known of its shape, and how often it has become another one, in corners or in triangles. */
	FSomaFluidDrawnReader Reader;
	int32 Others = 0;
	/**
	 * The number of one of its places, the same from frame to frame: of which section it is, whether it is a corner or lies between corners, since when they are
	 * counted so, and which of them it is. Another shape has other numbers for all of them, and one read anew for those between its corners: what lay on a
	 * place that had a number before that is looked for once, and not put on another. They go up in the order in which Gather goes through the places.
	 */
	static constexpr int32 MostPieces = 16, MostPlaces = 1 << 20;
	int32 PlaceOf(bool bBetween, int32 Which) const { return (Piece << 27) | (int32(bBetween) << 26) | (((bBetween ? Reader.NumReads() : Others) & 63) << 20) | Which; }
	/** Whether it is near the liquid in this tick, and the room round the drops that may come to it (NoteSkins): that of the first section of its mesh, which this is the number of. */
	bool bHere = false;
	int32 RoomOf = 0;
	FSomaFluidRoom Room;
};

/** What something is that liquid lies on, or a body: the level and all that stays where it is put, or (from the second on) a thing that goes somewhere as one. */
static constexpr uint32 SomaFluidLevel = 0, SomaFluidThings = 1000;

/** The finest grain it takes, and the coarsest (cm; ParticleSize). */
static constexpr float SomaFluidFinest = 0.05f, SomaFluidCoarsest = 6.f;
/** So far from where the liquid began (cm) no drop is put, and none that is to go so far in a second: a hundred kilometres. The solver's single precision is a whole centimetre out there, and what goes faster than that has gone wrong where it comes from. */
static constexpr double SomaFluidFarthest = 1.e7;

/** Something solid that a look round has found: a component, and of a mesh of many instances which of them (each is a body of its own; INDEX_NONE: it is no such mesh). */
struct FSomaFluidFound
{
	TWeakObjectPtr<UPrimitiveComponent> Thing;
	int32 Nth = INDEX_NONE;

	FSomaFluidFound() = default;
	explicit FSomaFluidFound(const FOverlapResult& Hit) : Thing(Hit.GetComponent())
	{
		Nth = Thing.IsValid() && Thing->IsA<UInstancedStaticMeshComponent>() ? Hit.GetItemIndex() : INDEX_NONE;
	}
	/** Where it is and how large it is, in the world. */
	FTransform Where() const
	{
		FTransform At = Thing->GetComponentTransform();
		if (const UInstancedStaticMeshComponent* Many = Nth != INDEX_NONE ? Cast<UInstancedStaticMeshComponent>(Thing.Get()) : nullptr)
		{
			Many->GetInstanceTransform(Nth, At, true);
		}
		return At;
	}
	/** Its body as physics has it: its own, or that of what it is welded to. */
	const FBodyInstance* Body(bool bWelded) const { return Thing->GetBodyInstance(NAME_None, bWelded, Nth); }
	/** How far a place is off it (cm; less than nothing: it cannot be said), and the place on it that is nearest that. */
	float Off(const FVector& At, FVector& On) const
	{
		const FBodyInstance* Its = Body(false);
		On = At;
		return Its ? Its->GetDistanceToBody(At, On) : -1.f;
	}
	friend bool operator==(const FSomaFluidFound& A, const FSomaFluidFound& B) { return A.Thing == B.Thing && A.Nth == B.Nth; }
	friend uint32 GetTypeHash(const FSomaFluidFound& Of) { return HashCombineFast(GetTypeHash(Of.Thing), GetTypeHash(Of.Nth)); }
};

/** A mesh of the level that is solid as it is drawn, as it was last read; or ground made of heights, of which only what lies about the liquid is read. */
struct FSomaFluidLevelMesh
{
	TSharedPtr<FSomaFluidSolids::FSurface, ESPMode::ThreadSafe> Surface;
	FTransform At = FTransform::Identity;
	TUniquePtr<FSomaFluidGround> Ground;
};

/** Where something solid was a frame ago. */
struct FSomaFluidMoved
{
	FTransform At = FTransform::Identity;
	uint32 Stamp = 0;
};

/** What a particle that is put in lies on from its first step on (USomaFluidComponent::AddLying). */
struct FSomaFluidLain
{
	/** Where the surface is, from the particle's middle (cm). Zero: it lies on nothing that is known. */
	FVector3f Off = FVector3f::ZeroVector;
	/** The skinned mesh whose surface that is, and the vertex of it at that place. None: only the place is known. */
	TWeakObjectPtr<const USkinnedMeshComponent> Mesh;
	int32 Vertex = INDEX_NONE;
};

/** A particle asked for while a step was being worked out beside the game: it goes in when that step is taken up. */
struct FSomaFluidPoured
{
	FVector At;
	FVector Velocity;
	int32 Liquid;
	/** How long it is still in the pipe it comes out of (s), counted from the end of that step. */
	float LeavesIn;
	/** Which orb it is of (FSomaFluidSolver::Thrown). */
	uint8 Thrown;
	/** Where it was in what it was cut out of, if it was cut out of anything (FSomaFluidSolver::CutFrom). */
	TOptional<FVector4f> CutFrom;
	/** How cold it is, and for how long it stays so (FSomaFluidSolver::Cold and Stays). */
	float Cold = 0.f;
	float Stays = 0.f;
	FSomaFluidLain Lies;
};

namespace SomaFluidFilm
{
	/** How far from the place under a particle the skin is wet with it, by the skin's vertices, and how far it is painted: in spacings. */
	constexpr float WetsTo = 3.f;
	constexpr float PaintsTo = 2.2f;
}

/** How far under a sheet that an orb has struck a body is looked for (cm). */
static constexpr float SomaFluidUnder = 3.f;

/**
 * What a liquid's particles mark on the skins they lie on (USomaFluidComponent::Mark), as far as it is found from
 * the liquid and what is solid to it alone: so it can be found on many threads, and beside the game. For each batch
 * of particles in turn: the points of a skin near the place under a particle that lies on it.
 */
struct FSomaFluidMarks
{
	struct FHit
	{
		/** Which of the clouds that were solid to it, which of the skin's vertices the point near it is of, and how wet that is from it (1: all through). */
		int32 Cloud;
		int32 Vertex;
		float Much;
		/** Which it is of all that its batch found, whether the particle covers the point, and the particle's liquid. */
		uint32 Nth : 23;
		uint32 bCovers : 1;
		uint32 Liquid : 8;
	};
	/** What came to one of the clouds, of one liquid: the last of the vertices that it reached, and whether it lies squarely on any. */
	struct FCame
	{
		int32 Cloud;
		int32 Last;
		uint8 Liquid;
		bool bSquare;
	};
	/**
	 * They are put on the skins by several threads at once (USomaFluidComponent::Mark). What becomes of a vertex is said by one of them alone, in the particles' order: each has
	 * its own share of the vertices, block by block. So many shares, however many threads there are: it all comes out the same as if one had done it.
	 */
	static constexpr int32 Shares = 4;
	static int32 ShareOf(int32 Vertex) { return (Vertex >> 7) % Shares; }
	struct FBatch
	{
		TArray<FHit> Hits[Shares];
		TArray<FCame, TInlineAllocator<4>> Came;
	};
	TArray<FBatch> Batches;
	/** What one share did to one cloud: which vertices are touched, and which liquids came to where they weren't, each with its turn (Turn); how many more are wet; and what came last. */
	struct FDone
	{
		struct FFirst
		{
			uint64 At;
			int32 Vertex;
			uint8 Liquid;
		};
		TArray<FFirst> Touched;
		TArray<TPair<uint64, uint8>, TInlineAllocator<4>> Kinds;
		int32 NumWet = 0;
		uint64 LastAt = 0;
		int32 Last = INDEX_NONE;
	};
	TArray<FDone> Done;
	static uint64 Turn(int32 Batch, uint32 Nth) { return (uint64(Batch) << 32) | Nth; }
	/** The place on a skin under each particle that lies on one, the way it faces there, and the particle's liquid. */
	struct FFoot
	{
		FVector3f At;
		FVector3f Faces;
		float Much;
		uint8 Liquid;
	};
	TArray<TArray<FFoot>> Feet;
	TArray<FIntVector> Counted;
	/** (soma.FluidRoom 2) How many particles had a point within reach that would not have been there with 1, by batch; how often the steps found one that had (FSomaFluidSolids::Sought); and all of that since it was last said. */
	TArray<int32> Misses;
	std::atomic<int32> Sought{ 0 };
	int32 Missed = 0;
	int32 Used = 0;
	/** How many particles lie on bodies, on other things, and in the air. */
	int32 OnBodies = 0;
	int32 OnThings = 0;
	int32 InAir = 0;
	/** Found, and not yet put on the skins. */
	bool bFound = false;
	void Find(const FSomaFluidSolver& Sim, const FSomaFluidSolids& Solids, uint32 Frame);
};

/** Runs of a few thousand out of so many, on as many threads as there are: Does is told which run it is, where that begins and where it ends. How many runs there are: SomaFluidRuns. */
static constexpr int32 SomaFluidRun = 2048;

inline int32 SomaFluidRuns(int32 Num, int32 Run = SomaFluidRun)
{
	return FMath::DivideAndRoundUp(Num, Run);
}

template <typename DoesType>
void SomaFluidInRuns(const TCHAR* Name, int32 Num, const DoesType& Does, int32 Run = SomaFluidRun)
{
	ParallelFor(Name, SomaFluidRuns(Num, Run), 1, [&Does, Num, Run](int32 Which) { Does(Which, Which * Run, FMath::Min((Which + 1) * Run, Num)); });
}

/**
 * Whereabouts liquid is: cubes of half a metre (larger where it lies about far and wide), and which of them have any. One box round
 * all of it says that well enough of one puddle. Of two in two rooms it holds both rooms, and all that stands in them and between
 * them: each was solid to it then, a body too that stood in the one and touched neither, and its skin was worked out for it.
 * Whether any is near a box is told at once however large that is, for each corner of the cubes knows how many before it have any.
 */
struct FSomaFluidWhere
{
	/** Round all of it, and how far from where it is it still counts as near: as far as it may go in the frame, and reach from there. */
	FBox3f Round = FBox3f(ForceInit);
	float Near = 0.f;
	FVector3f Low = FVector3f::ZeroVector;
	float Cell = 50.f;
	float Over = 0.02f;
	FIntVector Num = FIntVector::ZeroValue;
	TArray<uint8> Has;
	TArray<int32> Before;

	/** Finds it: of the liquid's particles, and of boxes that more of it is about to be in. */
	void Find(const TArray<FVector3f>& At, const TArray<FBox3f>& Also);
	int32 CellOf(float Place, int32 Axis) const
	{
		// (one before the first, and one past the last, for all that is further off)
		return FMath::FloorToInt32(FMath::Clamp((Place - Low[Axis]) * Over, -1.f, float(Num[Axis])));
	}
	/** How many cubes with any there are from one (each axis: from this on) to another (up to before this). */
	int32 Count(const FIntVector& From, const FIntVector& To) const
	{
		const int32 Row = Num.X + 1, Layer = Row * (Num.Y + 1);
		const int32 X0 = From.X, X1 = To.X, Y0 = From.Y * Row, Y1 = To.Y * Row, Z0 = From.Z * Layer, Z1 = To.Z * Layer;
		return (Before[Z1 + Y1 + X1] - Before[Z1 + Y1 + X0] - Before[Z1 + Y0 + X1] + Before[Z1 + Y0 + X0]) - (Before[Z0 + Y1 + X1] - Before[Z0 + Y1 + X0] - Before[Z0 + Y0 + X1] + Before[Z0 + Y0 + X0]);
	}
	/** Whether any of it is near a box (its places are the solver's), give or take a cube. */
	bool IsNear(const FBox3f& Box) const
	{
		FIntVector From, To;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			From[Axis] = FMath::Max(CellOf(Box.Min[Axis] - Near, Axis), 0);
			To[Axis] = FMath::Min(CellOf(Box.Max[Axis] + Near, Axis), Num[Axis] - 1) + 1;
			if (To[Axis] <= From[Axis])
			{
				return false;
			}
		}
		return Count(From, To) > 0;
	}
	/** Boxes that hold all of it with what is near it, a dozen at the most: one, but where a good deal of room without any lies between, that is left out. */
	void Boxes(TArray<FBox3f>& Out) const;
};

struct FSomaFluidState
{
	FSomaFluidSolver Solver;
	/**
	 * What is solid to the liquid, as it was found last, and as it was found the time before. While steps are on the
	 * graphics chip, what is solid to the next ones is found already (bGatheredSince): what those steps leave says
	 * what it touches by the solids that were found before (SolidsOfStep).
	 */
	FSomaFluidSolids Solids;
	FSomaFluidSolids SolidsWere;
	bool bGatheredSince = false;
	const FSomaFluidSolids& SolidsOfStep() const { return bGatheredSince ? SolidsWere : Solids; }
	/**
	 * What is solid to the next steps is being sorted and packed for the chip on another thread (USomaFluidComponent::SortsBeside), and how long that took (s). SolidsReady has it done: to be
	 * asked before Solids itself is read or changed. (SolidsOfStep is not Solids then.)
	 */
	UE::Tasks::TTask<double> Sorting;
	void SolidsReady();
	/**
	 * Skins near the liquid that nobody waits for here: the liquid goes by the last frame's, and this frame's is for the picture. They are noted (USomaFluidComponent::NoteSkins) and begun when
	 * every liquid has gathered what is solid to it (bBeginsLater): that wants all cores, and is what the game's thread waits for.
	 */
	bool bBeginsLater = false;
	TArray<const FSomaFluidSkin*> SkinsToBegin;
	void BeginsSkins();
	~FSomaFluidState() { SolidsReady(); }
	/** Whereabouts it is, as what is solid to it was last gathered; and the boxes that the level is asked about for that. */
	FSomaFluidWhere Whereabouts;
	TArray<FBox3f> Boxes;
	/** The ticks each of them was found in, and those before them (none: 0). Where the skins were in those ticks is known by them (FSomaFluidSkin::PoseIn). */
	uint32 SolidsIn = 0;
	uint32 SolidsWereIn = 0;
	uint32 SolidsThenIn = 0;
	uint32 TickOfStep() const { return bGatheredSince ? SolidsWereIn : SolidsIn; }
	/** What one gathering of that goes by, from its first part to its last (USomaFluidComponent::Gather): how much time it is for (s), and the box round all that may come near the liquid. */
	float GatherDt = 0.f;
	FBox3f GatherRound = FBox3f(ForceInit);
	/**
	 * Another liquid's tick has begun this one's own already, and found what is solid to it along with its own (USomaFluidComponent::GathersTogether): its own goes on from there,
	 * whenever it comes. How much was waiting to come in then (Poured): what has been told since goes in the next time. And what was about (SomaFluidAway.h).
	 */
	bool bGathered = false;
	int32 PouredThen = 0;
	/** How much liquid there was when it was found which points of a skin lie near each particle (Marks). */
	int32 MarkedOf = 0;
	FSomaFluidAbout About;
	/** Somebody or something whose skinned meshes are near where the liquid is (Whereabouts). */
	struct FBody
	{
		const AActor* Whose = nullptr;
		/** Those (of Skinned), and a box that all of them are well within, now and a tick ago. */
		TArray<int32> Skins;
		FBox3f Box = FBox3f(ForceInit);
		/** The particles that may come to it (none, nor any that is poured: bComes is false), and the room round those: only what comes into that is looked at (soma.FluidRoom). */
		TArray<int32> Those;
		bool bComes = false;
		FSomaFluidRoom Room;
		/** Those of its skins that are looked at for it, and a box that all of them are within. */
		TArray<FSomaFluidSkin*> Here;
		FBox3f Within = FBox3f(ForceInit);
		/** Liquid lies nearly all over it: for so many ticks more all of its skins are looked at, without asking which parts could be left out. Whom that was found of, and with how many particles near. */
		int32 AllFor = 0;
		const AActor* AllOf = nullptr;
		int32 AllThose = 0;
	};
	TArray<FBody> Bodies;
	int32 NumBodies = 0;
	TArray<float> Struck;
	/** The drops that may come to a drawn surface (NoteSkins, for one after the other). */
	TArray<int32> DrawnThose;
	/** With soma.FluidRoom 0 and 2, instead: the box round all of the liquid. */
	FSomaFluidRoom RoomWhole;
	/** How many skinned meshes have been given a number (FSomaFluidSkinned::Number). */
	int32 Numbers = 0;
	/** Where the solver's space is in the world. */
	FVector Origin = FVector::ZeroVector;
	bool bHasOrigin = false;
	TArray<float> Thick;
	/** The names that a liquid has been asked for under with other numbers than it had (AddLiquidOf): each is said in the log once. */
	TSet<FName> Retold;
	/**
	 * For drawing all of it as one body: which liquid each of the looks told apart is, how much of each look there is in
	 * each liquid (FSomaFluidSurface::MostLooks numbers to a liquid), which liquids lie between which two (the two, and how
	 * far, in thirty-seconds), and whether the looks have changed since they were last handed to what draws them.
	 */
	TArray<int32> LookOf;
	TArray<float> LookShares;
	TArray<FIntVector> Between;
	/** Of each liquid: of which it is some that is told from the rest (AddApart); INDEX_NONE: it is one by itself; Free: its number was such a one's, and is nobody's now. And those that are to be the rest's again as soon as no steps are being worked out. */
	static constexpr int32 Free = -2;
	TArray<int32> ApartOf;
	TArray<int32> Rejoins;
	bool IsApart(int32 Liquid) const { return ApartOf.IsValidIndex(Liquid) && ApartOf[Liquid] != INDEX_NONE; }
	/** Of each liquid: whether something solid has melted into it, so that its skin is to say where each point of it was in that (USomaFluidComponent::PourCut). 2: and what of it is in something else that is solid has still to be left out. */
	TArray<uint8> CutOut;
	int32 LeavesOut();
	bool bLooksNew = true;
	bool bWasAsOne = false;
	/** The pool in a floor that its liquid is seen before, as the materials are told of it (USomaFluidComponent::SetSeenBefore): the middle of its surface, and which way its length and its width go, each divided by half of itself. All 0: none. */
	FLinearColor BeforeAt = FLinearColor(0.f, 0.f, 0.f, 0.f);
	FLinearColor BeforeAlong = FLinearColor(0.f, 0.f, 0.f, 0.f);
	FLinearColor BeforeAcross = FLinearColor(0.f, 0.f, 0.f, 0.f);
	void TellsBefore(UMaterialInterface* To) const;
	/** How often those shares have been made. */
	uint32 LooksMade = 0;
	TArray<FSomaFluidSkinned> Skinned;
	TArray<FSomaFluidDrawn> Drawn;
	/** Of what is drawn and solid to the liquid: its points near the liquid this frame, and the fastest of them since it was last said, as drawn and as taken (cm/s). */
	int32 DrawnPoints = 0;
	/** How many more there were that lay under others (USomaFluidComponent::GetUnder), and how many of the vertices of skins. */
	int32 DrawnUnder = 0;
	int32 SkinsUnder = 0;
	/** What one lot of a drawn surface's places has near the liquid, and how fast the fastest of those was drawn to move, and was taken to (squared). */
	struct FDrawnLot
	{
		TArray<FVector3f> At;
		TArray<FVector3f> Faces;
		TArray<FVector3f> Going;
		TArray<int32> From;
		TArray<uint8> Missed;
		int32 Under = 0;
		float Came = 0.f;
		float Took = 0.f;
		void Begins()
		{
			At.Reset();
			Faces.Reset();
			Going.Reset();
			From.Reset();
			Missed.Reset();
			Under = 0;
			Came = Took = 0.f;
		}
	};
	TArray<FDrawnLot> DrawnLots;
	/** Whether a drawn surface is solid to the liquid at all just now. */
	static bool IsSolid(const FSomaFluidDrawn& Each, bool bLiesOnDrawn)
	{
		const UProceduralMeshComponent* Mesh = Each.Mesh.Get();
		return bLiesOnDrawn && Mesh && Mesh->IsRegistered() && Mesh->GetVisibleFlag();
	}
	float DrawnCame = 0.f;
	float DrawnTook = 0.f;
	TArray<TWeakObjectPtr<USomaLiquidComponent>> Pools;
	/** Actors whose skin the liquid lies on, and what those are attached to: it goes by their skin, not by their collision. */
	TSet<TWeakObjectPtr<const AActor>> Bodied;
	/**
	 * Bodies that have been carried through time their physics lost since the liquid last looked at its solids
	 * (USomaFluidComponent::Carried): whose, and by what in all (the world's space: what was at T is at T * By).
	 */
	TArray<TPair<TWeakObjectPtr<const AActor>, FTransform>> Jumps;
	/** How long the game's frame was (seconds): the liquid's own covers a tenth of a second of it at most. */
	float FrameSeconds = 0.f;
	/** The farthest a body was so carried in the last frame (cm). */
	float JumpedLast = 0.f;
	TMap<uint64, FSomaFluidMoved> Movers;
	TMap<FSomaFluidFound, FSomaFluidLevelMesh> LevelMeshes;
	TSet<FSomaFluidFound> Seen;
	uint32 Stamp = 1;
	double FoundAt = -1.e9;
	/** A thick coat is still to be laid out on a skin that is known (PreparesCoats). */
	bool bCoatsToCome = false;
	TArray<TArray<FTransform>> BlobAt;
	TArray<int32> Shown;
	/**
	 * Of each liquid: how much of it there is, whether its skin is made anew in this frame (if not, it keeps the one it has:
	 * nobody sees it), and since when it has been in what a player sees (the world's time; less than nothing: it is not).
	 */
	TArray<int32> NumOf;
	TArray<uint8> WantsSkin;
	TArray<double> InViewSince;
	/** How many skins were made and how many left out since it was last said. */
	int32 SkinsMade = 0;
	int32 SkinsLeft = 0;
	/** The skin of each liquid, and whether one is drawn of it now. */
	TArray<FSomaFluidSurface> Skin;
	/** Said once: that there is no graphics chip to work it out. */
	bool bSaidWhyNot = false;
	/** Whether steps are on the graphics chip whose outcome is still to be taken up; and how much time they were to cover (s). */
	bool bStepAsked = false;
	float DtAsked = 0.f;
	/** Asked for while a step was being worked out, and put in when it is taken up. And as the liquid was when that step was handed over: how many particles, how much of it loose (cm3). */
	TArray<FSomaFluidPoured> Poured;
	/** How many more of those there may be than there is room for just now: as many go when they come in (MakeRoomFor). */
	int32 RoomToCome = 0;
	/** Whether any has come in since room was last made; and when that last was. */
	bool bCameIn = false;
	double CameInAt = -1.e9;
	/** The orbs that are about (Throw); the mark of the one whose particles are being put in just now (0: they are of none); and what is to be told of them at the end of the tick. */
	FSomaFluidOrbs Orbs;
	uint8 Throwing = 0;
	/** Where what is being put in just now was in what it is cut out of (PourCut; not set: it is cut out of nothing). */
	TOptional<FVector4f> Cutting;
	/** How cold what is being put in just now is, and for how long it stays so (FSomaFluidSolver::Cold and Stays; AddFrozen). */
	float PutsCold = 0.f;
	float PutsStays = 0.f;
	/** And what it lies on (AddLying). */
	FSomaFluidLain PutsOn;
	TArray<FSomaOrbStruck> OrbsStruck;
	TArray<FSomaOrbStruck> OrbsBurst;
	/** USomaFluidComponent::GetClock. */
	double Clock = 0.0;
	int32 CountAsked = 0;
	float LooseAsked = 0.f;
	/** Since it last said, by the engine's own count (ms, summed over the frames): the game's thread, the drawing thread, the graphics card. */
	double ThreadMs[3] = { 0.0, 0.0, 0.0 };
	/** What the particles mark on skin. */
	FSomaFluidMarks Marks;
	/** Who has been pushed by it (bPushes), and what is to be told of that at the end of the tick. */
	FSomaFluidPushes Pushes;
	TArray<FSomaLiquidPush> Pushed;
	/** What the cold does to it (USomaFluidComponent::Chill). */
	FSomaFluidCold Cold;
	/** Since it last said: how many frames' steps were taken up from the chip, and how long the game waited for them (ms). */
	int32 StepsCame = 0;
	double WaitedMs = 0.0;
	/** What wets the maps, a few of them in turn: the drawing thread has the last one still. */
	TSharedPtr<FSomaWetFeet, ESPMode::ThreadSafe> WetFeet[4];
	/** A count of frames. */
	uint32 Frame = 0;
	TArray<uint8> Skinned0;
	/** The skins that the graphics chip makes, by liquid (soma.FluidGpu); which of them were asked for with the last steps; and a box round each liquid's particles then. */
	TArray<TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe>> ChipSkin;
	TArray<uint8> ChipAsked;
	bool bChipSkins = false;
	int32 SkinTriangles = 0;
	int32 SkinBlocks = 0;
	/** How often the chip's skins were given more room since the trace last said so, and how many of those had been drawn short of it. */
	int32 ChipMended = 0;
	int32 ChipShort = 0;
	int32 OnBodies = 0;
	int32 OnThings = 0;
	int32 InAir = 0;
	int32 IntoPools = 0;
	int32 ForRoom = 0;
	int32 FellOut = 0;
	/** Whether it has been said that some has. */
	bool bSaidFell = false;
	bool bSaidWild = false;
	/** Said once: that there is no room for another liquid. */
	bool bSaidFull = false;
	/** How many plunged in the last frame: fell as fast as liquid goes (DeepestFall). */
	int32 Plunged = 0;
	/**
	 * What of it is drying up (Dry, DriesIn, MakeRoom), and how many have. And for how long the drops of a liquid whose film dries have (FSomaLiquid::FilmDriesIn),
	 * since that was last seen to (s: DryFilms), and what chance decides by which of them goes when.
	 */
	FSomaFluidDrying Drying;
	int32 Dried = 0;
	float DropsDryFor = 0.f;
	FRandomStream Dries{ 1 };
	/** The drains: boxes that take what comes into them out of the world (AddDrain), and how many particles have gone down them. And the basins, in which it is to stay (AddBasin). */
	struct FPlace
	{
		FVector Middle;
		FVector Half;
		double Sin;
		double Cos;
		int32 Number;

		bool Has(const FVector& At) const
		{
			const FVector Off = At - Middle;
			return FMath::Abs(Off.Z) <= Half.Z && FMath::Abs(Off.X * Cos + Off.Y * Sin) <= Half.X && FMath::Abs(Off.Y * Cos - Off.X * Sin) <= Half.Y;
		}
	};
	TArray<FPlace> Drains;
	TArray<FPlace> Basins;
	int32 DrainsMade = 0;
	int32 IntoDrains = 0;
	bool InBasin(const FVector3f& At) const
	{
		return Basins.Num() > 0 && Basins.ContainsByPredicate([Is = FVector(At) + Origin](const FPlace& Each) { return Each.Has(Is); });
	}
	/** What of it is put away (bRestsUnseen); where some was put in since the last tick, and who is to find it awake (Wake) and since when; and how many drains there had been. */
	FSomaFluidAway Away;
	TArray<FBox> PutIn;
	TArray<TPair<FBox, double>> Wanted;
	int32 DrainsThen = 0;
	double DriedAt = 0.0;
	/** Where the middle of each that the liquid is awake for was when that was last looked at, and when. */
	TMap<TWeakObjectPtr<const UPrimitiveComponent>, FVector> NearWas;
	double NearAt = -1.e9;
	/**
	 * Of each piece that lies still and is drawn as it lies (bRestsSeen): its number there, and the skin of each liquid in it. The graphics chip makes a skin twice: at first with as much
	 * room as that of all of the liquid took, for it is a part of that; and once it has said how much this one takes, in no more than that.
	 */
	struct FRested
	{
		struct FSkin
		{
			int32 Kind = 0;
			/** Which of Rested draws it (none yet); and what it is, if the chip made it, and how much of that it takes, as far as it has said so. */
			int32 By = INDEX_NONE;
			TSharedPtr<FSomaFluidGpuSkin, ESPMode::ThreadSafe> Is;
			FSomaFluidGpuSkinSaid Takes;
			/** That is there for it to be made in, and nothing has been yet. */
			bool bFresh = false;
		};
		TArray<FSkin, TInlineAllocator<2>> Skins;
		int32 Number = 0;
		/** Drawn as one body with other liquids: and how much of each look there was in each liquid when it was made, and how often that had been worked out when it was last compared. */
		bool bAsOne = false;
		/** Whether it was made for somebody to see (SomaFluidShows). */
		bool bShown = false;
		TArray<float> Shares;
		uint32 LooksMade = 0;
		/** It is to be made (again); the tick in which the chip was asked for it, if it has not been heard since; and whether it is in no more room than it takes. */
		bool bMakes = true;
		uint32 AskedIn = 0;
		bool bFits = false;
		bool bThere = false;
	};
	TArray<FRested> RestedOf;
	/** What the skin of each liquid took when the chip last said so; and what those of the pieces took that have come back in this tick. */
	TArray<FSomaFluidGpuSkinSaid> SkinTakes;
	TArray<FSomaFluidGpuSkinSaid> SkinComes;
	bool HasAny() const { return Solver.Num() > 0 || Away.Num() > 0; }
	/** How many more there may be that are worked out than MostParticles lets there be, since they were at rest until something came to them (MostAtRest). */
	int32 Woken = 0;
	/** What pulls on some of it (AddPull), in the world; how much of what it holds is to go (cm3); and what it held when it was last looked. */
	struct FPull
	{
		FSomaFluidPull Is;
		int32 Number = 0;
		float Takes = 0.f;
		float Has = 0.f;
		FVector Middle = FVector::ZeroVector;
		FVector Going = FVector::ZeroVector;
		/** One toward the middle of what it holds: it has had its first steps since it was put where it is, and goes along with that by itself. */
		bool bGoesAlong = false;
	};
	TArray<FPull> Pulls;
	/** Which of them each of those is that the last steps were given (Solver.Pulls): one may have come or gone since. */
	TArray<int32> PullsOfStep;
	int32 NumPoints = 0;
	/** Since it last said: how many skinned meshes there were near where the liquid is, frame by frame, and how many of those were asked for their skin. */
	int32 SkinsHere = 0;
	int32 SkinsAsked = 0;
	/** (soma.FluidRoom 2) And how far out of where it was reckoned to be (cm) the furthest place was that is near the liquid, of what 1 would not have looked at (less than nothing: there was none). */
	float SkinsMissed = -1.f;
	/** (soma.FluidSkinWaits 2) How far off the skins were that it has gone by. */
	FSomaFluidOff SkinsOff;
	/** For soma.FluidTrace: what each part of the work took since it was last said (finding what is solid, the steps, the drawing), and over how many frames. */
	double PartMs[3] = { 0.0, 0.0, 0.0 };
	/** Of the steps' time: the solver's own, what marks and wets after it, and the shaping for the skin (ms since last said). */
	double StepMs[3] = { 0.0, 0.0, 0.0 };
	/** Of the marking and wetting: marking the skin, telling the grip, sticking, telling the eyes, showing the wet (ms since last said). */
	double MarkMs[6] = {};
	/** By the clock: when it was last ticked, and how long the whole frames since it last said took, all that the game does in them (ms), and how many they were. */
	double TickedAt = 0.0;
	double WholeMs = 0.0;
	int32 WholeFrames = 0;
	/** How long the bodies took to work out their skin when asked for it here, since it was last said. */
	double SkinMs = 0.0;
	double SkinMsFrame = 0.0;
	double Most = 0.0;
	double SaidAt = 0.0;
	int32 Frames = 0;
	/** Who is washed, and how, since the last tick (USomaFluidComponent::WashOff); and what chance decides by which grain of what lies on them goes when. */
	TArray<TPair<TWeakObjectPtr<const AActor>, FSomaLiquidWash>> Washing;
	/** Whose film goes from where, since the last tick (TakeFilm): off which mesh, from which of its vertices how much of it, and of which liquids. */
	struct FTaking
	{
		TWeakObjectPtr<const USkinnedMeshComponent> On;
		TArray<TPair<int32, float>> From;
		TArray<FName> Names;
	};
	TArray<FTaking> Taking;
	/** On whom what lies there loose dries up (DryOn): of which liquids, how much of that with the next tick, and when that was told last. And how much of what was as fresh as Fresh lay there then (cm3). */
	struct FDryOn
	{
		TWeakObjectPtr<const AActor> Of;
		TArray<FName> Names;
		float Share = 0.f;
		float Fresh = 0.f;
		double Told = 0.0;
		bool bNow = false;
		float Was = 0.f;
	};
	TArray<FDryOn> DryOn;
	FRandomStream Rinses{ 7 };
	/** A count of this component's ticks. */
	uint32 Ticks = 1;
};

/** Waits until no step of it is being worked out any more, and takes up what that came to. */
SOMALIQUID_API void SomaFluidSettled(FSomaFluidState& Is);
/** How a liquid itself looks: as described, and where it thins out to nothing over what it lies on as the film does that it leaves there. */
FSomaLiquidLook SomaFluidLookOf(const FSomaLiquid& Liquid);
/** How large a cell of the skin's grid is (cm), for a component that says so much of it, with its particles so far apart. */
float SomaFluidCellOf(float SkinCell, float Spacing);
/** A skin as the renderer takes it: its corners, and what its material wants at each. */
void SomaFluidSkinMesh(const FSomaFluidSurface& Surface, FSomaFluidSurfaceMesh& Mesh);
/** Takes away what shows a mesh wet. bButShared: not what another has wetted it with that looks the same (FSomaWetMap::Dry). */
SOMALIQUID_API void SomaFluidUnwet(FSomaFluidSkinned& Each, const void* Who, bool bButShared = false);
/** What is solid of a body as physics has it: its boxes, balls, capsules and hulls. */
SOMALIQUID_API void SomaFluidShapesOf(const FKAggregateGeom& Geom, const FTransform& At, const FVector& Scale3D, const FVector& Origin, const FVector& Linear, const FVector& Angular, FSomaFluidSolids& Into);
/** Each vertex's share of the surface of its mesh (FSomaFluidSkinned::Area), if that isn't known yet. */
SOMALIQUID_API void SomaFluidAreas(FSomaFluidSkinned& Each, TConstArrayView<FVector3f> At);

/** Where on it is looked for what sticks (FSomaFluidSkinned::TouchesBy), if that isn't known yet. */
SOMALIQUID_API void SomaFluidTouchesBy(FSomaFluidSkinned& Each, TConstArrayView<FVector3f> At);
