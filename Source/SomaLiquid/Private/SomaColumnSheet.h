#pragma once

#include "CoreMinimal.h"

struct FSomaLiquidBehaviour;

/**
 * The line that a column of liquid lies along: a smooth curve through points, a polyline, or a ring, resampled at an even arc length. Each sample ("place") has a frame of its own: Along the line, and Aside and Over square to it.
 * The frames are carried along the line without twist (double reflection, Wang et al. 2008); on a ring the twist that is left over after one turn is spread evenly.
 */
struct FSomaColumnPath
{
	struct FPlace
	{
		FVector At = FVector::ZeroVector;
		FVector Along = FVector::ForwardVector;
		FVector Aside = FVector(0.0, 1.0, 0.0);
		FVector Over = FVector::UpVector;
		/** Radius of the column there at rest (cm). */
		double Wide = 1.0;
	};
	TArray<FPlace> Places;
	/** Distance between two places, and length of the whole line (cm). On a ring the last place is one Step from the first. */
	double Step = 1.0;
	double Long = 0.0;
	bool bRing = false;
	/** Whether the first and the last end lie in the open (on a ring neither does): the column is rounded off there, and nothing runs in or out. Any other end comes out of something solid. */
	bool bOpenFirst = false;
	bool bOpenLast = false;
	/** Whether what such an end comes out of takes the liquid along as it moves. Otherwise that stays behind there as it does anywhere on the line. */
	bool bFastFirst = false;
	bool bFastLast = false;

	/**
	 * Lays the line through points, with a place about every Cell cm. Widths: the radius at each point (a single number: the same everywhere). bSmooth: a centripetal Catmull-Rom curve through all of them; otherwise straight
	 * from each to the next. False if the points give no line.
	 * Like: for a line that moves, the one that this one follows. If it is about as long it has as many places, and its frames go on from the frames there, so that nothing about it turns from one moment to the next.
	 */
	bool Lays(TConstArrayView<FVector> Points, TConstArrayView<double> Widths, double Cell, bool bInRing, bool bSmooth, const FSomaColumnPath* Like = nullptr);

	/** Widens the column toward the ends that come out of something, over a length of Over cm, by up to the share By: liquid climbs a little up what it comes out of. */
	void Flares(double Over, double By);

	/** The share of its radius that the column has at a distance along the line (cm): 1, and less within one radius of an open end, as on a sphere. */
	double CapAt(double Along) const;
	/** How far the liquid can be off the line at a place of it (cm): so many of its radii, and less near an end that has it fast. */
	double LagsAt(int32 n, double InRadii) const;
	bool IsOpen() const { return !bRing && (bOpenFirst || bOpenLast); }

	/** The line at a distance along it (cm), between places too. */
	FPlace Of(double Along) const;

	/** Distance from a point to the line (cm), how far along the line the nearest point of it lies (cm), and the vector from there to the point. */
	double Nearest(const FVector& P, double& OutAlong, FVector& OutOff) const;
	double Nearest(const FVector& P, double& OutAlong) const { FVector Off; return Nearest(P, OutAlong, Off); }

	/** Bounding box of the column at rest. */
	FBox Round() const;

	/** The number of a place that may lie before the first or behind the last: wrapped on a ring, clamped otherwise. */
	int32 Wraps(int32 n) const { return bRing ? (n % Places.Num() + Places.Num()) % Places.Num() : FMath::Clamp(n, 0, Places.Num() - 1); }
};

/** The unrest of a column that runs undisturbed: bulges, a sway of its axis and an elliptic cross-section that winds round it, all carried along with the flow. A function of place and time, so that a column at rest costs no simulation. */
class FSomaColumnRuffles
{
public:
	FSomaColumnRuffles();
	struct FAt
	{
		/** Shares of the radius: thicker or thinner, sway aside and over, and the elliptic part (cosine and sine of twice the angle). */
		float Swells = 0.f;
		float Aside = 0.f;
		float Over = 0.f;
		float FlatC = 0.f;
		float FlatS = 0.f;
	};
	/** At a distance along the line (cm), at a time (s), for a radius (cm) and a speed along the line (cm/s). Much scales all of it. */
	FAt Of(double Along, double Clock, double Wide, double Runs, double Much) const;

private:
	static constexpr int32 Samples = 512;
	float Hills[4][Samples];
	float Read(int32 Which, double At) const;
};

/**
 * The surface of a column as a tube of triangles: rings of corners round the line, evenly apart, and closer toward an open end. What fills it in (FSomaColumnSheet::Shows) gives for each ring how far its middle is off the line and for
 * each corner its distance from that middle; Builds makes positions and normals of that. A ring of radius 0 closes the tube.
 */
