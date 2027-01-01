#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "SomaFluidSkinSource.h"
#include "SomaFluidSolver.h"
#include "SomaOwnMesh.h"
#include "SomaSkinRuns.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"

class FSomaFluidRoom;
class USkinnedAsset;
class USkinnedMeshComponent;

/** A place on a surface between its vertices: three of them and the share of each. */
struct FSomaFluidSample
{
	int32 A = 0;
	int32 B = 0;
	int32 C = 0;
	float ShareA = 0.f;
	float ShareB = 0.f;
	float ShareC = 0.f;
};

/** Places on a surface between its vertices, wherever those lie further apart than Apart: so that no place on it is far from a point that speaks for it. */
void SomaFluidMakeSamples(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Apart, TArray<FSomaFluidSample>& Out);

/**
 * Which of the places of a surface (its vertices, and after them Samples) speak for it to the liquid (1; FSomaFluidSolids::FCloud::Speaks): so few of them that no two
 * that face much the same way are nearer to each other than Apart, and so many that every other has one of them so near that faces much as it does. Nothing: all of them.
 */
void SomaFluidSpeakers(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, TConstArrayView<FSomaFluidSample> Samples, float Apart, TArray<uint8>& Out);

/** What there is to know of the shape of a drawn surface, so that it can be solid to the liquid. */
struct FSomaFluidDrawnShape
{
	/** Which of its corners speak for it (SomaFluidSpeakers), and which of the places between those, where they lie far apart. */
	TArray<int32> Speaking;
	TArray<FSomaFluidSample> Samples;
	/** How many places there are between its corners, those included that do not speak; and the longest side of any of its triangles (cm). */
	int32 Between = 0;
	float Longest = 0.f;
	/** Some of its triangles' sides, a thousand spread over all of it, and how long each was squared: by those it shows that it has another shape by now (HasChanged). */
	struct FSide
	{
		int32 A;
		int32 B;
		float LongSquared;
	};
	TArray<FSide> Sides;

	/** Reads all that from where its corners are and which three make each triangle. Covers: how far a point speaks for the surface round it (cm); Speaks: how near another that does one that speaks may be, as a share of that. On any thread. */
	void Reads(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks);
	/** All of its so many corners speak for it, for now. */
	void AllSpeak(int32 Corners);
	/** Whether so much of it has drawn apart that there are gaps between what speaks for it, or drawn together that far more than need do. */
	void HasChanged(TConstArrayView<FVector3f> At, float Covers, bool& bApart, bool& bTogether) const;
};

/**
 * Keeps up what is known of a drawn surface's shape as that changes: a cloth that is unrolled lies all in one place at first, and sinks onto what is under it. To read one of
 * thirty thousand corners takes milliseconds, so a large one is read beside the game's thread, and taken up a fixed number of the liquid's ticks later, however long it has been
 * done: the liquid does the same on every machine.
 */
class FSomaFluidDrawnReader
{
public:
	/** A large one is read beside the game's thread: from so many corners on, for so many ticks. What has changed is read again after so many at the soonest. */
	static constexpr int32 Large = 4000, Takes = 3, Again = 10;

	const FSomaFluidDrawnShape& Shape() const { return Is; }
	/** Whether it has been read, or is being read. */
	bool IsKnown() const { return Corners > 0 || Coming.IsValid(); }
	/** How often it has been read so far. */
	int32 NumReads() const { return Reads; }
	/** The liquid is on its way to a large one: it is read, and is known by the time that the liquid is there. */
	void Comes(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks, uint32 Tick);
	/** In this tick it lies so. True if it is another surface than it was, in corners or in triangles; bRead: it has just been read for the first time. */
	bool Keeps(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks, uint32 Tick, bool& bRead);

private:
	struct FComing
	{
		TArray<FVector3f> At;
		TArray<uint32> Triangles;
		FSomaFluidDrawnShape Shape;
		UE::Tasks::FTask Task;
	};
	void Begins(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks, uint32 Tick, bool bAside);

