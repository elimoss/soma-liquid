#pragma once

#include "CoreMinimal.h"
#include "ConvexVolume.h"
#include "SomaFluidSolver.h"
#include "Tasks/Task.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UPrimitiveComponent;
class USceneComponent;
class UWorld;

/** What the players of a game see: a volume for each. None: that is not known, and anything may be seen. bNotBehind: with the camera's own plane, so that what lies behind it is out of it however near. */
using FSomaFluidViews = TArray<FConvexVolume, TInlineAllocator<4>>;
void SomaFluidViews(const UWorld* World, FSomaFluidViews& Out, bool bNotBehind = false);

/** Something solid beside the liquid, where it stands, and the box round it (world). And if it is something that can move: the component that does, and where that stands. */
struct FSomaFluidBeside
{
	FTransform At = FTransform::Identity;
	FBox Box = FBox(ForceInit);
	TWeakObjectPtr<const USceneComponent> Moves;
	FTransform MovesAt = FTransform::Identity;
};

/** What is about, as the liquid's component knows it. */
struct FSomaFluidAbout
{
	FSomaFluidViews Views;
	/** As if nobody saw anything (for tests of it where nothing is drawn). */
	bool bNobodySees = false;
	/** Whether what nobody sees may go (USomaFluidComponent::bRestsUnseen), and what lies still, seen or not: that is drawn on as it lies (bRestsSeen). */
	bool bUnseenGoes = true;
	bool bStillGoes = false;
	/** How long it lies before it dries up (s; 0: it does not). What dries is not still. */
	float DriesIn = 0.f;
	/** Whether anything of a box that lies in one of those volumes may be seen at all, with the walls there are: for a game to say (USomaFluidComponent::OnMaySee). None: it may. */
	TFunction<bool(const FBox& Box)> MaySee;
	/** What it is awake for while that is near (world): bodies and what they wear, what is drawn and solid to it, what pulls on it, and who asks after it, each as far on as it will be in a fifth of a second. And where liquid has just been put in. */
	TArray<FBox> Near;
	TArray<FBox> PutIn;
	/** What is solid to it in a box, each by a number of its own; and what of that can move. And whether a place is under the surface of a pool, which takes in what is. */
	TFunction<void(const FBox& In, TMap<uint64, FSomaFluidBeside>& Out)> Stands;
	TFunction<void(const FBox& In, TArray<const UPrimitiveComponent*>& Out)> Movable;
	TFunction<bool(const FVector& At)> IsUnder;
	FVector Origin = FVector::ZeroVector;
	/** The world's time; and the liquid's own, which goes on only as far as steps of it are taken. */
	double Now = 0.0;
	double Clock = 0.0;

	bool IsSeen(const FBox& Box, double Round) const;
};

/** How the liquid went somewhere, over some time (cm/s): how fast the edge of it, or its surface, moved there, and how fast it flowed, where either was fastest. */
struct FSomaFluidWent
{
	float Outline = 0.f;
	float Flows = 0.f;
};
/**
 * That, for each cube of Cell cm that it lies in or beside, from where its particles were and where they are. Its outline is told by how much of it there is in each place,
 * spread over four particles' widths: what one place has gained or lost, against the most there is round it. So a pool that stirs in itself has an outline that stands still, however its
 * particles wander about; and the edge of a puddle that creeps on, a ripple, or a drop that runs down over a film at rest has not. Any thread.
 */
TMap<FIntVector, FSomaFluidWent> SomaFluidWentOf(const TArray<FVector3f>& Was, const TArray<FVector3f>& Is, const TArray<uint8>& Kind, float Spacing, float Seconds, float Cell);

/**
 * Loose liquid that is put away. It is taken out of the solver, with all that is kept of its particles from one step to the next (FSomaFluidSolver::Gives), and is not
 * worked out any more: no time passes for it. Before anything can come of that it is put back, and goes on as if it had never been away. That is so with
 *
 * - liquid that no player sees, while nobody and nothing is near it, and it lies still or pours on as it has poured for a while (USomaFluidComponent::bRestsUnseen);
 * - liquid that lies still, seen or not, while nobody and nothing comes to it: it is drawn on as it lies (bRestsSeen). It lies still if in two seconds its outline has nowhere
 *   gone faster than three millimetres a second (FSomaFluidWent), which nobody sees stop.
 *
 * It goes and comes by whole pieces: all that lies or hangs together, to half a metre. (With half a pool taken away the other half would run into the gap.) What little
 * lies about in single drops goes together.
 */