class FSomaColumnMesh
{
public:
	TArray<FVector> Corners;
	TArray<FVector> Normals;
	TArray<int32> Triangles;
	/** For each ring: how far its middle is off the line (cm), Aside and Over, and its mean radius (cm). */
	TArray<FVector2f> Off;
	TArray<float> Wides;
	/** For each corner: distance from the middle of its ring (cm). The last corner of a ring is its first again. */
	TArray<float> Reach;
	/** For each ring of a column that falls (FSomaColumnSheet::FallsDown): how far it has got from where the column was (cm), and whether any liquid is there. Builds turns the ring to the way that the liquid lies in now. Empty: nothing falls. */
	TArray<FVector3f> Fell;
	TArray<bool> There;

	/** Lays out rings of InRound corners, about Apart cm from each other. */
	void Lays(const FSomaColumnPath& Path, int32 InRound, double Apart);
	/** The line has moved: the same rings along it as it is now, with the same triangles. False if it has become so much longer or shorter that it is to be laid out anew. */
	bool Follows(const FSomaColumnPath& Path);
	void Builds();

	int32 GetRound() const { return Round; }
	int32 GetRings() const { return Rings.Num(); }
	/** How far along the line a ring is (cm). */
	double AlongOf(int32 Ring) const { return Rings[Ring].Far; }
	/** The direction of the line at a ring. */
	FVector DirectionOf(int32 Ring) const { return FVector(Rings[Ring].Along); }
	const TArray<float>& GetCosines() const { return Cosines; }
	const TArray<float>& GetSines() const { return Sines; }

private:
	struct FRing
	{
		FVector At;
		FVector3f Along;
		FVector3f Aside;
		FVector3f Over;
		double Far = 0.0;
	};
	/** Puts the rings along a line: CapFirst and CapLast of them round an open end off, the others are evenly apart. */
	void Puts(const FSomaColumnPath& Path);

	TArray<FRing> Rings;
	TArray<FVector> Middles;
	TArray<float> Cosines;
	TArray<float> Sines;
	int32 Round = 0;
	int32 CapFirst = 0;
	int32 CapLast = 0;
	double Long = 1.0;
	double Between = 1.0;
	double LaidBetween = 1.0;
	bool bRing = false;
};

/**
 * A thin column of liquid with a gravity of its own toward its line, whichever way that runs (USomaLiquidColumnComponent). The liquid lies round the line as a pool lies on its floor. State per place, in one dimension along the line:
 *
 * - Cross-section A and mean speed u. With a gravity g of constant size toward the axis the pressure integrated over the cross-section is g A^(3/2) / (3 sqrt(pi)), which gives the shallow water equations of a round column:
 *       A_t + (A u)_s = 0,     (A u)_t + (A u^2 + g A^(3/2) / (3 sqrt(pi)))_s = 0
 *   with waves at c = sqrt(g R / 2) and fronts into a dry stretch at u + 4 c. So a gap closes like a broken dam. Solved with MUSCL-Hancock reconstruction and an HLL flux that allows dry places; the state at rest is balanced exactly.
 * - Bending, Off: the axis swings back to the line, by g for a large displacement and at sqrt(g / R) for a small one, and bends run along it.
 * - Shape: Fourier modes m = 2 .. Corners of the cross-section, at w^2 = g m / R + T m (m^2 - 1) / R^3 (gravity and surface tension T).
 *
 * Bending and shape are carried by the flow (semi-Lagrangian, cubic) and integrated implicitly. Bodies are capsules (FRod): where one is, the liquid has no room; a share of what it displaces, larger the faster it goes, leaves the
 * column as spray (GetThrown), the rest passes round it. Spray that falls back is taken in again (Takes).
 *
 * The line may move at any time (Follows). The liquid has its own inertia: it stays where it is, and its gravity pulls it after the line. All velocities are absolute ones, along the axes of the space that the line is given in.
 */
class FSomaColumnSheet
{
public:
	struct FHow
	{
		/** Gravity toward the line (cm/s2), and surface tension over density (cm3/s2). */
		double Pulls = 600.0;
		double Skin = 17.0;
		/** Kinematic viscosity (cm2/s). */
		double Thick = 0.01;
		/** Speed along the line at rest (cm/s; less than 0: from its end to its beginning). */
		double Runs = 90.0;
		/** Damping of all waves (per second), and of short ones besides (cm2/s). */
		double Calms = 0.8;
		double Smooths = 4.0;
		/** How fast a lack of liquid is made good along the whole line, besides what flows in (per second). */
		double Feeds = 0.5;
		/** Scales the share of displaced liquid that becomes spray (0: none does). */
		double Throws = 1.0;