	FSomaFluidDrawnShape Is;
	/** Of what surface that is: so many corners, so many of its triangles' and by which share. 0: none has been read. */
	int32 Corners = 0;
	int32 Indices = 0;
	float SpeaksWas = 0.f;
	TSharedPtr<FComing, ESPMode::ThreadSafe> Coming;
	/** The ticks in which it is taken up, in which it was last read, and in which it last was another surface. */
	uint32 TakenIn = 0;
	uint32 ReadIn = 0;
	uint32 OtherIn = 0;
	int32 Reads = 0;
	bool bHasChanged = false;
};

/** What is read of a skin before the liquid can lie on it: places between its vertices, where those lie far apart; which of all of them speak for it (nothing: all); and all of them in runs. */
struct FSomaFluidLearnt
{
	TArray<FSomaFluidSample> Samples;
	TArray<uint8> Speaks;
	FSomaSkinRuns Runs;
	/** Which vertices each of those runs goes by, one run after the other: CornersFrom says where each begins, and where the last ends. */
	TArray<int32> Corners;
	TArray<int32> CornersFrom;
	/** Of a mesh as it was made, held as Moves has it (FSomaFluidPose; none: as it was made). Apart, Close: as FSomaFluidSkin::Learns has them, but in the mesh's own measure. */
	void Reads(const FSomaFluidSkinRest& Rest, TConstArrayView<FMatrix44f> Moves, const TArray<uint32>& Triangles, float Apart, float Close);
};

/** Where a skin was in one of the liquid's ticks, by what moves it; and where its vertices were, if they were asked for. */
struct FSomaFluidPose
{
	/** Which tick of the liquid's (none: 0), and which frame of the engine's that was. */
	uint32 Tick = 0;
	uint64 Frame = 0;
	/** From the space its vertices are given in to the solver's. */
	FMatrix44f Space = FMatrix44f::Identity;
	/** What takes a vertex as made to where each of its movers had it (FSomaFluidSkinRest). None: it cannot be told. */
	TArray<FMatrix44f> Moves;
	/** A box round what the movers make of each of its runs, in the solver's space, and one round all of those. None: any of it may be anywhere. */
	TArray<FBox3f> Rooms;
	FBox3f Round = FBox3f(ForceInit);
	/** How far out of those boxes its places are reckoned with (cm): as the skin's own Strays has it, or less where the boxes go by where the runs hang (FSomaFluidSkin::Hangs). bHangs: they do. */
	float Strays = 0.f;
	bool bHangs = false;
	/** Its vertices. None: they were not asked for, or it is posed here (by Moves alone). */
	FSomaFluidSkinFrame Skin;
	/**
	 * If those are of an earlier frame than this pose (nobody waits for this pose's own), what each of its movers did to it then, what it does to it now, and
	 * how it has turned since what it moves: by those each vertex is taken along from there to here. None: the vertices are of this pose.
	 */
	struct FTakes
	{
		FMatrix44f Was;
		FMatrix44f Is;
		FMatrix44f Turned;
	};
	TArray<FTakes> Takes;
	/** Whether its vertices are of a frame that does not follow on from the one before it. */
	bool IsAnew() const { return Skin.IsValid() && Takes.Num() == 0 && Skin.bResetHistory; }
	/**
	 * Its vertices in the solver's space, and which way its surface faces at each: those that somebody has looked at, each worked out once
	 * (FSomaFluidSkin::Wants and Lays). Laid: whether one is there, or is wanted there.
	 */
	enum : uint8 { NotLaid = 0, IsWanted = 1, IsLaid = 2 };
	TArray<uint8> Laid;
	TArray<FVector3f> At;
	TArray<FVector3f> Faces;
	/** How long its movement since the tick before took (s). */
	float Took = 0.f;
	/** Besides moving it has been carried since the tick before, all of a piece: by this. And (bJumped) what of the liquid lay on it was put there with it (FSomaFluidSolids::FCloud::bJumped). */
	bool bCarried = false;
	bool bJumped = false;
	FMatrix44f Jump = FMatrix44f::Identity;
	FQuat4f JumpTurn = FQuat4f::Identity;
};