class FSomaFluidAway
{
public:
	/** Why some of it comes back: a player is about to see it; somebody is near it; something solid beside it moves or has come, or other liquid comes to it; none of it is to be away. */
	enum class EWhy : uint8 { Seen, Near, Stirred, Told, Num };
	/** Why some of it is not away: it is seen, and does not lie still; somebody is near it; it touches what moves or lies loose, or something pulls on it; it moves; it has not been fit to go for long enough. */
	enum class EAwake : uint8 { Seen, Near, Touched, Moves, Waits, Num };

	int32 Num() const { return NumAway; }
	int32 NumPieces() const { return Pieces.Num(); }
	/** How many of its particles lie still, and are drawn as they lie. */
	int32 NumStill() const;
	/** Whether it is to be looked through now, for what may go (Goes): four times a second. */
	bool IsDue(double Now) const { return Now < LookedAt || Now - LookedAt >= 0.25; }

	/** At the beginning of a tick: what of it is to be back in that. Ahead: so long as it is until the end of the steps after the next (s): what the rest of the liquid (Live) comes to by then is back. bAll: all of it. */
	void Asks(const FSomaFluidSolver& Live, const FSomaFluidAbout& About, float Ahead, bool bAll);
	/** Adds the boxes that it lies in, as far as it may go in the frame (the solver's space): what is solid there is looked for too. */
	void Coming(TArray<FBox3f>& Out, float Dt) const;
	/** And from where to where each of its particles goes in that: what of somebody's skin and clothes one may come to is told by each (FSomaFluidGoes). */
	void Coming(TArray<TPair<FVector3f, FVector3f>>& Out, float Dt) const;
	/** Puts it back. Whether there was any. */
	bool Comes(FSomaFluidSolver& To, const FSomaFluidAbout& About);
	/** Looks through what is not away, and puts away what may go. Stays: whether a particle has something about it that it is awake for, wherever it is. Whether any went that lies still, and is drawn from now on as it lies. */
	bool Goes(FSomaFluidSolver& From, const FSomaFluidAbout& About, TFunctionRef<bool(int32 Particle)> Stays);

	/** Whether what comes out of a mouth is away, up to the liquid in the pipe behind it: then no more comes out until it is back. Round: from the mouth's middle to its rim (cm). */
	bool HoldsPour(const FVector& Mouth, double Round) const;

	/** Which of it may go for good, and for how long that has been away (s). */
	using FIsToGo = TFunctionRef<bool(const FSomaFluidSolver& In, int32 Particle, float For)>;
	/**
	 * Those of it that are to go are taken away for good, no more than so many, what has been away longest first. Only what no player sees; or (bSeenToo) then the rest as well: what is left of that
	 * is back in the next tick, and closes up. How many went.
	 */
	int32 TakesOut(FIsToGo IsToGo, double Now, int32 Most = MAX_int32, bool bSeenToo = false);
	/**
	 * What a player sees of it, drawn as it lies, can't change as long as it is that. IsToCome is asked of each such piece, of what has been away longest first, and may have some of it dry up from now on
	 * (FSomaFluidDrying): where it says so, the piece is back in the next tick, and dries there.
	 */
	void Wakes(TFunctionRef<bool(FSomaFluidSolver& Keeps, float For)> IsToCome, double Now);
	/** Something is to be otherwise with what of it Does picks, seen or not: each piece is given to that, in the solver it is kept in, and is back in the next tick where it says so. (What it only holds fast can stay away.) */
	void Changes(TFunctionRef<bool(FSomaFluidSolver& Keeps)> Does);
	/** Each of its particles, in the solver they are kept in; and each of its pieces, with how long it has been away (s), and whether a mouth pours into it. */
	void ForEach(TFunctionRef<void(const FSomaFluidSolver& In, int32 Particle)> Does) const;
	void ForEachPiece(TFunctionRef<void(const FSomaFluidSolver& In, float For, bool bPours)> Does, double Now) const;
	/** Each piece that lies still, and is not to be back in this tick: its number, and its particles. */
	void ForEachStill(TFunctionRef<void(int32 Number, FSomaFluidSolver& Keeps)> Does);
	/** For how long all of what is not away in a box (world), and hangs together with that, has been back (s). MAX_flt: none of it was ever away, as far as is known. */
	float AwakeSince(const FBox& Box, const FVector& Origin, double Now) const;
	/** How many of it lie on something, and how many are in the air: as they were when they went. */
	void Where(int32& OutOnThings, int32& OutInAir) const;