		/** From a liquid's own numbers. */
		static FHow Of(const FSomaLiquidBehaviour& Is, double Pulls, double Runs);
	};

	/** A capsule: where it is at the end of the step, and the velocity of its two ends (cm/s). */
	struct FRod
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		FVector GoesA = FVector::ZeroVector;
		FVector GoesB = FVector::ZeroVector;
		double Radius = 0.0;
	};

	/** Liquid that has left one place of the column in the last step. */
	struct FThrown
	{
		int32 Place = 0;
		/** Middle of the column there, its direction, its radius (cm), and its own velocity (cm/s). */
		FVector At = FVector::ZeroVector;
		FVector Along = FVector::ForwardVector;
		double Wide = 1.0;
		FVector Goes = FVector::ZeroVector;
		/** Volume (cm3), and speed of its random part (cm/s). */
		double Much = 0.0;
		double Stirred = 0.0;
		/** The capsule that did it (none: it left by itself): the nearest point of its axis, its direction, radius and velocity. */
		int32 Rod = INDEX_NONE;
		FVector RodAt = FVector::ZeroVector;
		FVector RodAlong = FVector::UpVector;
		double RodRadius = 0.0;
		FVector RodGoes = FVector::ZeroVector;
		/** It has come down on something: the direction away from that. It runs off over it to all sides then, about so fast as Stirred says. None (zero): it hasn't. */
		FVector Ground = FVector::ZeroVector;
	};

	/** Lays the column along a line, full and at rest, with modes up to so many corners. */
	void Lays(const FSomaColumnPath& Along, int32 InCorners);
	bool IsLaid() const { return Num() > 0; }
	const FSomaColumnPath& GetPath() const { return Path; }

	/**
	 * The line has moved, or the space that it is given in: Moved goes from that space as it was into the one of now. The liquid stays where it is and is pulled after the line. A line that is suddenly far away (JumpsFrom) takes its
	 * liquid along.
	 */
	void Follows(const FSomaColumnPath& Now, const FTransform& Moved);
	/** A frame begins that is so long (s): what the line has moved by since the last one gives its speed. */
	void Begins(double Seconds);
	/** The greatest speed of any place of the line in this frame (cm/s). */
	double GetFastest() const { return Fastest; }

	/** One step. */
	void Steps(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, TFunctionRef<double()> Chance);
	const TArray<FThrown>& GetThrown() const { return Thrown; }

	/** Whether the state is that of rest, and whether a capsule is in it. */
	bool IsStill() const { return bStill; }
	bool IsHeld() const { return bHeld; }

	/** A capsule that was in the liquid in the last step: its number, and the place where it took the most of the cross-section, as a distance along the line (cm). */
	struct FTouch
	{
		int32 Rod = INDEX_NONE;
		double Along = 0.0;
		float Shut = 0.f;
		/** The liquid there before the capsule moved it: its middle, and its velocity (cm/s). */
		FVector At = FVector::ZeroVector;
		FVector Goes = FVector::ZeroVector;
	};
	const TArray<FTouch>& GetTouches() const { return Touches; }

	/** Gravity toward the line ends: from a distance along it (cm) to both sides at Pace cm/s, everything there becomes spray. Pace of 0: everywhere at once. */
	void LetsGo(double From, double Pace);
	/**
	 * Gravity toward the line ends, and the world's takes the liquid: the column falls as one body, with the velocity that it has, and breaks up on the way down as a falling stream does: it draws together into drops of all sizes, their heads below and their
	 * tails above, with threads between them that tear. Weight: the world's gravity (cm/s2, in the space of the line). Ends: how far each place can fall that way until something solid is there (cm; less than 0: it is in something solid already, and nothing of it is
	 * seen again). What gets there leaves the column as spray, and so does what a capsule meets on its way. Lively: 1 for a thin liquid, less for a thick one, which makes longer drops, and those more slowly.
	 * From, Pace: it begins to fall at that distance along the line (cm), and further off so much later as something takes that goes along it at Pace cm/s: until then it stands still. Pace of 0: everywhere in this moment.
	 */
	void FallsDown(const FVector& InWeight, TArray<float>&& Ends, double Lively, const FHow& How, double From = 0.0, double Pace = 0.0);
	/** It falls (FallsDown), and some of it is on its way yet. */
	bool IsFalling() const { return Holds.Num() > 0; }
	/** Nothing of it is there any more, at once and without spray. */
	void Vanishes();
	/** Liquid runs in again from the beginning of the line at Pace cm/s (on a ring: everywhere). bAtOnce: it is full at once. bBoth: from both ends of the line, and it meets in the middle (if both are mouths). */
	void Comes(double Pace, bool bAtOnce, bool bBoth = false);
	/** Not let go of, and whole: nothing runs in any more that was missing. */
	bool IsKept() const { return bKept; }
	bool IsWhole() const { return bKept && ComesAt <= 0.0 && Filled > 0.9; }
	/** Share of the volume at rest that is there (0 to 1). */
	double GetFilled() const { return Filled; }

	/** A drop from outside, which has been on its way for Seconds at the least: if it came into the column in these, its volume (cm3) and momentum are added and it is gone. */
	bool Takes(const FVector& At, const FVector& Goes, double Much, double Seconds);

	/** Stirs the column about a place along the line, within Over cm: a velocity (cm/s) and a swelling (share of the cross-section). */
	void Strikes(double Along, const FVector& Goes, double Swells, double Over);

	/** Distance of a point from the surface (cm; less than 0: inside), and where along the line. */
	double OffFrom(const FVector& P, double& OutAlong) const;

	/** At a place: radius of a circle with its cross-section (cm), its middle, and its speed along the line (cm/s). */
	int32 Num() const { return Path.Places.Num(); }
	double WideAt(int32 n) const { return FMath::Sqrt(FMath::Max(double(Much[n]), 0.0) / UE_DOUBLE_PI); }
	FVector MiddleAt(int32 n) const { return Path.Places[n].At + Path.Places[n].Aside * double(Off[0][n]) + Path.Places[n].Over * double(Off[1][n]) + (Fell.Num() > 0 ? FVector(Fell[n]) : FVector::ZeroVector); }
	double RunsAt(int32 n) const { return double(Runs[n]); }
	/** Its velocity at a place, along the line and across it (cm/s). */
	FVector VelocityAt(int32 n) const { return Fell.Num() > 0 ? FVector(FallGoes[n]) : Path.Places[n].Along * double(Runs[n]) + Path.Places[n].Aside * double(OffGoes[0][n]) + Path.Places[n].Over * double(OffGoes[1][n]); }
	double GetVolume() const;

	/** Fills in a mesh with the column as it is, and its unrest. */
	void Shows(FSomaColumnMesh& Mesh, const FSomaColumnRuffles& Ruffles, double Clock, double RunsAtRest, double Unrest) const;

