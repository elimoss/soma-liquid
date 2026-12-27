#pragma once

#include "CoreMinimal.h"

/** Points sorted into a grid of cubes, for finding the ones near a place many times over without looking at them all. */
struct FSomaFluidPointGrid
{
	struct FPoint
	{
		FVector3f At;
		int32 Index;
	};

	/** Sorts the points Indices name, which are at Positions[index]. */
	void Build(float InCell, TConstArrayView<int32> Indices, TConstArrayView<FVector3f> Positions)
	{
		Cell = InCell;
		Start.Reset();
		Points.Reset();
		Size = FIntVector::ZeroValue;
		if (Indices.Num() == 0)
		{
			return;
		}
		FBox3f Bounds(ForceInit);
		for (const int32 One : Indices)
		{
			Bounds += Positions[One];
		}
		for (;;)
		{
			Base = FIntVector(FMath::FloorToInt32(Bounds.Min.X / Cell), FMath::FloorToInt32(Bounds.Min.Y / Cell), FMath::FloorToInt32(Bounds.Min.Z / Cell));
			Size = FIntVector(FMath::FloorToInt32(Bounds.Max.X / Cell), FMath::FloorToInt32(Bounds.Max.Y / Cell), FMath::FloorToInt32(Bounds.Max.Z / Cell)) - Base + FIntVector(1, 1, 1);
			if (double(Size.X) * double(Size.Y) * double(Size.Z) <= 5.e5)
			{
				break;
			}
			Cell *= 1.5f;
		}
		// How many there are in the cubes before each; and then each point into the next place of its own.
		Start.Init(0, Size.X * Size.Y * Size.Z + 1);
		for (const int32 One : Indices)
		{
			++Start[CubeOf(CellOf(Positions[One])) + 1];
		}
		for (int32 c = 1; c < Start.Num(); ++c)
		{
			Start[c] += Start[c - 1];
		}
		TArray<int32> Next(Start.GetData(), Start.Num() - 1);
		Points.SetNumUninitialized(Indices.Num());
		for (const int32 One : Indices)
		{
			Points[Next[CubeOf(CellOf(Positions[One]))]++] = { Positions[One], One };
		}
	}

	/** Visits every point in the cubes within Radius of a place: some of them further off than that. */
	template <typename FVisit>
	void ForEachNear(const FVector3f& P, float Radius, FVisit&& Visit) const
	{
		if (Points.Num() == 0)
		{
			return;
		}
		const FIntVector Lo = CellOf(P - FVector3f(Radius)).ComponentMax(FIntVector::ZeroValue);
		const FIntVector Hi = CellOf(P + FVector3f(Radius)).ComponentMin(Size - FIntVector(1, 1, 1));
		for (int32 X = Lo.X; Lo.Z <= Hi.Z && X <= Hi.X; ++X)
		{
			for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
			{
				// (the cubes one above another are one after another: a column of them is one run)
				for (int32 i = Start[CubeOf(FIntVector(X, Y, Lo.Z))]; i < Start[CubeOf(FIntVector(X, Y, Hi.Z)) + 1]; ++i)
				{
					Visit(Points[i]);
				}
			}
		}
	}

private:
	float Cell = 1.f;
	/** The points of each cube, one cube after another: those of cube c are Points[Start[c] .. Start[c + 1]). */
	TArray<int32> Start;
	TArray<FPoint> Points;
	FIntVector Base = FIntVector::ZeroValue;
	FIntVector Size = FIntVector::ZeroValue;

	FIntVector CellOf(const FVector3f& P) const
	{
		return FIntVector(FMath::FloorToInt32(P.X / Cell), FMath::FloorToInt32(P.Y / Cell), FMath::FloorToInt32(P.Z / Cell)) - Base;
	}

	int32 CubeOf(const FIntVector& At) const
	{
		return (At.X * Size.Y + At.Y) * Size.Z + At.Z;
	}
};