	/** Since it was last said: how many pieces went, and how many came back and why. And how long all of this took (ms). */
	int32 Went = 0;
	int32 Came[int32(EWhy::Num)] = {};
	double TookMs = 0.0;
	/** At the last look: how many particles were not away, by why. */
	int32 AwakeFor[int32(EAwake::Num)] = {};

private:
	struct FPiece
	{
		/** Its particles, in a solver that takes no steps; and since when (the world's time). */
		FSomaFluidSolver Keeps;
		double Since = 0.0;
		/** Where they are (world): all of them, and those in each of its cells. */
		FBox Box = FBox(ForceInit);
		TArray<FBox> Cells;
		float Fastest = 0.f;
		/** Of those still in a pipe: where each is to leave it (world). */
		TArray<FVector> Mouths;
		/** What was solid beside it, and what of that can move. */
		TMap<uint64, FTransform> Beside;
		TArray<FSomaFluidBeside> Movers;
		int32 OnThings = 0;
		int32 InAir = 0;
		/** It lies still, and is drawn as it lies. And whether a player sees that now. */
		bool bStill = false;
		bool bSeen = false;
		/** Some of it has been taken out for good since it went: it is to close up over that, and is not drawn any more as it lies. */
		bool bThinned = false;
		int32 Number = 0;
		bool bComes = false;
		EWhy Why = EWhy::Num;

		bool HasMoved() const;
		bool HasCome(const FSomaFluidAbout& About) const;
		/** What is solid beside it, by the box that is round each. */
		void FindsBeside(const FSomaFluidAbout& About, TMap<uint64, FSomaFluidBeside>& Out) const;
		/** Whether any of it is so near to one of them. */
		bool IsBy(TConstArrayView<FBox> Any, double Round) const;
		float For(double Now) const { return float(FMath::Max(Now - Since, 0.0)); }
	};
	TArray<TUniquePtr<FPiece>> Pieces;
	int32 NumAway = 0;
	int32 NumbersGiven = 0;
	uint32 Turn = 0;
	double LookedAt = -1.e9;
	TArray<int32> CellOf;

	/**
	 * Of each cell with liquid in it that is not away: since when that has been left alone (the liquid's time); for how many looks in a row its piece might have gone (less than nothing: it is to wait for
	 * so many more), and how many particles that had when those began; whether it is known not to lie still: it has gone too fast for that when it was last found out; and when any of the piece last
	 * came back (the world's time).
	 */
	struct FCalm
	{
		double Since = -1.e9;
		int32 Looks = 0;
		int32 Num = 0;
		bool bCreeps = false;
		double Back = -1.e9;
	};
	TMap<FIntVector, FCalm> Calms;
	/** Since when it is watched how the liquid goes (FSomaFluidSolver::Marks; the liquid's time); and how it went in the time before that, from when on, which is found out beside the game. */
	double Marked = -1.0;
	double WentFrom = -1.0;
	UE::Tasks::TTask<TMap<FIntVector, FSomaFluidWent>> Finds;

	/** The boxes that the pieces lie in, a little wider (the solver's space), and which piece each is of; which of them reach into each cube of space (of SomaFluidAwayWide cm). Made when the pieces are not what they were (bOther). */
	TArray<TPair<FBox3f, int32>> Boxes;
	TMap<FIntVector, TArray<int32, TInlineAllocator<4>>> BoxesIn;
	FBox3f BoxesAll = FBox3f(ForceInit);
	bool bOther = true;

	/** What can move and is solid to the liquid, in a wide box round what is seen to lie still: where each was a tick ago, and the box round it. And when that was last looked for. */
	struct FMover
	{
		TWeakObjectPtr<const UPrimitiveComponent> Is;
		FTransform At = FTransform::Identity;
		FBox Box = FBox(ForceInit);
	};
	TArray<FMover> Movers;
	double MoversAt = -1.e9;

	/** Which pieces what is about comes to: the rest of the liquid by the end of Ahead, and what can move. By their places in Pieces. */
	void MeetsLiquid(const FSomaFluidSolver& Live, float Ahead, const FVector& Origin, TArray<uint8>& Meets);
	void MeetsMovers(const FSomaFluidAbout& About, TArray<uint8>& Meets);
	/** Takes out of a piece, for good, what is to go: so many of those at the most, and then every so manieth, so that it grows thinner and gets no hole. The piece goes with its last particle. How many went. */
	int32 Loses(int32 Piece, int32 Most, TFunctionRef<bool(const FSomaFluidSolver& In, int32 Particle)> IsToGo);
};
