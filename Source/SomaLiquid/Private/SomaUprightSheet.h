#pragma once

#include "CoreMinimal.h"

struct FSomaLiquidBehaviour;

/**
 * What the surface of a pool that stands on its side does (USomaUprightPoolComponent draws it). Its own space: X out of the opening, toward whoever comes; Y along the sill; Z up from it. The surface has one
 * height at each place of the opening: how far it stands out of the opening's plane there (cm; less than 0: in behind it).
 *
 * The pool has a gravity of its own, into its plane. That, the pull of its skin and the springs of a gel bring back whatever has been pressed out of it: as waves, which run as fast as those three have them run
 * and die as fast as the liquid is thick. Those of its weight are a real pool's, as deep as this one is: long ones run faster than short ones, so that a swell goes ahead and small waves stay behind it. At the edge of
 * the opening it is held fast, or slides up and down the stone (Slides): then all of it can swing from one side to the other and back.
 *
 * Whoever moves close behind the surface or goes in through it pushes the liquid aside, and all of that shows in the surface: it rises before whoever comes, before they are there; it is drawn in after whoever
 * goes, and comes up in a ring about them (Flows). That is the flow round a ball that moves under the surface of a liquid without friction, with its mirror image over it, as the books have it. Somebody is a row of such balls.
 *
 * Somebody who comes against it, from either side, is a number of rods with round ends. As long as all of a rod is on one side the surface lies over it as a film and goes where it is pressed. Drawn out further
 * than such a liquid lets itself be, it opens: over something narrow (a hand, a knee) sooner than over something broad, and from the first hole on over the rest of them. Where they stand in it, it goes along
 * with them a little by friction, so that it rises round whoever comes out and sinks in round whoever goes in. What they leave behind them hangs on to them by strings, which grow thin as they are drawn out,
 * part at the far end, and draw back into the surface. Nothing of it stays on anybody.
 *
 * All of it follows from what the liquid is (FHow::Of): water lets everybody through at once, rings and has no strings; a gel does all of the above, slowly.
 */
class FSomaUprightSheet
{
public:
	/** How a liquid does it. */
	struct FHow
	{
		/** How hard its own weight draws it level (cm/s2), and how hard its springs do, if it has any (cm2/s2). */
		double Pulls = 260.0;
		double Springs = 400.0;
		/** About as fast as its waves run (cm/s): no blow makes it go faster than that, and what is thrown out a good deal faster doesn't hold together. */
		double Runs = 60.0;
		/** How hard its skin draws it flat (cm4/s2): short waves run the faster for it, the shorter they are, so that a single blow runs out in rings, as on a pond. */
		double Skin = 1000.0;
		/** How fast its waves die (per second). */
		double Calms = 2.0;
		/** How fast what is short dies on top of that (cm2/s): how thick it is to shear. */
		double Smooths = 50.0;
		/** How round it lies over whoever presses it out, and about whoever presses it in (cm; 0: as tight as a wet cloth, their cast). */
		double Rounds = 0.0;
		/** How much of it flows round whoever moves in it (0 to 1). Where there is hardly any of it behind its surface there is nothing to flow: 0. */
		double Flows = 1.0;
		/** How readily its edge slides up and down the stone (0: not at all; 1: nothing holds it there), as far as it may (FSomaUprightSheet::Slides). */
		double Slips = 1.0;
		/** How fast what stands steep in it breaks and runs together (cm2/s): what is thin can't stand like a wall. */
		double Breaks = 60.0;
		/** How hard it goes along with whoever stands in it (per second). */
		double Holds = 12.0;
		/** How far it lets itself be drawn out over something broad before it opens (cm), how thick it lies over whoever presses it out until then (cm), and how fast that film draws off (cm/s). */
		double Gives = 34.0;
		double Film = 1.2;
		double Draws = 40.0;
		/** So far behind somebody who has left it it still goes after them (cm). */
		double Neck = 6.0;
		/**
		 * So much comes up round somebody who goes in, as a collar (times what they push aside): where there is hardly any of it behind its surface it has nowhere else to go. In a deep one it gives way all over, and nothing of that is
		 * seen: 0.
		 */
		double Collars = 0.0;
		/** How much of its pace somebody gives it where they first touch it (a share, for each cm2 of how stout they are there: the more they press aside, the harder). That runs out from there in rings. */
		double Struck = 0.0025;
		/** How many strings it hangs on to them with (for each cm2 that they leave it with), how far one is drawn out until it parts (cm), and how thick one is at the beginning (cm across). */
		double Strings = 0.006;
		double Reaches = 70.0;
		double Stout = 2.0;