private:
	struct FMeets
	{
		float Shut = 0.f;
		int32 Rod = INDEX_NONE;
		float At = 0.f;
	};
	void Finds(TConstArrayView<FRod> Rods);
	void Resamples(int32 N);
	/** Its speed along the line at rest: with an open end it runs nowhere. */
	double RunsBy(const FHow& How) const { return Path.IsOpen() ? 0.0 : How.Runs; }
	/** Whether it has a mouth that liquid runs in from: otherwise it wells up all along. */
	bool HasMouth(const FHow& How) const { return !Path.bRing && !(How.Runs < 0.0 ? Path.bOpenLast : Path.bOpenFirst); }
	void Goes(double Seconds);
	void Parts(double Seconds, TConstArrayView<FRod> Rods, const FHow& How);
	void Flows(double Seconds, const FHow& How);
	void Swings(double Seconds, const FHow& How);
	void Spills(double Seconds, const FHow& How);
	void Looks(double Seconds, const FHow& How);
	/** One step of a column that falls. */
	void FallsOn(double Seconds, TConstArrayView<FRod> Rods);
	/** Falling: for each place how far it is along the liquid to the nearest end in the air (X), and to where it runs down on something (Y; cm). */
	void FindsEnds(TArray<FVector2f>& Out) const;
	/** Falling: ring k of a mesh, which lies between the places n and n + 1, at F from the first to the second: where its middle is, the cross-section there (cm2), and the share of its radius that is drawn. */
	struct FFallen
	{
		FVector At = FVector::ZeroVector;
		float Much = 0.f;
		float Cap = 1.f;
	};
	FFallen FallenAt(const FSomaColumnMesh& Mesh, int32 k, int32 n, float F, TConstArrayView<FVector2f> Ends) const;
	/** Falling: the share of its way into its drop that a place has gone (0 to 1), so long after the fall's beginning (s). */
	double FormedAt(int32 n, double Clock) const;
	/** Something keeps the column, or nothing of it is left: it falls no more. */
	void EndsFall();
	/** Rate of change of A and A u by the fluxes alone. */
	void Fluxes(const float* A, const float* U, double Seconds, float K, float InA, float InU, float OutA, float OutU, float* DoesA, float* DoesQ);
	/** Adds a volume (cm3) with a velocity (cm/s) at a place, spread over its neighbours. */
	void Adds(double Along, double Volume, const FVector& Going, double Angle);

	FSomaColumnPath Path;
	int32 Corners = 2;
	/** Cross-section at rest and now (cm2), and speed along the line (cm/s). */
	TArray<float> Rest;
	TArray<float> Much;
	TArray<float> Runs;
	/** Displacement of the middle, Aside and Over (cm), and its velocity (cm/s). */
	TArray<float> Off[2];
	TArray<float> OffGoes[2];
	/** The same way, how far the line has gone since the frame began (cm), and its velocity in this one (cm/s). */
	TArray<float> Went[2];
	TArray<float> LineGoes[2];
	bool bWent = false;
	double Fastest = 0.0;
	/** CapAt for each place. */
	TArray<float> Caps;
	/** For m = 2, 3, ..: cosine and sine part of the surface's displacement (cm), and their velocities. */
	TArray<TArray<float>> Shape;
	TArray<TArray<float>> ShapeGoes;
	TArray<FMeets> Meets;
	TArray<FTouch> Touches;
	TArray<FThrown> Thrown;
	/** Residual of the discrete fluxes in the state at rest, and what it was worked out for. */
	TArray<float> BalanceA;
	TArray<float> BalanceQ;
	double BalancedFor[4] = { -1.0, 0.0, 0.0, 0.0 };
	TArray<float> Scratch[4];
	TArray<float> ComesFrom;
	bool bStill = true;
	/** It was at rest until the line moved. */
	bool bWakes = false;
	bool bHeld = false;
	bool bKept = true;
	/** Letting go: where it began, how far it has come to either side (less than 0: it isn't on), and how fast it goes. */
	double GoesFrom = 0.0;
	double GoneTo = -1.0;
	double GoesAt = 0.0;
	/**
	 * Falling (FallsDown; empty otherwise). For each place: how far it has got from where the column was (cm), its velocity (cm/s), how far it can fall yet (cm), and the liquid that it has (cm3; 0: none any more). Much is its cross-section as it is now, drawn out
	 * or pressed together. Forms: the way from where it was in the column to where it is in the drop that it goes into (cm). Times: how long it stands still before it falls, and how long it then takes for that way (s). And the gravity that takes it (cm/s2), and all
	 * of the liquid as it began (cm3).
	 */
	TArray<FVector3f> Fell;
	TArray<FVector3f> FallGoes;
	TArray<float> FallEnds;
	TArray<float> Holds;
	TArray<FVector3f> FallForms;
	TArray<FVector2f> FallTimes;
	double FallClock = 0.0;
	FVector Weight = FVector::ZeroVector;
	double Held = 0.0;
	/** 1 for water, less for a thick liquid: how soon it breaks up, and how fast it runs off over what it falls on. */
	double FallLively = 1.0;
	/** Coming back: speed at the mouth (cm/s; 0: it isn't on), and what is left of that speed over the one at rest. */
	double ComesAt = 0.0;
	bool bFromBoth = false;
	double Hurries = 0.0;
	double Filled = 1.0;
	double Quiet = 0.0;
};

/** Makes drops of what has left a column: from a capsule's front they leave along its surface as a torn sheet with fingers, otherwise out of the column itself. */
class FSomaColumnDrops
{
public:
	/**
	 * DropWide: the edge of the cube that one drop stands for (cm). Times: so many times the volume, for the look of it. Says: position, velocity, and when in the step the drop left (0 to 1, 1: the end of it). What is too little for one
	 * more drop counts the next time.
	 */
	void Makes(TConstArrayView<FSomaColumnSheet::FThrown> Thrown, double DropWide, double Times, double Clock, TFunctionRef<double()> Chance, TFunctionRef<void(const FVector&, const FVector&, double)> Says);

	/**
	 * More than 0: what leaves holds together in strands for a while, as all liquid does that flies (FSomaSplashTears), for one that is drawn back so hard (cm/s2). Clock is the beginning of the step then, and Seconds its length. 0: each
	 * drop goes its own way, which does where there are few of them. Many are a cloud of dust that way.
	 */
	double Falls = 0.0;
	double Seconds = 0.0;

private:
	double Left = 0.0;
};