/**
 * A skinned mesh that the liquid can lie on: a body's skin, something a body wears, or a mesh that is posed here (a head).
 *
 * What of it is near the liquid is found without having it worked out, which is what costs: for a body with much on it the game's
 * own thread would stand still for that, in the middle of its frame. It is noted each tick where its bones are (Notes). From that is
 * told about where each run of its places is (FSomaSkinRuns), and so which of them the liquid may come to (Picks). Only if there are any
 * are its vertices asked for (Asks), and only those runs' are looked at (SomaFluidLooks).
 */
struct FSomaFluidSkin : FSomaOwnMesh
{
	TWeakObjectPtr<USkinnedMeshComponent> Mesh;
	/** What that drew as it was read. A game may give it something else to draw (another garment, another face): then none of this holds any more, and it has to be read again. */
	TObjectKey<USkinnedAsset> Drew;
	/** Of a component that draws something: takes it, to be read. */
	SOMALIQUID_API void Of(USkinnedMeshComponent& From);
	/** Whether its component is still there and draws something else by now. */
	bool HasChanged() const;
	/** What whoever has brought it knows of it (none: the liquid found it itself). Its vertices are as somebody else works them out (a body's skin, what a body wears); or (bOwn) it is posed here. */
	TSharedPtr<FSomaFluidSkinOwner> Owner;
	bool bOwn = false;
	/** The mesh whose space the vertices are given in. */
	TWeakObjectPtr<USkinnedMeshComponent> SpaceOf;
	/** (Triangles are those of whichever mesh it is; the rest of FSomaOwnMesh is only for one that is posed here.) */
	TArray<FTransform> Posed;
	/** What of it goes with each of its bones, as the mesh is made (LowestNow finds it). */
	TArray<FBox3f> HeldBy;
	/** From where its bones have it as the mesh is made to where each had it when VerticesNow was last asked; and from there to the place that it was asked from. */
	TArray<FMatrix44f> MovedBy;
	FMatrix44f MovedTo = FMatrix44f::Identity;
	/** Posed here by a mesh whose pose it does not follow (a head set to pose itself goes by the body's mesh still): that mesh, and which of its bones each bone of this one is. */
	TWeakObjectPtr<const USkinnedMeshComponent> LedBy;
	TArray<int32> LedMap;

	/** How many vertices it has (none: not known, for it has not been worked out for the liquid yet); places between them, where they lie far apart; and all of those in runs. And what worked it out then. */
	int32 NumVerts = 0;
	TWeakPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> LearntFrom;
	TArray<FSomaFluidSample> Samples;
	/** Which of its places speak for it (SomaFluidSpeakers; nothing: all). Of those between its vertices, only such as do are there (soma.FluidBetween). */
	TArray<uint8> Speaks;
	FSomaSkinRuns Runs;
	int32 NumPlaces() const { return NumVerts + Samples.Num(); }
	/** The vertices that the places of each run go by: its own, and the corners of those between. Where each run's begin among them, and where the last ends. */
	TArray<int32> Corners;
	TArray<int32> CornersFrom;
	/**
	 * How far (cm) out of its run's box a place is reckoned with: flesh that swings, skin that is pressed in, cloth that is kept off that.
	 * By how far any was that has been looked at.
	 */
	float Strays = 0.f;
	/**
	 * Cloth that swings strays by tens of centimetres from where its bones have it. With all of it reckoned with that far on every side, nearly the whole of a wide piece was near a few
	 * drops. So of what strays by more than Loose (cm) it is noted, each time that it is looked at, where each of its runs hangs: how much further than its bones' box that goes on each side
	 * (HungBy: from the one's least corner to the other's, and from most to most), and by how much that has changed since the tick before (HungOn, cm). Its next poses have their boxes there.
	 */
	static constexpr float Loose = 8.f;
	/** For so many ticks after it was last looked at that is gone by, with more room each time. */
	static constexpr uint32 HangsFor = 8;
	TArray<FBox3f> HungBy;
	TArray<float> HungOn;
	uint32 HungIn = 0;
	/** The boxes that its bones make of its runs in the last pose (Loose); and how far out of the boxes where they hang a place has been of late (cm), as Strays. */
	TArray<FBox3f> ByBones;
	float StraysHung = 2.f;

