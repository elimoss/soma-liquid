#pragma once

#include "CoreMinimal.h"
#include "SomaColumnSheet.h"

struct FSomaLiquidBehaviour;

/**
 * The surface of a wide column of liquid whose gravity points to its own axis (USomaLiquidPillarComponent). The axis is Z of its own space, with the foot at 0; cm and seconds.
 *
 * The surface is a displacement over a profile at rest: a cylinder that flares at its foot and is rounded on top. It is stored on a grid, Round points about the axis times rows along the profile, and has two parts.
 *
 * Waves: linear potential flow in a cylinder of radius R, in its eigenmodes cos(m a), sin(m a) about the axis times cos(k s) along the profile, with
 *	w2 = (g + T (k2 + (m2 - 1) / R2)) k I'm(kR) / Im(kR)
 * for a gravity g toward the axis and the surface tension over density T. Each mode is a damped oscillator that is stepped exactly, so no wave length limits the time step. m = 0, k = 0 would change the volume and is left out.
 * A body that moves under the surface displaces it as a dipole of the body's volume does.
 *
 * Reach: liquid that stretches out of the column over something (FRod::Held), as far as the column is wide or further. In each direction from the axis it goes as far as the outer side of the last rod in that direction. Where nothing draws it
 * out any more it falls back under the column's gravity. What it takes out of the column, and the speed that it lands with, go into the waves.
 */
class FSomaPillarSheet
{
public:
	/** The profile at rest (cm): radius, height with the rounded top, height of that top alone (0: it ends in something above it, and flares there as at its foot), how much wider it is at its foot, and the height over which that is lost. */
	struct FShape
	{
		double Radius = 50.0;
		double High = 280.0;
		double Dome = 38.0;
		double Foot = 9.0;
		double FootOver = 12.0;
		bool operator==(const FShape&) const = default;
	};

	struct FHow
	{
		/** Gravity toward the axis (cm/s2), surface tension over density (cm3/s2) and kinematic viscosity (cm2/s). */
		double Pulls = 600.0;
		double Skin = 73.0;
		double Thick = 0.01;
		/** Damping of all waves besides the viscosity's (1/s), and the root mean square height of the swell that never ends (cm). */
		double Calms = 0.35;
		double Swell = 0.7;

		static FHow Of(const FSomaLiquidBehaviour& Is, double Pulls, double Swell);
		bool operator==(const FHow&) const = default;
	};