		/** Out of what a liquid is, for a pool with so much gravity of its own (cm/s2), and with so much of the liquid behind its surface (cm). */
		static FHow Of(const FSomaLiquidBehaviour& Is, double Pulls, double Deep);
	};

	/** A part of somebody, with round ends: where it is at the end of the step, and how fast its ends go (cm/s). */
	struct FRod
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		FVector GoesA = FVector::ZeroVector;
		FVector GoesB = FVector::ZeroVector;
		double Radius = 0.0;
		/** So far out of its plane the liquid climbs along it, wherever it touches it (cm). 0: it doesn't. */
		double Climbs = 0.0;
	};

	/** A string: from the surface to a place on somebody, or, once it has parted, to wherever its end is on its way back. */
	struct FString
	{
		/** Where it comes out of the surface, how high that stands there, how far it hangs through in its middle, and its other end. */
		FVector From = FVector::ZeroVector;
		FVector Mid = FVector::ZeroVector;
		FVector MidGoes = FVector::ZeroVector;
		FVector To = FVector::ZeroVector;
		/** Whose it is: which rod, how far along it (0 to 1), and how far off its axis. None: it has parted. */
		int32 Rod = INDEX_NONE;
		double Along = 0.0;
		FVector Off = FVector::ZeroVector;
		/** As thick as it was at first (cm across), how long it can get, how long there has been one (s), and which way it was going as it parted (cm/s). */
		double Stout = 1.0;
		double Most = 50.0;
		double Age = 0.0;
		double Parted = -1.0;
	};

	/** Lays it out over an opening so wide and so high, with a place every so many cm. Within: how far inside its edge a place is (cm; 0 and less: there is none). */
	void Lays(double InWide, double InHigh, double InCell, TFunctionRef<double(double Aside, double Up)> InWithin);

	bool IsLaid() const { return NumY > 0; }

	/** How much of the opening it fills, from the sill up (0 to 1). Below 1 it has an upper edge, which hangs through in its middle. */
	void Fills(double Share);
	double GetFilled() const { return Filled; }

	/** How set it is (0: a liquid; 1: solid, and stands as it stood). In between it is the slower the nearer it comes to that. */
	void Sets(double Share);
	double GetSet() const { return SetIs; }

	/**
	 * How set each place of it is by itself, besides what Sets says of all of it: 0, a liquid; 1, solid, and it stands there as it stood, whatever comes against it. As many as there are places (GetNumY along the
	 * sill, times GetNumZ), or none: then none of them is.
	 */
	TArray<float> Stiff;

	/** It can't go further back behind its plane than this (cm): what is behind it there is solid. So deep it is for its waves as well. */
	double Behind = 1.e6;

	/** So far its edge may slide along the stone, out and in (cm). 0: it is held fast there. */
	double Slides = 0.0;

	/** So high it stands at the most over a place along the sill (cm over that; as high as the opening is there, when it is full). */
	double RimAt(double Aside) const;

	/** One step. Falls: how the world's own gravity is here (cm/s2), which the strings hang by. Chance: 0 to 1, for where those are. */
	void Steps(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, const FVector& Falls, TFunctionRef<double()> Chance);

	/**
	 * Somebody is there from one moment to the next who comes out of it (from behind, where it stands in a doorway): lays it over all of them that is before its plane, as if they had pushed it out that far, instead of
	 * having it cut them. What they hold out further than it goes along stays before it.
	 */
	void Drapes(TConstArrayView<FRod> Rods, const FHow& How);

	/** Heaps it up about a place by so much (cm; less than 0: draws it in), as wide as that. */
	void Heaps(double Aside, double Up, double Much, double Radius);

	/** Gives what is about a place so much more speed out of the plane (cm/s). */
	void Pushes(double Aside, double Up, double Pace, double Radius);

	/** The same as something small does that falls into it: what goes down there comes up round it, so much of it (0: none; 4: all), and runs out as a ring. */
	void Rings(double Aside, double Up, double Pace, double Radius, double Round);

	/** Whoever has gone through is gone: their strings part, and nothing is held any more. */
	void LetsGo();

	/** How high it stands at a place, and how fast it goes there (cm, cm/s). */
	double HighAt(double Aside, double Up) const { return At(Stands, Aside, Up); }
	double PaceAt(double Aside, double Up) const { return At(Rising, Aside, Up); }
	/** How it bends there, along the sill and up from it together (1/cm; more than 0: it is hollow, seen from in front). */
	double BendsAt(double Aside, double Up) const { return At(Bent, Aside, Up); }

	/** The furthest that it stands out of its plane or in behind it (cm). At rest it is still, until something comes. */
	double GetSwell() const { return Swell; }
	bool IsStill() const { return bStill; }

	/** Whether something is in it, or against it. */
	bool IsHeld() const { return bHeld; }

	const TArray<FString>& GetStrings() const { return Strings; }

	/** How thick a string is, so far along it from the surface (0 to 1): from its middle line, in cm. */
	static double WideAt(const FString& Is, double Along);
	/** Where its middle line is there. */
	static FVector LineAt(const FString& Is, double Along);

	double GetWide() const { return Wide; }
	double GetHigh() const { return HighIs; }

	/** Its places: so many along the sill, from its end at -Y on, and so many up from it, this far apart (cm); and whether there is any of the opening at one. */
	int32 GetNumY() const { return NumY; }
	int32 GetNumZ() const { return NumZ; }
	double GetStepY() const { return StepY; }
	double GetStepZ() const { return StepZ; }
	bool IsThere(int32 Place) const { return There[Place] > 0.f; }