	/** Its last poses, and which of them is the last (Notes); and which of its runs the liquid may come to in that. */
	FSomaFluidPose Poses[3];
	int32 Latest = 0;
	TArray<int32> Near;
	/** (soma.FluidRoom 2: which of its runs those would be with 1) */
	TBitArray<> Picked;
	/** Which of its vertices something else that is solid to the liquid lies close over in this tick (1; none: none of them): those, and the places between three of them, are no solid themselves. */
	TArray<uint8> Under;
	bool IsUnder(int32 Place) const
	{
		if (Under.Num() == 0 || Place < NumVerts)
		{
			return Under.Num() > 0 && Under[Place] != 0;
		}
		const FSomaFluidSample& Of = Samples[Place - NumVerts];
		return Under[Of.A] != 0 && Under[Of.B] != 0 && Under[Of.C] != 0;
	}
	/** Lets go of the runs it has picked of which all is under something. */
	void LeavesUnder();

	/** What works its vertices out. None: it is posed here, or cannot be worked out now. */
	TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Source() const;
	/** The mesh as it was made, and what moves each of its vertices (nothing: its source does not say). */
	FSomaFluidSkinRest Made() const;
	const FSomaFluidPose& Now() const { return Poses[Latest]; }
	FSomaFluidPose& Now() { return Poses[Latest]; }
	/** The pose it had in a tick, if it was noted then and has not been let go since. */
	FSomaFluidPose* PoseIn(uint32 Tick);