	/** A capsule: a limb, a ball. RadiusB: another radius at B (less than 0: the same). */
	struct FRod
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		FVector GoesA = FVector::ZeroVector;
		FVector GoesB = FVector::ZeroVector;
		double Radius = 5.0;
		double RadiusB = -1.0;
		/** 0: it moves through the liquid. 1: the liquid reaches over it wherever it is. */
		double Held = 0.0;
		/** So far out of the column it reaches over it (cm), less and less on the way there: round what goes on beyond that it ends in a collar. 0: however far out it is. */
		double OutTo = 0.0;
		/** Nothing is there: it only leads the liquid. */
		bool bGhost = false;
	};

	using FThrown = FSomaColumnSheet::FThrown;

	/** A rod that cuts the surface or is in the liquid: its number, the place of it that is in deepest, its velocity there, the way out of the column, and how far that place is inside (cm). */
	struct FTouch
	{
		int32 Rod = INDEX_NONE;
		FVector At = FVector::ZeroVector;
		FVector Goes = FVector::ZeroVector;
		FVector Out = FVector::UpVector;
		double Deep = 0.0;
	};

	/** Lays the grid out: so many points about the axis (made a multiple of 4), and rows about Apart cm from each other. */
	void Lays(const FShape& Is, int32 InRound, double InApart);
	bool IsLaid() const { return Rows > 1; }
	const FShape& GetShape() const { return Shape; }

	/** Turns the grid so that its points lie Closer times as close together in a direction (radians about the axis), and that much further apart on the other side: for something slender that reaches out far. */
	void Faces(double InToward, double InCloser);
	double GetCloser() const { return Closer; }

	void Steps(double Seconds, TConstArrayView<FRod> Rods, const FHow& How, TFunctionRef<double()> Chance);
	const TArray<FThrown>& GetThrown() const { return Thrown; }
	const TArray<FTouch>& GetTouches() const { return Touches; }

	/** Strikes waves about a place on the surface: a velocity along its normal (cm/s) and a height (cm) that fall off with the distance as a Gaussian of width Over (cm). */
	void Strikes(const FVector& At, double Pace, double Height, double Over);
	/** It foams there within so many cm, by so much more (0 to 1). */
	void Foams(const FVector& At, double Over, double Up);
	/** A drop of a volume (cm3) has fallen in there: foam, and a small ring. */
	void Takes(const FVector& At, const FVector& Going, double Volume);

	/** Share of the liquid at rest that is there (0 to 1): the column is thinner and lower by the rest. */
	void Fills(double Share) { Filled = FMath::Clamp(Share, 0.0, 1.0); }
	/** Liquid that is drawn out of the surface, or falls back into it, makes so much of its usual foam (0 to 1); and what goes through the surface so much. */
	void Froths(double Share, double AtRods = 1.0)
	{
		Frothy = float(FMath::Clamp(Share, 0.0, 1.0));
		FrothyAtRods = float(FMath::Clamp(AtRods, 0.0, 1.0));
	}
	double GetFilled() const { return Filled; }

	/**
	 * Nothing keeps the column up any more, and it runs out over the floor. All that stands falls as one piece and turns at the floor into a sheet that flows out from the axis, as a broad jet does that meets a plate from above: the sheet is half as deep as the column is wide at the
	 * column's side, and by the distance from the axis less deep further out. That is the volume that has come down, as long as Out is Down.
	 */
	struct FSpill
	{
		/** How far what stands has come down (cm; it goes on once all of it is down, for the sheet flows on), and how far the sheet's edge is from the column's side by now, where nothing stops it (cm). */
		double Down = 0.0;
		double Out = 0.0;
		/** The sheet's depth, as a share of the one that it would have by that, and how far it has sunk into the floor (cm). */
		double Deep = 1.0;
		double Sunk = 0.0;
		/** For each of the grid's points about the axis: the way of the sheet's edge as a share of Out; the distance from the axis at which something stands in its way, or the floor ends (cm); and how far down it falls there (cm; 0: something stands there). */
		TArray<float> Shares;
		TArray<float> Ends;
		TArray<float> Falls;
	};
	/** Shows is to draw it that way from now on. Null: as it stands. */
	void Spills(const FSpill* Is);
	bool IsSpilt() const { return Spill.IsSet(); }
	/** Distance of the sheet's edge from the axis at a point about it (cm), and the depth of the liquid right behind that. */
	double GetEdge(int32 Point, double& OutDeep) const;
	/** Direction of a point of the grid about the axis (radians). */
	double GetAngle(int32 Point) const { return double(Angles[Point % Round]); }

	/** Distance of a place from the surface (cm; less than 0: inside), and the direction out of the column there. */
	double OffFrom(const FVector& P, FVector* OutWay = nullptr) const;
	/** Nothing but its own swell moves it. */
	bool IsCalm() const { return bCalm; }
	/** How far it reaches out of its profile at the most (cm). */
	double GetReach() const { return MostOut; }

	/** The surface as a grid of corners: Across round it (the last is the first again) times Down from the foot to the top. Every: only each so many-th of the grid's own points, both ways (1, 2 or 4). */
	struct FMesh
	{
		TArray<FVector> Corners;
		TArray<FVector> Normals;
		/** Direction up along the profile. */
		TArray<FVector> Along;
		/** Distance along the profile (cm), and angle about the axis (radians). */
		TArray<FVector2D> Places;
		/** How stirred it is there (0 to 1), and how far liquid that reaches out has displaced it (cm). */
		TArray<float> Stirs;
		TArray<float> Outs;
		/** Only while it runs out over the floor (Spills): how much liquid lies behind each corner (cm). */
		TArray<float> Deeps;
		TArray<int32> Triangles;
		int32 Across = 0;
		int32 Down = 0;
		int32 Every = 1;
	};
	void LaysMesh(FMesh& Mesh, int32 Every) const;
	void Shows(FMesh& Mesh);

	int32 GetRound() const { return Round; }
	int32 GetRows() const { return Rows; }
	/** Modes that are in use, and all of them. */
	int32 GetModes(bool bAll) const { return bAll ? Turns * Halves : TopTurn * TopHalf; }