private:
	/** How a place of it stands to whoever is there. */
	enum class EHeld : uint8
	{
		/** Nobody has come to it. */
		Free,
		/** It lies over somebody who presses out of it, or is pressed in by somebody who comes from in front. */
		Over,
		Before,
		/** They stand in it. */
		Through,
	};

	double At(const TArray<float>& Of, double Aside, double Up) const;
	/** Round: how much comes up round it there for what goes down (0: nothing; 4: all of it). */
	void Bumps(TArray<float>& Of, double Aside, double Up, double Much, double Radius, double Round = 0.0);
	/** Where in the opening somebody is: how far they reach in and out there. */
	void Finds(TConstArrayView<FRod> Rods, const FHow& How);
	void Holds(double Seconds, const FHow& How, TFunctionRef<double()> Chance, TConstArrayView<FRod> Rods);
	/** Has it climb out along whoever it is to (FRod::Climbs): how high each place has to stand for that. */
	void Climbs(double Seconds, TConstArrayView<FRod> Rods);
	/** Has it give way to whoever moves in it: how fast each place goes for that. */
	void Parts(TConstArrayView<FRod> Rods, const FHow& How);
	void Waves(double Seconds, const FHow& How);
	/** How hard its own weight draws each place level (cm/s2), as a pool so deep has it; and what that is reckoned by. */
	void Weighs(const FHow& How);
	void Levels();
	/** For what is said for each place: what it is beyond the edge, where that slides. */
	void Slips(TArray<float>& Of, const FHow& How, float Furthest) const;
	/** Lays it flat, and still: for once nobody would see what is left of its waves. */
	void Flattens();
	/** How what is said for each place bends there (1/cm2 of it), along the sill and up from it together. */
	void Bends(const TArray<float>& Of, TArray<float>& Out) const;
	/** Has something thick draw itself even where nobody holds it (any more): what they leave in it is a hollow or a hill, with no edge in it. */
	void Settles(double Seconds, const FHow& How);
	/** Has what somebody pushes aside as they go in (In: the heights that it has lost to them in this step, summed over its places; cm) come up round them, as fast as it can. */
	void Collars(double Seconds, const FHow& How, double In);
	void Hangs(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, const FVector& Falls);
	/** What is said for each place, evened out over so many places to every side of it. */
	void Evens(TArray<float>& Of, int32 Across);
	/** Lifts what is said for each place until nothing of it stands out more pointed than a ball of such a radius (cm) is round. */
	void Rounds(TArray<float>& Of, double Radius);

	double Wide = 0.0;
	double HighIs = 0.0;
	double StepY = 1.0;
	double StepZ = 1.0;
	int32 NumY = 0;
	int32 NumZ = 0;
	double Filled = 1.0;
	double SetIs = 0.0;
	double Clock = 0.0;
	double Swell = 0.0;
	/** How far off its film, and what goes after somebody who has left it, still feel them in this step (cm). */
	double FilmNow = 0.0;
	double NeckNow = 0.0;
	/** What whoever is in it has pushed aside and what hasn't come up round them yet (as Collars has it). */
	double Owes = 0.0;
	/** While it is laid over somebody (Drapes): how far before its plane it still is (cm). Else 0. */
	double DrapesTo = 0.0;
	bool bStill = true;
	bool bHeld = false;
	/** For each place: 1 within the opening and 0 beside it; how high it stands and how fast it goes; how thick the film there is (cm). */
	TArray<float> There;
	/** How far it is from the stone (cm). */
	TArray<float> Room;
	TArray<float> Stands;
	TArray<float> Rising;
	TArray<float> Film;
	TArray<EHeld> Held;
	/** How far in and out somebody reaches there (cm; the wrong way round: nobody), how fast each of the two goes, and which rod it is. */
	TArray<float> Near;
	TArray<float> Far;
	TArray<float> NearGoes;
	TArray<float> FarGoes;
	TArray<int16> NearOf;
	TArray<int16> FarOf;
	/** What holds it in this step: how hard it goes along with somebody (per second), how fast that one goes, and between which heights it has to stay. */
	TArray<float> Takes;
	TArray<float> Goes;
	/** And how hard they pull it along (cm/s2). */
	TArray<float> Drives;
	TArray<float> Least;
	TArray<float> Most;
	/** How much of what is round a place is held, and how much of that is open. */
	TArray<float> Broad;
	TArray<float> Open;
	/** For each of somebody's rods where the surface went through it a step ago (aside and up, cm), how stout the one was that struck it there first, and how stout it is itself (cm; 0: it isn't in it). */
	TArray<FVector4f> Cuts;
	TArray<float> Scratch;
	/** How it bends at each place as it stands, how that bends again, and how the pace at which it goes does. */
	TArray<float> Bent;
	TArray<float> Pulled;
	TArray<float> Sheared;
	/** How hard its weight draws it level there, and how fast it goes there because somebody pushes it aside (cm/s). */
	TArray<float> Weight;
	TArray<float> Flow;
	bool bFlows = false;
	/** How high it is to climb there (cm). */
	TArray<float> Climb;
	/**
	 * How a place's weight counts for those round it (1/cm), so many to every side: a pool's waves swing as often as the root of what pulls it, times k tanh(k deep), and this is what that comes to between one place and another. For a pool
	 * so deep (cm); how much is left of all of them together; and what they are reckoned from, with so many places more all round.
	 */
	static constexpr int32 Weighed = 6;
	float Weights[Weighed + 1][Weighed + 1] = {};
	double WeighsFor = -1.0;
	double WeightsAll = 0.0;
	TArray<float> Wider;
	/** For each place beyond the edge, in those: which place within is nearest to it. And the same for those that are next to one within, in the others. */
	TArray<FIntPoint> Beyond;
	TArray<FIntPoint> Rim;
	TArray<FString> Strings;
};