	/** Notes where it is now. Origin: where the solver's space is in the world. */
	FSomaFluidPose& Notes(uint32 Tick, const FVector& Origin);
	/** A box that all of it was in, in each of its last poses. Not valid: that cannot be told (it is not learnt yet, or its bones say nothing). */
	FBox3f Within(const FSomaFluidPose* Before, const FSomaFluidPose* Then) const;
	/** Finds which of its runs the liquid may come to, by where they are now, where they were a tick ago and (if what is known of the liquid is as old as that) two ticks ago. */
	void Picks(const FSomaFluidRoom& Room, const FSomaFluidPose* Before, const FSomaFluidPose* Then);
	void PicksAll();
	/** Notes where each of its runs hangs, if it is one that strays far (Loose) and its vertices are there. After it was looked at (SomaFluidLooks). Strayed: how far out of its box the furthest place was then. */
	void Hangs(float Strayed);
	/** Has its vertices worked out for the pose last noted, on other threads. */
	void Begins() const;
	/**
	 * Its vertices for the pose last noted. bWaits: waits until they are worked out. Otherwise they are those of its last frame, taken along by what moves
	 * them (FSomaFluidPose::Takes), and it is waited for only where there are none. False if there are none to be had.
	 */
	bool Asks(bool bWaits);
	/** Those of the tick before, if anybody had them worked out then. */
	void AsksFor(FSomaFluidPose& Before) const;
	/** Whether what is known of it is of a mesh with as many vertices as it has now. */
	bool IsLearnt() const;
	/**
	 * Reads what it is made of, as its vertices are there for the first time (Asks). Apart: places between its vertices are for where those lie further apart (cm). Close: and
	 * where they lie nearer to each other than this, some speak for all (cm; 0: each for itself). Where a place between them is wanted goes by how its bones hold it just then, and
	 * who speaks by the mesh as it was made; both by where its vertices are now if nothing says how it was made. On any thread.
	 */
	void Learns(float Apart, float Close);
	/**
	 * Has that read beside the game's thread, before the liquid has come to it: a whole body's takes some ten milliseconds, and the first drop to touch it had the frame wait for them. Learns
	 * takes it up, and waits for it if it is not done. Nothing happens if it is learnt, if this has been begun already, or if nothing says how the mesh was made. On the game's thread.
	 *
	 * Early: long before, with no liquid near yet. How a body is held just then counts for a little of it (Reads), so it is read again as the liquid comes near, and this is only gone by where there was no time for that.
	 * Whether it was begun just now.
	 */
	bool LearnsAhead(float Apart, float Close, bool bEarly = false);
	/** Whether that has been begun, or tried and there is nothing to read, or whether it is learnt. */
	bool WasRead() const { return bTried || NumVerts > 0 || Ahead.IsValid(); }
	/** Where all of its vertices were in a pose, in the solver's space. False (and none) if they were not asked for then. */
	SOMALIQUID_API bool Vertices(const FSomaFluidPose& In, TArray<FVector3f>& Out, const TArray<int32>* Which = nullptr) const;
	/**
	 * The same of all of them, worked out by a task while the game's thread goes on: it takes along what they are worked out from. Not valid: that can't be told, or nobody says how
	 * long what they are worked out from is there (FSomaFluidSkinRest::Keeps), or this skin is posed here.
	 */
	UE::Tasks::TTask<TArray<FVector3f>> VerticesBeside(const FSomaFluidPose& In) const;
	/**
	 * Marks in one of its poses which of its vertices are wanted there and are not there yet, by the runs that it has picked. False: there are none, or there
	 * is no telling where they were. And works out those of them that are among the vertices from First up to End. On any thread.
	 */
	bool Wants(FSomaFluidPose& In) const;
	void Lays(FSomaFluidPose& In, const FSomaFluidSkinRest& By, int32 First, int32 End) const;
	/**
	 * Where all of them are now, for whoever wants the whole of it wherever the liquid is (a wash): worked out for this, and noted nowhere. False (and none)
	 * if they cannot be. Origin: where the solver's space is in the world. bWaits: they are waited for as this frame has them. If not, they are as whoever works
	 * them out had them last, each taken along to where the bones have it now (as in Asks), if that can be told.
	 */
	SOMALIQUID_API bool VerticesNow(const FVector& Origin, TArray<FVector3f>& Out, bool bWaits = true);
	/** Which way its surface faces at one of them, as it was when VerticesNow was last asked: for whoever wants to know that of a few. Of a mesh that is not posed here: nothing. */
	SOMALIQUID_API FVector3f FacesAt(int32 Vertex) const;
	/** No vertex of it is lower than this now (cm over Origin), by its bones alone: for whoever has something to do with it only once it comes down to them. Lower than anything: that cannot be told (it is not posed here). */
	SOMALIQUID_API float LowestNow(const FVector& Origin);
	/**
	 * The same for whoever would rather not wait: those of its last frame, taken along to where what moves it has them now. This frame's is begun. False: there are none like that.
	 * It needn't have been learnt. Which: only these, the rest of Out says nothing (all of them, if the mesh has another number of vertices than WhichOf).
	 */
	SOMALIQUID_API bool VerticesTaken(const FVector& Origin, TArray<FVector3f>& Out, const TArray<int32>* Which = nullptr, int32 WhichOf = 0) const;
	/** The liquid is not near it: where it has been is let go. */
	void Forgets();
	/** (soma.FluidSkinWaits 2) How far off its places were that the liquid was given in a tick (Was), now that where they were in that is worked out: adds to Out. Before: the tick before that, if it is known. */
	void Compares(const FSomaFluidPose& Then, const FSomaFluidPose* Before, const FSomaFluidSolids::FCloud& Was, struct FSomaFluidOff& Out) const;

private:
	void PosesBones(TArray<FMatrix44f>& Out);
	/** What is read ahead: of what, and how. */
	struct FAhead
	{
		TWeakPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> From;
		int32 NumVerts = 0;
		float Apart = 0.f, Close = 0.f;
		FSomaFluidLearnt Is;
		UE::Tasks::FTask Task;
		bool IsOf(const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe>& Works, int32 Num, float WithApart, float WithClose) const;
	};
	TSharedPtr<FAhead, ESPMode::ThreadSafe> Ahead, Early;
	bool bTried = false;
	/** Where it is now, from Origin, and what moves it (unless it is posed here). */
	void Stands(const FVector& Origin, FSomaFluidPose& Is) const;
	/** Gives a pose the last frame of it that there is, with what its movers did to it then. False: there is none that can be taken along. */
	bool TakesLast(FSomaFluidPose& Is) const;
};

