#pragma once

#include "CoreMinimal.h"
#include "SomaPillarSheet.h"

/**
 * Air bubbles in a wide column of liquid (USomaLiquidPillarComponent), and the flow in the column that they and the bodies in it drive. In the column's own space: Z is its axis, with the foot at 0; cm and seconds.
 *
 * The flow is incompressible and solved on a coarse staggered grid (some 9 cm a cell) in the cylinder: semi-Lagrangian advection, the buoyancy of the bubbles, bodies that set the liquid in and next to them to their own velocity, and a pressure projection by
 * red-black Gauss-Seidel with over-relaxation. The column's sides let nothing through and slow nothing down. It is stepped at 20 a second.
 *
 * A bubble rises through that flow at the terminal velocity for its size (Mendelson: U2 = 2.14 s / d + 0.505 g d), zigzags as bubbles of over 1 mm do, goes round bodies, and is gone where it comes to the surface.
 */
class FSomaPillarBubbles
{
public:
	/** Something as clear as the liquid that goes through it and takes the bubbles along that it meets: its middle, half of its length in the direction that it has, and what the liquid does in it (cm/s; zero: there is none). They get all of that on its middle line and less further off, a third of it at Wide (cm). */
	struct FSwirl
	{
		FVector At = FVector::ZeroVector;
		FVector Along = FVector::ZeroVector;
		FVector Goes = FVector::ZeroVector;
		double Wide = 18.0;
	};

	struct FHow
	{
		/** So many bubbles are in the column at a time, and their mean radius (cm). */
		int32 Many = 160;
		double Size = 0.7;
		/** How fast they rise, by what physics gives (1), and which share of that they also drift outward by: the column's own gravity points to its axis. */
		double Rises = 1.0;
		double Outward = 0.16;
		/** Each stands for so many of its kind as it drives the flow. */
		double Drives = 45.0;
		/** They come out of a disc of this share of the column's radius at its foot. */
		double From = 0.55;
		/** Kinematic viscosity of the liquid (cm2/s). */
		double Thick = 0.01;
		FSwirl Swirl;
	};

	struct FBubble
	{
		FVector At = FVector::ZeroVector;
		FVector Goes = FVector::ZeroVector;
		float Size = 0.5f;
		/** The phase and the direction of its zigzag (radians), and its age (s). */
		float Phase = 0.f;
		float Way = 0.f;
		float Age = 0.f;
	};

	/** For a column of this shape. The bubbles that there are stay. */
	void Lays(const FSomaPillarSheet::FShape& Shape);
	bool IsLaid() const { return CellsZ > 0; }

	/** Rods: the bodies in the column. Off: distance of a place from the column's surface (less than 0: inside). bFlows: off, the flow isn't solved, and the bubbles only drift (a tenth of the cost). */
	void Steps(double Seconds, TConstArrayView<FSomaPillarSheet::FRod> Rods, const FHow& How, bool bFlows, TFunctionRef<double(const FVector&)> Off, TFunctionRef<double()> Chance);

	/** As many as are there after a while, at once: for a column that has stood there all along. */
	void Fills(const FHow& How, TFunctionRef<double()> Chance);
	/** Air that is dragged under or breathed out: so many bubbles within Over cm of a place, with a velocity. */
	void Bursts(const FVector& At, const FVector& Going, double Over, int32 Many, double Size, TFunctionRef<double()> Chance);
	void Empties() { Bubbles.Reset(); }

	const TArray<FBubble>& Get() const { return Bubbles; }
	/** Where bubbles have come to the surface in the last call. */
	const TArray<FBubble>& GetGone() const { return Gone; }
	/** Velocity of the liquid at a place (cm/s). */
	FVector FlowAt(const FVector& P) const;

	/** All of them as one mesh of round bodies, for Most at the most. What isn't there has no size. */
	struct FMesh
	{
		TArray<FVector> Corners;
		TArray<FVector> Normals;
		TArray<int32> Triangles;
		int32 Most = 0;
		/** With 42 corners each in place of 12, for whoever sees them from close by. Said before it is laid. */
		bool bRound = false;
	};
	void LaysMesh(FMesh& Mesh, int32 Most) const;
	/** Eye: where they are seen from, if that is close to them: those right before it are left out. */
	void Shows(FMesh& Mesh, const FVector* Eye = nullptr) const;

private:
	int32 Cell(int32 X, int32 Y, int32 Z) const { return (Z * CellsY + Y) * CellsX + X; }
	float Of(const TArray<float>& Is, double X, double Y, double Z) const;
	void Flows(double Seconds, TConstArrayView<FSomaPillarSheet::FRod> Rods, const FHow& How);

	FSomaPillarSheet::FShape Shape;
	/** The grid: its cells with a border of one all round, their size (cm), and the corner that it begins at. */
	int32 CellsX = 0;
	int32 CellsY = 0;
	int32 CellsZ = 0;
	double Wide = 9.0;
	FVector Corner = FVector::ZeroVector;
	/** 1: liquid; 0: nothing. */
	TArray<float> Open;
	/** Velocities on the lower face of each cell, along X, Y and Z; and those of the step before. */
	TArray<float> Along[3];
	TArray<float> Was;
	TArray<float> Next[3];
	TArray<float> Press;
	/** The cells that liquid is in, those of one color before those of the other, and how many are of the first. */
	TArray<int32> Wet;
	int32 FirstColor = 0;
	double Owed = 0.0;
	double Clock = 0.0;
	double Due = 0.0;

	TArray<FBubble> Bubbles;
	TArray<FBubble> Gone;
};