private:
	struct FRow
	{
		/** Radius and height of the profile, and the direction in which the surface is displaced there. */
		double Wide = 0.0;
		double High = 0.0;
		double OutR = 1.0;
		double OutZ = 0.0;
		/** The height on the axis that this direction comes from, and how far from there the profile is. */
		double From = 0.0;
		double Off = 0.0;
		/** Distance along the profile (cm). */
		double Far = 0.0;
	};
	/** A place by the grid: its row and point (fractions of them), its angle, its distance along that row's direction from the axis, and that direction. */
	struct FOn
	{
		double Row = 0.0;
		double Point = 0.0;
		double Angle = 0.0;
		double Dist = 0.0;
		FVector Out = FVector::UpVector;
	};
	FOn FindsOn(const FVector& P) const;
	double PointOf(double Angle) const;
	double AngleOf(double Point) const;
	/** Works out what one step does to each mode. */
	void Learns(const FHow& How);
	/** The functions about the axis at an angle, and their derivatives by it. */
	void Crosses(double Angle, float* C, float* D) const;
	/** Raises Into to the height of a sphere's outer side over the profile, times Share, in all directions that meet it. Beyond (over 1): and to a slope from its rim down to so many times its radius. */
	void Covers(const FVector& At, double Wide, double Beyond, double Share, TArray<float>& Into);
	void Meets(double Seconds, TConstArrayView<FRod> Rods);
	void Reaches(double Seconds, TConstArrayView<FRod> Rods, const FHow& How);
	/** Adds a field over the grid to the modes' heights or velocities, without what is shorter than about Over (cm). */
	void Projects(const TArray<float>& From, double Over, TArray<float>& Into);
	void Blurs(TArray<float>& Is, float Share);
	void Stirs(double Row, double Point, double Over, float Up);
	void Waves(int32 Every);
	/** Displacement as it is shown at a point of the grid (cm). */
	float Shown(int32 Row, int32 Point) const;
	/** Where a point of the grid that is displaced by Off (cm) has got to with all that falls and runs out (FSpill), and how much liquid lies behind it there (cm). */
	FVector Spilt(const FRow& Row, int32 Point, double Off, double& OutDeep) const;
	/** Depth of the sheet so far from the axis (cm), and how far out (cm) what stood so high has flowed by now. */
	double DeepAt(double Far) const;
	double AwayOf(double High, double& OutOver, double& OutLies) const;
	/** Distance of a place outside from what there is of the surface about it, or from further off than that is looked at: Else, if that is more (cm). */
	double NearestOf(const FVector& P, double Else) const;
	/** The highest mode both ways that is still seen at a wave length of so many cm. */
	void Limits(double Shortest, int32& OutHalf, int32& OutTurn) const;

	FShape Shape;
	TArray<FRow> Profile;
	int32 Rows = 0;
	int32 Round = 0;
	/** The row in which the rounded top begins. */
	int32 FirstDome = 0;
	double Between = 3.0;
	double Long = 0.0;

	/** The points about the axis: angle, its cosine and sine, and the angle that each stands for. */
	double Toward = 0.0;
	double Closer = 1.0;
	TArray<float> Angles;
	TArray<float> Cosines;
	TArray<float> Sines;
	TArray<float> Spans;

	/** Modes: Turns about the axis (1, then cosine and sine of each angle) times Halves along the profile, stored by [Half * Turns + Turn]: height (cm) and velocity (cm/s). */
	int32 Turns = 0;
	int32 Halves = 0;
	TArray<float> Much;
	TArray<float> Goes;
	/** Wave number (1/cm), and 1 over the mode's norm (1/cm2). */
	TArray<float> Numbers;
	TArray<float> Norms;
	/** What one step makes of a mode's height and velocity. */
	TArray<float> Step[4];
	FHow Now;
	bool bLearnt = false;
	/** The modes that the swell is in: their numbers, their mean height (cm) and frequency (1/s), and the kick that each gets in a step (cm/s). */
	struct FSwell
	{
		int32 Mode = 0;
		float High = 0.f;
		float Beat = 0.f;
		float Kick = 0.f;
	};
	TArray<FSwell> Swells;
	bool bSwells = false;
	uint32 Seed = 1u;
	/** cos(k s) by [Half * Rows + Row], the functions about the axis by [Turn * Round + Point], and how much of them there is in a row, by [Row * Turns + Turn] (the rounded top has no room for the shorter ones). */
	TArray<float> Lengthwise;
	TArray<float> Crosswise;
	TArray<float> Fades;
	/** What a body does at a depth, by [Depth * modes + mode]: along the normal and across it. */
	TArray<float> Lifts;
	TArray<float> Shoves;
	/** So many modes both ways are in use. */
	int32 TopHalf = 0;
	int32 TopTurn = 0;
	/** Time that the waves are behind by, less than one step (s). */
	double Owed = 0.0;

	/** On the grid: the waves as last worked out, the reach and its speed, how far it is to go, how far solid things in it need it, and how stirred the surface is. */
	TArray<float> Wave;
	int32 WaveEvery = 0;
	TArray<float> Out;
	TArray<float> OutGoes;
	TArray<float> Wants;
	TArray<float> Solid;
	TArray<float> Stirred;
	TArray<float> Field;
	TArray<float> Lands;
	TArray<float> Scratch;
	TArray<float> Modes;
	TArray<float> Compact;
	TArray<FThrown> Thrown;
	TArray<FTouch> Touches;
	double Filled = 1.0;
	TOptional<FSpill> Spill;
	/** What bodies in it push its surface out by, everywhere alike (cm). */
	double Fuller = 0.0;
	double MostOut = 0.0;
	float MostStirred = 0.f;
	double Quiet = 0.0;
	double Clock = 0.0;
	bool bOut = false;
	bool bSolid = false;
	bool bCalm = true;
	float Frothy = 1.f, FrothyAtRods = 1.f;
};