/** How far (cm) places of skins were from where the liquid had them, in so many ticks: all told, and off the surface alone. */
struct FSomaFluidOff
{
	int32 Num = 0;
	double Sum = 0.0;
	double SumOut = 0.0;
	float Most = 0.f;
	float MostOut = 0.f;
	/** How many of them were off their surface by more than a millimetre, and by more than half a centimetre. */
	int32 NumOut = 0;
	int32 NumFar = 0;
	/** Whose the furthest one off its surface was, and how fast that place went (cm/s). And how far from where its movers alone have it that place lay in the frame it was taken along from, and in the next. */
	FName Whose;
	float Went = 0.f;
	float LayBefore = 0.f;
	float Lay = 0.f;
	/** Of those of which it is known how far off they had been a tick before: how far they were, and how far they would have been had that been added to where the liquid had them. */
	int32 NumOn = 0;
	double SumOf = 0.0;
	double SumOn = 0.0;
	float MostOf = 0.f;
	float MostOn = 0.f;
};

/** One skin that is looked at in a tick, and the cloud that takes what of it is near the liquid. */
struct FSomaFluidLook
{
	FSomaFluidSkin* Skin = nullptr;
	FSomaFluidSolids::FCloud* Cloud = nullptr;
	/** The room round the liquid; and (soma.FluidRoom 2) another, by which each point is marked that it would have left out. */
	const FSomaFluidRoom* Room = nullptr;
	const FSomaFluidRoom* Checks = nullptr;
	/** Where it was a tick ago and two ticks ago: what was near the liquid there counts, wherever it is now. */
	FSomaFluidPose* Before = nullptr;
	FSomaFluidPose* Then = nullptr;
	/**
	 * Its points have come from where Before has them, and one over how long that took them (1/s). (If they are not known there, for it was
	 * not asked for them then, their speed is told by what moves them alone.)
	 */
	bool bFollows = false;
	float OverTook = 0.f;
	/** What came of it: how far (cm) out of its run's box the furthest of its places was. And (soma.FluidRoom 2) the furthest that was near the liquid in a run that would not have been looked at (less than nothing: there is none). */
	float Strayed = 0.f;
	float Missed = -1.f;
};

/**
 * Fills each one's cloud with those of its places, among the runs it has picked, that are in the room round the liquid: in the order of its
 * places, whatever the order of its runs.
 */
void SomaFluidLooks(TArrayView<FSomaFluidLook> Looks);

/**
 * How far each particle may come in the time that is still to go before the solids are found again, and so how far round it something
 * solid matters: which of them may come to a body at all, and the room that its skins are looked at in.
 */