/**
 * The picture of it: triangles over the opening, exactly as far as its outline goes, with a rim that is bent back into the stone all round, so that no crack shows there; and a tube for each string.
 * Its faces are wound to be seen from in front of the opening (from +X).
 */
class FSomaUprightMesh
{
public:
	/**
	 * For each corner: where it is, which way the surface faces there, where in the opening it is once that is full (m, stirred about a little; it stays as it is laid out), how fast it goes and
	 * how far it stands out (as a pool's mesh says it: see USomaLiquidComponent).
	 */
	TArray<FVector> Corners;
	TArray<FVector> Normals;
	TArray<FVector2D> Places;
	TArray<FColor> Says;
	/** And how far it bulges there (1/cm: what its two bends come to; more than 0: toward whoever looks at it from in front), which gathers the light that comes through it, or spreads it. */
	TArray<FVector2D> Bulges;
	TArray<int32> Triangles;

	/** Lays it out: a corner every so many cm. HighAt, LowAt: how high the outline's upper and its lower edge is over a place along the sill (cm). */
	void Lays(double Wide, double Cell, TFunctionRef<double(double Aside)> HighAt, TFunctionRef<double(double Aside)> LowAt);

	/** The surface as it stands now. Heaves: how far it swells and sinks by itself (cm), slowly and nowhere in time with itself; Clock: for that (s). */
	void Takes(const FSomaUprightSheet& Of, double Heaves, double Clock);

	/** The strings, in a mesh of their own: lays it out once, for as many as there can be, and has them as they hang now. */
	void LaysStrings();
	void TakesStrings(const FSomaUprightSheet& Of);

private:
	int32 Columns = 0;
	int32 Rows = 0;
	TArray<double> At;
	TArray<double> Top;
	TArray<double> Foot;
	double HalfWide = 0.0;
};