class FSomaFluidGoes
{
public:
	/**
	 * Ahead: that time (s). Draws: how hard something may pull at it besides its weight (cm/s2). Round: how far round the place that a particle
	 * lies on the solid is looked at, by whoever looks furthest (cm). Poured: from where to where each goes that is only put in when the last
	 * steps are taken up. Jumps: what lies on something may be taken along by these, all of a piece.
	 */
	FSomaFluidGoes(const FSomaFluidSolver& InSim, float InAhead, float InDraws, float Round, TArray<TPair<FVector3f, FVector3f>> InPoured, TConstArrayView<FMatrix44f> InJumps);
	/** Which particles may come into a box (Out). False: none, nor any that is poured. */
	bool ComesTo(const FBox3f& Box, TArray<int32>& Out) const;
	/**
	 * Begins a room with those of them in it, and with what is poured. Within: nothing outside of this will be asked about. Struck: how fast something may
	 * come at each of those (Strikes; none: that is not known yet).
	 */
	void Fills(FSomaFluidRoom& Room, const FBox3f& Within, TConstArrayView<int32> Those, TConstArrayView<float> Struck = {}) const;
	/** Puts those into a room filled with the same ones just now, before it was known what may strike them, that need more room for it. (Or begins it anew, where that is most of them.) */
	void FillsMore(FSomaFluidRoom& Room, const FBox3f& Within, TConstArrayView<int32> Those, TConstArrayView<float> Struck) const;
	/**
	 * What strikes a drop makes it go as fast as it goes itself, and nothing the drop does says so beforehand. So whatever goes fast is noted, whoever's it is:
	 * a drop that one body kicks may come to the next one. Of skins, the runs that they have picked (Before: the tick before). Of anything else, as it was when
	 * what is solid was last found. Or a box in which something goes as fast as that (cm/s), and as this besides.
	 */
	void Notes(TConstArrayView<FSomaFluidSkin*> Skins, uint32 Before);
	void Notes(const FSomaFluidSolids& Were);
	void Notes(const FBox3f& Box, const FVector3f& Going, float Besides);
	/**
	 * How fast any of that comes at each of those particles that is near it (cm/s; Out, in their order). True if any needs more room for it: the room is to
	 * be filled again, and the skins are to pick again.
	 */
	bool Strikes(TConstArrayView<int32> Those, TArray<float>& Out);

private:
	const FSomaFluidSolver& Sim;
	const TArray<TPair<FVector3f, FVector3f>> Poured;
	const TArray<FMatrix44f, TInlineAllocator<2>> Jumps;
	float Ahead;
	/** What matters round a particle that stays where it is: as far as it touches, as the place under it is looked round, and as its weight and what pulls at it may take it. */
	float Still;
	/** All of so many that are put into a room come to no more rows of blocks than this: some tens of thousands. (Fewer for a few, whose blocks are fine enough all the same: with some hundreds the rows are what takes the time.) */
	static float MostRows(int32 Num) { return FMath::Min(4000.f + 40.f * float(Num), 60000.f); }
	/** Any may go otherwise than it does now by so much (cm/s); one that is taken along by a limb, by so much of its speed, as that turns. */
	static constexpr float Otherwise = 60.f;
	float Bends;
	/** What goes fast: where it is, was and will be; how fast; and that in lots that lie close together (as the runs of a skin next to each other do). */
	struct FComes
	{
		FBox3f Round;
		FVector3f Going;
		float Besides;
	};
	static constexpr int32 InLot = 16;
	TArray<FComes> Comes;
	TArray<FBox3f> Lots;
	float Fastest = 0.f;
	/** Of each particle that somebody has asked about, how fast any of that comes at it (cm/s; less than 0: not asked about yet), and how many had been noted then. */
	TArray<float> StruckOf;
	int32 StruckBy = 0;
	void Adds(const FComes& One);

	/** How far off its way particle i may go, as a speed (cm/s), and at what speed it goes along that. */
	float Turns(int32 i, FVector3f& OutGoes) const;
	/** How far round its way something solid matters to one that is poured (cm). */
	float PouredReach(const TPair<FVector3f, FVector3f>& One) const;
	/** Calls Each(From, To) for the ways on which something solid matters to particle i. */
	template <typename EachType>
	void Ways(int32 i, const FVector3f& Goes, EachType&& Each) const;
};
