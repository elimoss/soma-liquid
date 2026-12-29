#include "SomaThickCoatLay.h"

#include "Async/ParallelFor.h"
#include "Containers/HashTable.h"
#include "Hash/xxhash.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "SomaWetMapGpu.h"

namespace
{
	/** The number that stands for none (SomaThickCoat.usf, NONE), and how many neighbours and texels a cell has at the most. */
	constexpr uint32 SomaThickNone = 0xFFFFFFFFu;
	constexpr int32 SomaThickNextMost = 8, SomaThickTexelsMost = 8;
	/** How many runs there may be (their numbers have to go into 8 bits, and one of those stands for none), how many cells the way of each has, and how far apart those are (cm; SomaThickCoat.usf, RUN_CELLS and RUN_STEP). */
	constexpr int32 SomaThickRunsMost = 254, SomaThickRunCells = 64;
	constexpr float SomaThickRunStep = 1.25f;
	constexpr uint32 SomaThickRunNone = 255u;
	/** How many cells and voxels there may be: their numbers have to go into 16 and 24 bits (the cells come to 0.7 for each square of the least distance at the most). */
	constexpr double SomaThickCellsMost = 60000.0, SomaThickVoxelsMost = 10.0e6;
	/** What has its other side no further than this behind it is something thin, cloth for the most part, and so far from its hem the coat on it gets thinner (cm). */
	constexpr float SomaThickThin = 0.7f, SomaThickHems = 1.4f;
	/** So far round a cell what lies there says whether it is in a hollow, and so much more of a coat it gets at the most (cm; SomaThickCoat.usf, HOLLOW_MOST). */
	constexpr float SomaThickHollows = 3.2f, SomaThickHollowMost = 1.6f;

	/** Points, found by where they are: in a grid of cubes. */
	class FSomaThickGrid
	{
	public:
		FSomaThickGrid(const FBox3f& Box, float Least)
			: From(Box.Min)
		{
			const FVector3f Size = Box.GetSize();
			Wide = FMath::Max(Least, 0.01f);
			const double Cubes = (double(Size.X) / double(Wide) + 1.0) * (double(Size.Y) / double(Wide) + 1.0) * (double(Size.Z) / double(Wide) + 1.0);
			Wide *= float(FMath::Max(1.0, FMath::Pow(Cubes / 8.0e6, 1.0 / 3.0)));
			Num = FIntVector(FMath::CeilToInt32(Size.X / Wide) + 1, FMath::CeilToInt32(Size.Y / Wide) + 1, FMath::CeilToInt32(Size.Z / Wide) + 1);
			First.Init(INDEX_NONE, Num.X * Num.Y * Num.Z);
		}

		int32 Add(const FVector3f& P)
		{
			const FIntVector C = CubeOf(P);
			int32& Head = First[(C.Z * Num.Y + C.Y) * Num.X + C.X];
			Next.Add(Head);
			Head = At.Add(P);
			return Head;
		}

		/** Do(which, the square of how far it is) for each point within that distance, until it says false. */
		template <typename FDo>
		void Each(const FVector3f& P, float Within, FDo&& Do) const
		{
			const FIntVector A = CubeOf(P - FVector3f(Within)), B = CubeOf(P + FVector3f(Within));
			for (int32 z = A.Z; z <= B.Z; ++z)
			{
				for (int32 y = A.Y; y <= B.Y; ++y)
				{
					for (int32 x = A.X; x <= B.X; ++x)
					{
						for (int32 i = First[(z * Num.Y + y) * Num.X + x]; i != INDEX_NONE; i = Next[i])
						{
							const float Far = FVector3f::DistSquared(At[i], P);
							if (Far < Within * Within && !Do(i, Far))
							{
								return;
							}
						}
					}
				}
			}
		}

		const TArray<FVector3f>& Points() const { return At; }

	private:
		FIntVector CubeOf(const FVector3f& P) const
		{
			return FIntVector(FMath::Clamp(FMath::FloorToInt32((P.X - From.X) / Wide), 0, Num.X - 1), FMath::Clamp(FMath::FloorToInt32((P.Y - From.Y) / Wide), 0, Num.Y - 1), FMath::Clamp(FMath::FloorToInt32((P.Z - From.Z) / Wide), 0, Num.Z - 1));
		}

		FVector3f From;
		float Wide = 1.f;
		FIntVector Num = FIntVector(1, 1, 1);
		TArray<int32> First;
		TArray<int32> Next;
		TArray<FVector3f> At;
	};

	/** A random place on the mesh: which triangle, and where on it (shares of its second and third corner). */
	struct FSomaThickDart
	{
		int32 Face;
		FVector2f Share;

		template <typename FNumber>
		FNumber Of(const FSomaWetMapMesh& Mesh, const TArray<FNumber>& Each) const
		{
			const uint32* const Corner = &Mesh.Triangles[3 * Face];
			return Each[Corner[0]] * (1.f - Share.X - Share.Y) + Each[Corner[1]] * Share.X + Each[Corner[2]] * Share.Y;
		}
	};

	/** A direction as two numbers of 16 bits (SomaThickCoat.usf, FacesOf). */
	uint32 SomaThickPacked(const FVector3f& Facing)
	{
		const FVector3f N = Facing / FMath::Max(FMath::Abs(Facing.X) + FMath::Abs(Facing.Y) + FMath::Abs(Facing.Z), 1.e-6f);
		FVector2f F(N.X, N.Y);
		if (N.Z < 0.f)
		{
			F = FVector2f((1.f - FMath::Abs(N.Y)) * (N.X >= 0.f ? 1.f : -1.f), (1.f - FMath::Abs(N.X)) * (N.Y >= 0.f ? 1.f : -1.f));
		}
		return uint32(FMath::RoundToInt32((0.5f * F.X + 0.5f) * 65535.f)) | (uint32(FMath::RoundToInt32((0.5f * F.Y + 0.5f) * 65535.f)) << 16);
	}

	float SomaThickHash(int32 X, int32 Y, int32 Z)
	{
		uint32 H = (uint32(X) * 73856093u) ^ (uint32(Y) * 19349663u) ^ (uint32(Z) * 83492791u);
		H = (H ^ (H >> 15)) * 2246822519u;
		H = (H ^ (H >> 13)) * 3266489917u;
		return float((H ^ (H >> 16)) & 0xFFFFu) / 65535.f;
	}

	/** Even noise (0 to 1), a lump to a unit of length. */
	float SomaThickNoise(const FVector3f& P)
	{
		const FIntVector I(FMath::FloorToInt32(P.X), FMath::FloorToInt32(P.Y), FMath::FloorToInt32(P.Z));
		const auto Eased = [](float F) { return F * F * (3.f - 2.f * F); };
		const FVector3f F(Eased(P.X - float(I.X)), Eased(P.Y - float(I.Y)), Eased(P.Z - float(I.Z)));
		float Sum = 0.f;
		for (int32 k = 0; k < 8; ++k)
		{
			const int32 X = k & 1, Y = (k >> 1) & 1, Z = k >> 2;
			Sum += SomaThickHash(I.X + X, I.Y + Y, I.Z + Z) * (X ? F.X : 1.f - F.X) * (Y ? F.Y : 1.f - F.Y) * (Z ? F.Z : 1.f - F.Z);
		}
		return Sum;
	}

	/** A number from 0 to 1 in 8 bits. (Noise lies mostly round its middle: it is drawn out from there.) */
	uint32 SomaThickByte(float Is)
	{
		return uint32(FMath::RoundToInt32(255.f * FMath::Clamp(Is, 0.f, 1.f)));
	}

	uint32 SomaThickChance(float Noise)
	{
		return SomaThickByte(0.5f + 1.9f * (Noise - 0.5f));
	}

	/** The ways that the runs of a coat go. */
	struct FSomaThickWays
	{
		/** For each: how long it is and how wide its run (cm), and two random numbers; and the cells that it goes over, SomaThickRunCells to a way. */
		TArray<FVector4f> Runs;
		TArray<uint32> Cells;
		/** The points of all of them, one after another, SomaThickRunStep apart; and for each which way it is on, and which point of that. */
		TArray<FVector3f> Points;
		TArray<FIntPoint> Of;
	};

	/**
	 * Lays out ways down a surface, as many as fit it: from cells all over it that are at least 5 cm apart, each to where the surface is level, or ends, or the way is as long as it was meant to be. Down: for each cell, which way is down there in the reference pose.
	 * Whole: how many cells there are; At: SomaThickCoat.usf, CellAt.
	 */
	void SomaThickLayWays(const FSomaThickGrid& Cells, TConstArrayView<FVector3f> Faces, TConstArrayView<FVector3f> Down, TConstArrayView<FVector4f> At, float Least, double Skin, FSomaThickWays& Out)
	{
		const TArray<FVector3f>& Where = Cells.Points();
		const int32 Num = At.Num(), Most = FMath::Clamp(FMath::RoundToInt32(Skin / 95.0), 0, SomaThickRunsMost);
		const auto NearestTo = [&](const FVector3f& P, const FVector3f& N, float Within)
		{
			int32 Best = INDEX_NONE;
			float Nearest = MAX_flt;
			Cells.Each(P, Within, [&](int32 i, float Far)
			{
				if (i < Num && Far < Nearest && (Faces[i] | N) > 0.1f)
				{
					Nearest = Far;
					Best = i;
				}
				return true;
			});
			return Best;
		};
		FRandomStream Random(11);
		TArray<int32> Order;
		Order.SetNumUninitialized(Num);
		for (int32 i = 0; i < Num; ++i)
		{
			Order[i] = i;
		}
		for (int32 i = Num - 1; i > 0; --i)
		{
			Order.Swap(i, Random.RandRange(0, i));
		}
		TArray<FVector3f> Begins, Way;
		TArray<int32> Over;
		for (const int32 First : Order)
		{
			if (Out.Runs.Num() >= Most)
			{
				break;
			}
			if (At[First].W < 0.9f || Begins.ContainsByPredicate([&](const FVector3f& Each) { return FVector3f::DistSquared(Each, Where[First]) < 25.f; }))
			{
				continue;
			}
			const float Long = 22.f + 56.f * FMath::Pow(Random.GetFraction(), 1.3f), Wide = 3.1f + 2.f * Random.GetFraction();
			FVector3f P = Where[First], N = Faces[First], Goes = Down[First];
			int32 Now = First;
			Way.Reset();
			Over.Reset();
			Way.Add(P);
			Over.Add(Now);
			while (Way.Num() < SomaThickRunCells && SomaThickRunStep * float(Way.Num() - 1) < Long)
			{
				Goes = 0.7f * Goes + 0.3f * Down[Now];
				const FVector3f On = Goes - N * (Goes | N), To = On.GetSafeNormal();
				if (On.SizeSquared() < 0.0144f)
				{
					break;
				}
				// (the next point; and where there is no surface, one further on: over a joint of a mannequin, or an edge between two pieces of a mesh)
				int32 Then = INDEX_NONE;
				FVector3f There = P;
				for (const float Hop : { 1.f, 2.2f, 3.4f, 4.6f })
				{
					There = P + To * (Hop * SomaThickRunStep);
					Then = NearestTo(There, N, (Hop < 3.f ? 1.8f : 2.8f) * Least);
					if (Then != INDEX_NONE && ((Where[Then] - P) | To) > 0.3f * SomaThickRunStep)
					{
						break;
					}
					Then = INDEX_NONE;
				}
				if (Then == INDEX_NONE)
				{
					break;
				}
				There -= Faces[Then] * ((There - Where[Then]) | Faces[Then]);
				const int32 Steps = FMath::Max(FMath::RoundToInt32(FVector3f::Dist(P, There) / SomaThickRunStep), 1);
				for (int32 k = 1; k <= Steps && Way.Num() < SomaThickRunCells; ++k)
				{
					Way.Add(FMath::Lerp(P, There, float(k) / float(Steps)));
					Over.Add(2 * k > Steps ? Then : Now);
				}
				P = There;
				N = Faces[Then];
				Now = Then;
			}
			if (Way.Num() < 12)
			{
				continue;
			}
			// (evened out, for the cells lie irregularly)
			for (int32 Turn = 0; Turn < 6; ++Turn)
			{
				FVector3f Before = Way[0];
				for (int32 k = 1; k + 1 < Way.Num(); ++k)
				{
					const FVector3f Was = Way[k];
					Way[k] = 0.5f * Was + 0.25f * (Before + Way[k + 1]);
					Before = Was;
				}
			}
			const int32 Run = Out.Runs.Emplace(SomaThickRunStep * float(Way.Num() - 1), Wide, Random.GetFraction(), Random.GetFraction());
			Begins.Add(Where[First]);
			for (int32 k = 0; k < SomaThickRunCells; ++k)
			{
				Out.Cells.Add(uint32(Over[FMath::Min(k, Over.Num() - 1)]));
			}
			for (int32 k = 0; k < Way.Num(); ++k)
			{
				Out.Points.Add(Way[k]);
				Out.Of.Emplace(Run, k);
			}
		}
	}

	/** Two vertices in one place face the same way up to a degree (the cosine): so a crease parts by a fiftieth of the coat's thickness at the most before it is one. */
	constexpr float SomaThickAlike = 0.99985f;
	/** A way out of the mesh is of use to a triangle as long as the triangle faces it at all: to 83 degrees (the cosine). */
	constexpr float SomaThickFacesIt = 0.12f;
	/** How many entries of the table one place may have: more than that would be more than are looked through. */
	constexpr int32 SomaThickEntriesMost = 16;

	/** A corner of a triangle, as the place sees it that it lies in. */
	struct FSomaThickCorner
	{
		int32 Vertex;
		/** The places of the triangle's other two corners: the next one round it, and the one before this. */
		int32 Next;
		int32 Before;
		/** Which way the triangle faces (0: it has no area), which way it lies from here, and how wide it is here (radians). */
		FVector3f Faces;
		FVector3f Lies;
		float Angle;
	};

	/** Which vertices lie in one place: for each of them the first one that does. */
	TArray<int32> SomaThickPlaces(TConstArrayView<FVector3f> At)
	{
		// (What is no further apart than a twentieth of a millimetre is one place. The cubes that places are found by are four times as wide.)
		constexpr float Same = 0.005f, Cube = 0.02f;
		const int32 Num = At.Num();
		const auto CubeOf = [](const FVector3f& P) { return FIntVector(FMath::FloorToInt32(P.X / Cube), FMath::FloorToInt32(P.Y / Cube), FMath::FloorToInt32(P.Z / Cube)); };
		FHashTable Found(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(Num, 16))), uint32(Num));
		TArray<int32> Out;
		Out.Init(INDEX_NONE, Num);
		for (int32 v = 0; v < Num; ++v)
		{
			const FIntVector A = CubeOf(At[v] - FVector3f(Same)), B = CubeOf(At[v] + FVector3f(Same)), Own = CubeOf(At[v]);
			int32& First = Out[v];
			for (int32 z = A.Z; z <= B.Z && First == INDEX_NONE; ++z)
			{
				for (int32 y = A.Y; y <= B.Y && First == INDEX_NONE; ++y)
				{
					for (int32 x = A.X; x <= B.X && First == INDEX_NONE; ++x)
					{
						for (uint32 i = Found.First(Murmur32({ uint32(x), uint32(y), uint32(z) })); Found.IsValid(i) && First == INDEX_NONE; i = Found.Next(i))
						{
							First = FVector3f::DistSquared(At[int32(i)], At[v]) <= Same * Same ? int32(i) : INDEX_NONE;
						}
					}
				}
			}
			if (First == INDEX_NONE)
			{
				First = v;
				Found.Add(Murmur32({ uint32(Own.X), uint32(Own.Y), uint32(Own.Z) }), uint32(v));
			}
		}
		return Out;
	}

	/**
	 * Sorts the corners of one place into fans: what hangs together there, by triangles that share an edge and by vertices that have several triangles. Each fan is a piece of surface of its own, and only within one can a coat part. Out: for each corner the number of its fan. How many there are.
	 */
	int32 SomaThickFans(TConstArrayView<FSomaThickCorner> Here, TArray<int32, TInlineAllocator<32>>& Out)
	{
		const int32 Num = Here.Num();
		Out.SetNumUninitialized(Num);
		for (int32 i = 0; i < Num; ++i)
		{
			Out[i] = i;
		}
		const auto Joins = [&Out](int32 A, int32 B)
		{
			for (const int32 To = Out[A], Was = Out[B]; int32& Each : Out)
			{
				Each = Each == Was ? To : Each;
			}
		};
		// An edge that leads away from here on one triangle leads back on the next. Where more than two share an edge, as where the two sides of a sheet without a thickness lie in one place, each goes on in the one that faces most nearly as it does.
		struct FPair
		{
			int32 A;
			int32 B;
			float Alike;
		};
		TArray<FPair, TInlineAllocator<64>> Pairs;
		for (int32 i = 0; i < Num; ++i)
		{
			for (int32 j = 0; j < Num; ++j)
			{
				if (i < j && Here[i].Vertex == Here[j].Vertex)
				{
					Joins(i, j);
				}
				if (i != j && Here[i].Next == Here[j].Before)
				{
					Pairs.Add({ i, j, Here[i].Faces | Here[j].Faces });
				}
			}
		}
		Pairs.StableSort([](const FPair& X, const FPair& Y) { return X.Alike > Y.Alike; });
		TArray<bool, TInlineAllocator<32>> Away, Back;
		Away.SetNumZeroed(Num);
		Back.SetNumZeroed(Num);
		for (const FPair& Each : Pairs)
		{
			if (!Away[Each.A] && !Back[Each.B])
			{
				Away[Each.A] = Back[Each.B] = true;
				Joins(Each.A, Each.B);
			}
		}
		// (Some meshes have triangles beside each other that go round in opposite ways.)
		for (int32 i = 0; i < Num; ++i)
		{
			for (int32 j = i + 1; j < Num; ++j)
			{
				if (Here[i].Next == Here[j].Next && !Away[i] && !Away[j])
				{
					Away[i] = Away[j] = true;
					Joins(i, j);
				}
				if (Here[i].Before == Here[j].Before && !Back[i] && !Back[j])
				{
					Back[i] = Back[j] = true;
					Joins(i, j);
				}
			}
		}
		int32 Fans = 0;
		TArray<int32, TInlineAllocator<32>> Known;
		for (int32& Each : Out)
		{
			const int32 Was = Known.Find(Each);
			Each = Was != INDEX_NONE ? Was : Known.Add(Each);
			Fans = Known.Num();
		}
		return Fans;
	}

	/** How near the triangle of a fan that faces a way least is to it (the cosine). */
	float SomaThickLeast(TConstArrayView<FSomaThickCorner> Fan, const FVector3f& Way)
	{
		float Is = 1.f;
		for (const FSomaThickCorner& Each : Fan)
		{
			Is = Each.Faces.IsZero() ? Is : FMath::Min(Is, Each.Faces | Way);
		}
		return Is;
	}

	/**
	 * The way out for a fan in which the ways that its vertices face don't do: the one that the triangle which faces it least still faces the most. At the rim of something thin, where two sides face away from each other, many are alike in that, and of those it is the one that leads away from the
	 * triangles. Found by going from a few ways step by step to better ones.
	 */
	FVector3f SomaThickWayOut(TConstArrayView<FSomaThickCorner> Fan, const FVector3f& Mean)
	{
		FVector3f Off = FVector3f::ZeroVector, All = FVector3f::ZeroVector;
		float Angles = 0.f;
		for (const FSomaThickCorner& Each : Fan)
		{
			Off -= Each.Lies * Each.Angle;
			All += Each.Faces * Each.Angle;
			Angles += Each.Angle;
		}
		Off *= 0.25f / FMath::Max(Angles, 1.e-4f);
		FVector3f Best = Mean;
		float Worth = -MAX_flt;
		for (const FVector3f& From : { Off, All, Mean })
		{
			FVector3f Way = From.GetSafeNormal(1.e-6f);
			for (int32 k = 0; k < 40 && !Way.IsZero(); ++k)
			{
				const float Least = SomaThickLeast(Fan, Way), Is = Least + (Off | Way);
				if (Is > Worth)
				{
					Worth = Is;
					Best = Way;
				}
				// (toward those that face it least, the fewer of them the later it is)
				const float Sharp = k < 10 ? 4.f : k < 20 ? 12.f : k < 30 ? 36.f : 100.f, Step = k < 10 ? 1.2f : k < 20 ? 0.5f : k < 30 ? 0.2f : 0.08f;
				FVector3f To = FVector3f::ZeroVector;
				float Sum = 0.f;
				for (const FSomaThickCorner& Each : Fan)
				{
					const float Counts = Each.Faces.IsZero() ? 0.f : FMath::Exp(-Sharp * ((Each.Faces | Way) - Least));
					To += Each.Faces * Counts;
					Sum += Counts;
				}
				To = To / FMath::Max(Sum, 1.e-6f) + Off;
				Way = (Way + (To - Way * (To | Way)) * Step).GetSafeNormal(1.e-6f);
			}
		}
		return Best;
	}

	/** The corners of a mesh's triangles, sorted by the place that they lie in. */
	struct FSomaThickCorners
	{
		/** For each vertex the first one that lies in its place, which stands for the place. */
		TArray<int32> PlaceOf;
		/** For each vertex where the corners of its place begin in All, and one more for where the last ones end. Only a vertex that stands for a place has any, and only if the coat could part there. */
		TArray<int32> First;
		TArray<FSomaThickCorner> All;

		TConstArrayView<FSomaThickCorner> At(int32 Place) const
		{
			return MakeArrayView(All).Slice(First[Place], First[Place + 1] - First[Place]);
		}
	};

	/**
	 * The corners round those places of a mesh where the coat could part: where vertices face different ways. On what bones move that is all, for what is skin has the ways that its maker gave it. On a cloth, whose sides lie close together, also those where a vertex faces into one of its triangles: the
	 * coat would sink through the cloth there.
	 */
	FSomaThickCorners SomaThickCornersOf(const FSomaThickCoatMesh::FDrawn& Drawn, bool bByBones)
	{
		const int32 Vertices = Drawn.At.Num(), Triangles = Drawn.Triangles.Num() / 3;
		FSomaThickCorners Out;
		Out.PlaceOf = SomaThickPlaces(Drawn.At);
		const auto PlaceOf = [&Out](uint32 v) { return Out.PlaceOf[int32(v)]; };
		TArray<bool> Sees;
		Sees.SetNumZeroed(Vertices);
		for (int32 v = 0; v < Vertices; ++v)
		{
			Sees[PlaceOf(v)] |= (Drawn.Faces[v] | Drawn.Faces[PlaceOf(v)]) <= SomaThickAlike;
		}
		TArray<FVector3f> Sides;
		Sides.SetNumZeroed(Triangles);
		for (int32 t = 0; t < Triangles; ++t)
		{
			const uint32* const C = &Drawn.Triangles[3 * t];
			Sides[t] = ((Drawn.At[C[2]] - Drawn.At[C[0]]) ^ (Drawn.At[C[1]] - Drawn.At[C[0]])).GetSafeNormal(1.e-10f);
			for (int32 k = 0; !bByBones && k < 3 && !Sides[t].IsZero(); ++k)
			{
				Sees[PlaceOf(C[k])] |= (Drawn.Faces[C[k]] | Sides[t]) < SomaThickFacesIt;
			}
		}
		// Do(the triangle, which of its corners) for each corner at such a place. (A triangle with two corners in one place is only a line, and belongs to no surface.)
		const auto Each = [&](auto&& Do)
		{
			for (int32 t = 0; t < Triangles; ++t)
			{
				const uint32* const C = &Drawn.Triangles[3 * t];
				const bool bWhole = PlaceOf(C[0]) != PlaceOf(C[1]) && PlaceOf(C[1]) != PlaceOf(C[2]) && PlaceOf(C[2]) != PlaceOf(C[0]);
				for (int32 k = 0; bWhole && k < 3; ++k)
				{
					if (Sees[PlaceOf(C[k])])
					{
						Do(t, k);
					}
				}
			}
		};
		Out.First.SetNumZeroed(Vertices + 1);
		Each([&](int32 t, int32 k) { ++Out.First[PlaceOf(Drawn.Triangles[3 * t + k]) + 1]; });
		for (int32 v = 0; v < Vertices; ++v)
		{
			Out.First[v + 1] += Out.First[v];
		}
		Out.All.SetNumUninitialized(Out.First.Last());
		TArray<int32> Next = Out.First;
		Each([&](int32 t, int32 k)
		{
			const uint32 v = Drawn.Triangles[3 * t + k], Then = Drawn.Triangles[3 * t + (k + 1) % 3], Before = Drawn.Triangles[3 * t + (k + 2) % 3];
			const FVector3f A = (Drawn.At[Then] - Drawn.At[v]).GetSafeNormal(1.e-10f), B = (Drawn.At[Before] - Drawn.At[v]).GetSafeNormal(1.e-10f);
			Out.All[Next[PlaceOf(v)]++] = { int32(v), PlaceOf(Then), PlaceOf(Before), Sides[t], (A + B).GetSafeNormal(1.e-6f, A), FMath::Acos(FMath::Clamp(A | B, -1.f, 1.f)) };
		});
		return Out;
	}

	/** One piece of surface at a place (SomaThickFans), and which way the coat goes there. */
	struct FSomaThickFan
	{
		TArray<FSomaThickCorner, TInlineAllocator<32>> Corners;
		TArray<int32, TInlineAllocator<16>> Vertices;
		/** The ways that its vertices face, those that are alike once. */
		TArray<FVector3f, TInlineAllocator<8>> Ways;
		/** The way that they have in common, and whether it is the mean of theirs. */
		FVector3f Way = FVector3f::ZeroVector;
		bool bMean = false;

		/** Of the corners Here at a place those of one fan, by what SomaThickFans has said about each. */
		FSomaThickFan(const FSomaThickCoatMesh::FDrawn& Drawn, TConstArrayView<FSomaThickCorner> Here, TConstArrayView<int32> FanOf, int32 Fan)
		{
			for (int32 i = 0; i < Here.Num(); ++i)
			{
				if (FanOf[i] == Fan)
				{
					const FVector3f& Its = Drawn.Faces[Here[i].Vertex];
					Corners.Add(Here[i]);
					Vertices.AddUnique(Here[i].Vertex);
					if (!Ways.ContainsByPredicate([&Its](const FVector3f& Each) { return (Each | Its) > SomaThickAlike; }))
					{
						Ways.Add(Its);
						Way += Its;
					}
				}
			}
			// (The mean of the ways that its vertices face does if all its triangles face it.)
			Way = Way.GetSafeNormal(1.e-3f);
			bMean = SomaThickLeast(Corners, Way) > SomaThickFacesIt;
			Way = bMean ? Way : SomaThickWayOut(Corners, Way);
			Way = Way.IsZero() ? Ways[0] : Way;
		}

		/**
		 * How far the coat stands out along that way for each cm that it does elsewhere. In a hollow the coat of the one side meets that of the other: it is as thick there as on both of them if it stands out by so much more. On a ridge it gets thinner, as a liquid does. Where there is no way that all of its
		 * triangles face, it stands out the less the more one of them faces away. Rises: how steeply the surface round the place rises along the way (the mean of the sines, below 0 on a ridge).
		 */
		float Stands(float Rises) const
		{
			if (!bMean)
			{
				return FMath::Clamp(1.f + 2.f * SomaThickLeast(Corners, Way), 0.2f, 1.f);
			}
			float Nearest = 1.f;
			for (const FVector3f& Each : Ways)
			{
				Nearest = FMath::Min(Nearest, Each | Way);
			}
			// (0.64: the mean of a sine.)
			const float Aslant = FMath::Sqrt(FMath::Max(1.f - FMath::Square(Nearest), 0.01f)), Hollow = FMath::Clamp(Rises / (0.64f * Aslant), 0.f, 1.f);
			return FMath::Lerp(1.f, 1.f / FMath::Max(Nearest, 0.5f), Hollow);
		}
	};

	/** One of a mesh's creases, before it is in the table (FSomaThickCoatLay::Creases). */
	struct FSomaThickCrease
	{
		FVector3f At;
		FVector3f Way;
		/** The two W: what turns the way, or which vertex it is for. */
		FVector2f Told;
		/** The vertex that it is for (on what bones move, the one whose bones they are), and how many like it have been made one with it. */
		int32 Vertex;
		int32 Of;
		int32 Lod;
	};

	/** The creases that a fan leaves on what bones move: one way for all of its vertices, in the reference pose. (The bones are those of one of these vertices, and not those of a cell: beside a crease of one piece of a mannequin lies the next piece, which turns otherwise.) */
	void SomaThickAddByBones(const FSomaThickCoatMesh::FDrawn& Drawn, const FSomaThickFan& Fan, const FVector3f& Way, int32 Lod, TArray<FSomaThickCrease>& Out)
	{
		for (const int32 v : Fan.Vertices)
		{
			if (!Out.ContainsByPredicate([&](const FSomaThickCrease& Each) { return Each.At == Drawn.At[v] && Each.Way == Way; }))
			{
				Out.Add({ Drawn.At[v], Way, FVector2f::ZeroVector, Fan.Vertices[0], 1, Lod });
			}
		}
	}

	/** And those on any other mesh, as a cloth: one for each of its vertices, with the way along the vertex's own three axes, which turn as the cloth does there. */
	void SomaThickAddByAxes(const FSomaThickCoatMesh::FDrawn& Drawn, const FSomaThickFan& Fan, const FVector3f& Way, int32 Lod, TArray<FSomaThickCrease>& Out)
	{
		for (const int32 v : Fan.Vertices)
		{
			const FVector3f& N = Drawn.Faces[v];
			const FVector4f& T = Drawn.Tangents[v];
			FVector3f X = (FVector3f(T) - N * (FVector3f(T) | N)).GetSafeNormal(1.e-6f), Y;
			if (X.IsZero())
			{
				N.FindBestAxisVectors(X, Y);
			}
			Y = (N ^ X) * (T.W < 0.f ? -1.f : 1.f);
			const FVector3f Its(Way | X, Way | Y, Way | N);
			const FVector2f Told = FSomaThickCoatLay::CreaseTold(N, Drawn.UV[v]);
			// (Two of a place that face the same way and are in the same place of the texture, as on both sides of a seam between a left and a right that share one, can't be told apart. They have the mean of the two, and as they mirror each other that is what each of them has.)
			FSomaThickCrease* const Like = Out.FindByPredicate([&](const FSomaThickCrease& Each) { return Each.At == Drawn.At[v] && Each.Told == Told; });
			if (Like)
			{
				Like->Way = (Like->Way * float(Like->Of) + Its) / float(Like->Of + 1);
				++Like->Of;
			}
			else
			{
				Out.Add({ Drawn.At[v], Its, Told, v, 1, Lod });
			}
		}
	}

	/** Puts a mesh's creases into the table. At least three quarters of the slots stay free, so that a place is found within a few, and that there is none is known as soon. False: some place has no slot near enough to where it is looked for. */
	bool SomaThickFillCreases(TConstArrayView<FSomaThickCrease> All, TArray<FVector4f>& Out)
	{
		for (int32 Slots = FMath::Max(int32(FMath::RoundUpToPowerOfTwo(uint32(4 * All.Num()))), FSomaThickCoatLay::CreaseRow); Slots <= (1 << 22); Slots *= 2)
		{
			bool bFits = true;
			Out.Init(FVector4f(0.f, 0.f, 0.f, 0.f), 2 * Slots);
			for (int32 i = 0; bFits && i < All.Num(); ++i)
			{
				const uint32 From = FSomaThickCoatLay::CreaseSlot(All[i].At, All[i].Told.Y);
				bFits = false;
				for (int32 k = 0; !bFits && k < FSomaThickCoatLay::CreaseTries; ++k)
				{
					FVector4f* const Slot = &Out[2 * int32((From + uint32(k)) & uint32(Slots - 1))];
					if (Slot[0].W <= 0.f)
					{
						Slot[0] = FVector4f(All[i].At, All[i].Told.X);
						Slot[1] = FVector4f(All[i].Way, All[i].Told.Y);
						bFits = true;
					}
				}
			}
			if (bFits)
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Lays out the table of a mesh's creases (FSomaThickCoatLay::Creases), of all its levels of detail. The cells round each say whether it is a ridge or lies in a hollow; where there are none there is no coat. Faces: which way each cell does; Least: the least distance between two of them.
	 * BoneFor: the number that a bone of the mesh has in Lay.Bones.
	 */
	void SomaThickLayCreases(const FSomaThickCoatMesh& Mesh, const FSomaThickGrid& Cells, TConstArrayView<FVector3f> Faces, float Least, TFunctionRef<uint32(int32 Bone)> BoneFor, FSomaThickCoatLay& Lay)
	{
		const TArray<FVector3f>& Where = Cells.Points();
		const int32 Num = Lay.Of.Num();
		TArray<FSomaThickCrease> All, Here;
		TMultiMap<FVector3f, int32> Had;
		TArray<int32, TInlineAllocator<32>> FanOf;
		for (int32 Lod = 0; Lod < Mesh.Drawn.Num(); ++Lod)
		{
			const FSomaThickCoatMesh::FDrawn& Drawn = Mesh.Drawn[Lod];
			const int32 Vertices = Drawn.At.Num();
			const bool bByBones = Drawn.Moves.Num() == Vertices;
			if (!bByBones && (Drawn.Tangents.Num() != Vertices || Drawn.UV.Num() != Vertices))
			{
				continue;
			}
			const FSomaThickCorners Corners = SomaThickCornersOf(Drawn, bByBones);
			for (int32 p = 0; p < Vertices; ++p)
			{
				const TConstArrayView<FSomaThickCorner> Round = Corners.At(p);
				if (Round.IsEmpty())
				{
					continue;
				}
				const FVector3f& P = Drawn.At[p];
				const int32 Fans = SomaThickFans(Round, FanOf);
				bool bCrease = false, bCoated = false;
				Here.Reset();
				for (int32 f = 0; f < Fans; ++f)
				{
					const FSomaThickFan Fan(Drawn, Round, FanOf, f);
					bCrease |= !Fan.bMean || Fan.Ways.Num() > 1;
					float Rises = 0.f, Beside = 0.f;
					Cells.Each(P, 4.f * Least, [&](int32 i, float Far)
					{
						if (i < Num && ((Faces[i] | Fan.Way) > 0.f || !Fan.bMean))
						{
							bCoated = true;
							if (Far > 0.04f && Far < FMath::Square(2.5f * Least))
							{
								Rises += ((Where[i] - P) | Fan.Way) / FMath::Sqrt(Far);
								Beside += 1.f;
							}
						}
						return true;
					});
					const FVector3f Way = Fan.Way * Fan.Stands(Rises / FMath::Max(Beside, 1.f));
					if (bByBones)
					{
						SomaThickAddByBones(Drawn, Fan, Way, Lod, Here);
					}
					else
					{
						SomaThickAddByAxes(Drawn, Fan, Way, Lod, Here);
					}
				}
				if (!bCrease || !bCoated || Here.Num() > SomaThickEntriesMost)
				{
					continue;
				}
				// (A level of detail often has the vertices of the one before it, and then it is the same crease.)
				bool bAny = false;
				for (FSomaThickCrease& Its : Here)
				{
					bool bNew = true;
					for (auto It = Had.CreateConstKeyIterator(Its.At); It && bNew; ++It)
					{
						const FSomaThickCrease& One = All[It.Value()];
						bNew = One.Lod == Lod || (bByBones ? (One.Way | Its.Way) < 0.5f : One.Told != Its.Told);
					}
					if (bNew)
					{
						if (bByBones)
						{
							const FSomaThickCoatMesh::FMoves& Moves = Drawn.Moves[Its.Vertex];
							Its.Told = FVector2f(1.f + FMath::Clamp(Moves.Share, 0.f, 1.f), float(BoneFor(Moves.First) + 4096 * BoneFor(Moves.Second)));
						}
						Had.Add(Its.At, All.Add(Its));
						bAny = true;
					}
				}
				Lay.NumCreases += bAny ? 1 : 0;
				Lay.bCreasesByBones |= bAny && bByBones;
			}
		}
		if (All.IsEmpty() || !SomaThickFillCreases(All, Lay.Creases))
		{
			Lay.Creases.Empty();
			Lay.NumCreases = 0;
			Lay.bCreasesByBones = false;
		}
	}

	/** Do(i) for each of so many, in pieces that a few background threads have between them, so that a game keeps the rest of its threads. Nothing may go by what is written for another. */
	template <typename FDo>
	void SomaThickShares(int32 Num, FDo&& Do)
	{
		constexpr int32 Piece = 512, Threads = 4;
		const int32 Pieces = FMath::DivideAndRoundUp(Num, Piece);
		ParallelFor(TEXT("SomaThickCoatLay"), Pieces, FMath::DivideAndRoundUp(Pieces, Threads), [Num, &Do](int32 Which)
		{
			for (int32 i = Which * Piece; i < FMath::Min((Which + 1) * Piece, Num); ++i)
			{
				Do(i);
			}
		}, EParallelForFlags::BackgroundPriority | EParallelForFlags::Unbalanced);
	}
}

uint64 FSomaThickCoatLay::KeyOf(const FSomaThickCoatMesh& Mesh, const FSomaWetMapGpu& Film, float ApartCm, float VoxelCm)
{
	FXxHash64Builder Sum;
	const auto All = [&Sum](const auto& Each)
	{
		// (how many there are goes in as well: what ends one array and begins the next is then no matter)
		const int32 Num = Each.Num();
		Sum.Update(&Num, sizeof(Num));
		Sum.Update(Each.GetData(), uint64(Num) * uint64(Each.GetTypeSize()));
	};
	if (Mesh.Is.IsValid())
	{
		All(Mesh.Is->Rest);
		All(Mesh.Is->Faces);
		All(Mesh.Is->UV);
		All(Mesh.Is->Mirrored);
		All(Mesh.Is->Triangles);
		All(Mesh.Is->SlotOf);
	}
	All(Mesh.Moves);
	All(Mesh.Along);
	All(Mesh.May);
	for (const FSomaThickCoatMesh::FDrawn& Each : Mesh.Drawn)
	{
		All(Each.At);
		All(Each.Faces);
		All(Each.Triangles);
		All(Each.Moves);
		All(Each.Tangents);
		All(Each.UV);
	}
	All(Film.Slots());
	for (const int32 Slot : Film.Slots())
	{
		const FVector4f Pages[2] = { Film.PageOf(Slot, false), Film.PageOf(Slot, true) };
		Sum.Update(Pages, sizeof(Pages));
	}
	const FIntPoint Texels = Film.Size();
	const float Sizes[2] = { ApartCm, VoxelCm };
	Sum.Update(&Texels, sizeof(Texels));
	Sum.Update(Sizes, sizeof(Sizes));
	return Sum.Finalize().Hash;
}

uint32 FSomaThickCoatLay::CreaseSlot(const FVector3f& Rest, float In)
{
	// (By cubes of a sixty-fourth of a centimetre: that is reckoned without rounding wherever it is reckoned. Their sides lie beside zero, for much of a mesh lies on its middle.)
	const auto Cube = [](float X) { return uint32(FMath::FloorToInt32(X * 64.f + 0.37f)); };
	uint32 Slot = (Cube(Rest.X) * 73856093u) ^ (Cube(Rest.Y) * 19349663u) ^ (Cube(Rest.Z) * 83492791u) ^ (uint32(FMath::Max(-In, 0.f)) * 2654435761u);
	Slot = (Slot ^ (Slot >> 15)) * 2246822519u;
	return Slot ^ (Slot >> 13);
}

FVector2f FSomaThickCoatLay::CreaseTold(const FVector3f& Faces, const FVector2f& UV)
{
	// (Three times 255 steps, and twice 4096: whole numbers up to 2^24 are what a float still has exactly.)
	const auto Step = [](float X) { return uint32(FMath::Clamp(FMath::RoundToInt32(X * 127.f), -127, 127) + 127); };
	const auto Part = [](float X) { return uint32(FMath::Clamp(FMath::FloorToInt32(FMath::Frac(X) * 4096.f), 0, 4095)); };
	return FVector2f(1.f + float(Step(Faces.X) + 255u * Step(Faces.Y) + 65025u * Step(Faces.Z)), -1.f - float(Part(UV.X) + 4096u * Part(UV.Y)));
}

FVector4f FSomaThickCoatLay::Creased(const FVector3f& Rest, const FVector3f& Facing, const FVector2f& UV, TConstArrayView<FMatrix44f> Turns) const
{
	// (How far the way that the vertex faces is from the one that an entry is for, of a place's several in one part of the texture.)
	const auto FarFrom = [&Facing](float Told)
	{
		const uint32 Faces = uint32(Told - 1.f);
		return (FVector3f(float(Faces % 255u), float(Faces / 255u % 255u), float(Faces / 65025u)) / 127.f - FVector3f(1.f) - Facing).SizeSquared();
	};
	int32 Nearest = INDEX_NONE;
	float Best = -MAX_flt;
	const float In = bCreasesByBones ? 0.f : CreaseTold(Facing, UV).Y;
	const uint32 First = CreaseSlot(Rest, In);
	for (int32 k = 0; k < CreaseTries && CreaseSlots() > 0; ++k)
	{
		const int32 Slot = int32((First + uint32(k)) & uint32(CreaseSlots() - 1));
		const FVector4f &Place = Creases[2 * Slot], &Its = Creases[2 * Slot + 1];
		if (Place.W <= 0.f)
		{
			break;
		}
		if ((FVector3f(Place) - Rest).GetAbsMax() < 1.e-4f && (Its.W >= 0.f || Its.W == In))
		{
			const float Alike = Its.W < 0.f ? -FarFrom(Place.W) : FVector3f(Its).GetSafeNormal() | Facing;
			if (Alike > Best)
			{
				Best = Alike;
				Nearest = Slot;
			}
		}
	}
	if (Nearest == INDEX_NONE)
	{
		return FVector4f(0.f, 0.f, 0.f, 0.f);
	}
	const FVector4f& Its = Creases[2 * Nearest + 1];
	const FVector3f Way(Its);
	if (Its.W < 0.f)
	{
		return FVector4f(Way.GetSafeNormal(), -Way.Size());
	}
	const int32 Both = int32(Its.W);
	const FVector3f To = FMath::Lerp(FVector3f(Turns[Both / 4096].TransformVector(Way)), FVector3f(Turns[Both % 4096].TransformVector(Way)), Creases[2 * Nearest].W - 1.f);
	return FVector4f(To.GetSafeNormal(), Way.Size());
}

uint64 FSomaThickCoatLay::Takes() const
{
	// What is laid out, what each cell and each run has, and the volume with two halves of 16 bits to a voxel.
	const uint64 Laid = At.NumBytes() + Of.NumBytes() + Next.NumBytes() + TexelsIn.NumBytes() + Voxels.NumBytes() + Runs.NumBytes() + RunCells.NumBytes() + RunsAt.NumBytes() + On.NumBytes() + Creases.NumBytes();
	return Laid + 20 * uint64(At.Num()) + 16 * uint64(Runs.Num()) + 4 * uint64(Across.X) * uint64(Across.Y) * uint64(Across.Z);
}

TSharedPtr<const FSomaThickCoatLay, ESPMode::ThreadSafe> FSomaThickCoatLay::Make(const FSomaThickCoatMesh& Mesh, const FSomaWetMapGpu& Film, float ApartCm, float VoxelCm)
{
	const double Began = FPlatformTime::Seconds();
	if (!Mesh.Is.IsValid())
	{
		return nullptr;
	}
	const FSomaWetMapMesh& Is = *Mesh.Is;
	const int32 Vertices = Is.Rest.Num(), Triangles = Is.Triangles.Num() / 3;
	const bool bMay = Mesh.May.Num() == Vertices, bMoves = Mesh.Moves.Num() == Vertices;
	TArray<double> Areas;
	Areas.SetNumZeroed(Triangles);
	double Skin = 0.0;
	FBox3f Box(ForceInit);
	for (int32 t = 0; t < Triangles; ++t)
	{
		const FVector3f &A = Is.Rest[Is.Triangles[3 * t]], &B = Is.Rest[Is.Triangles[3 * t + 1]], &C = Is.Rest[Is.Triangles[3 * t + 2]];
		// (only on what shows the film, and not where no coat may be at all)
		const float Most = bMay ? FMath::Max3(Mesh.May[Is.Triangles[3 * t]], Mesh.May[Is.Triangles[3 * t + 1]], Mesh.May[Is.Triangles[3 * t + 2]]) : 1.f;
		if (Film.Slots().Contains(Is.SlotOf[t]) && Most > 0.f)
		{
			Areas[t] = 0.5 * double(((B - A) ^ (C - A)).Size());
			Skin += Areas[t];
			Box += A;
			Box += B;
			Box += C;
		}
	}
	if (Skin <= 0.0)
	{
		return nullptr;
	}
	const TSharedRef<FSomaThickCoatLay, ESPMode::ThreadSafe> Made = MakeShared<FSomaThickCoatLay, ESPMode::ThreadSafe>();
	FSomaThickCoatLay& Lay = *Made;
	// Places all over the surface, as many for each cm2 of it, gone through in no order (Order). The cells are as many of them as can be without any two nearer to each other than Least; and the rest of them say which texels of the film lie in which cell, and where the volume is needed.
	const float Least = FMath::Max(FMath::Max(ApartCm, 0.1f), float(FMath::Sqrt(0.75 * Skin / SomaThickCellsMost)));
	TArray<FSomaThickDart> Darts;
	TArray<int32> Order;
	{
		FRandomStream Random(7);
		const double Each = 14.0 / FMath::Square(double(Least));
		Darts.Reserve(int32(Each * Skin) + 1);
		double Owed = 0.5;
		for (int32 t = 0; t < Triangles; ++t)
		{
			for (Owed += Each * Areas[t]; Owed >= 1.0; Owed -= 1.0)
			{
				const float U = Random.GetFraction(), V = Random.GetFraction();
				Darts.Add({ t, U + V > 1.f ? FVector2f(1.f - U, 1.f - V) : FVector2f(U, V) });
			}
		}
		Order.SetNumUninitialized(Darts.Num());
		for (int32 i = 0; i < Order.Num(); ++i)
		{
			Order[i] = i;
		}
		for (int32 i = Order.Num() - 1; i > 0; --i)
		{
			Order.Swap(i, Random.RandRange(0, i));
		}
	}
	const auto FacesAt = [&Is](const FSomaThickDart& Dart)
	{
		const FVector3f Smooth = Dart.Of(Is, Is.Faces);
		const uint32* const Corner = &Is.Triangles[3 * Dart.Face];
		return Smooth.GetSafeNormal(1.e-6f, ((Is.Rest[Corner[1]] - Is.Rest[Corner[0]]) ^ (Is.Rest[Corner[2]] - Is.Rest[Corner[0]])).GetSafeNormal());
	};
	FSomaThickGrid Cells(Box, Least);
	TArray<FVector3f> Faces;
	TArray<FSomaThickDart> Middles;
	for (const int32 d : Order)
	{
		const FSomaThickDart& Dart = Darts[d];
		const FVector3f P = Dart.Of(Is, Is.Rest), N = FacesAt(Dart);
		bool bFree = true;
		// (what faces the other way is the other side of something thin: a hand, an ear)
		Cells.Each(P, Least, [&](int32 i, float) { bFree = (Faces[i] | N) < 0.2f; return bFree; });
		if (bFree)
		{
			Cells.Add(P);
			Faces.Add(N);
			Middles.Add(Dart);
		}
	}
	const TArray<FVector3f>& Where = Cells.Points();
	const int32 Num = FMath::Min(Where.Num(), 65535);
	if (Num < 4)
	{
		return nullptr;
	}
	Lay.Apart = float(FMath::Sqrt(1.1547 * Skin / double(Num)));

	// Which cells lie on something thin, with one of its other side right behind them. A mesh that is thin in most places is a garment.
	const auto IsBehind = [&Where, &Faces](int32 i, int32 j)
	{
		const float In = (Where[i] - Where[j]) | Faces[i];
		return (Faces[j] | Faces[i]) < -0.3f && In > -0.1f && In < SomaThickThin;
	};
	TArray<bool> Thin, Hems;
	Thin.SetNumZeroed(Num);
	Hems.SetNumZeroed(Num);
	SomaThickShares(Num, [&](int32 i)
	{
		Cells.Each(Where[i], 1.1f, [&](int32 j, float) { Thin[i] = Thin[i] || (j < Num && IsBehind(i, j)); return !Thin[i]; });
	});
	int32 NumThin = 0;
	for (const bool bThin : Thin)
	{
		NumThin += bThin ? 1 : 0;
	}
	const bool bCloth = 3 * NumThin > Num;

	// Which cells are neighbours: the nearest pairs first, none in nearly the same direction as one that is nearer.
	TArray<uint32>& Next = Lay.Next;
	{
		struct FPair
		{
			int32 A;
			int32 B;
			float Far;
			int32 Nth;
		};
		TArray<TArray<FPair, TInlineAllocator<8>>> Found;
		TArray<FPair> Pairs;
		// (all that were found, the nearest first, and of those that are as far the one that was found first)
		const auto Sorts = [&Found, &Pairs]()
		{
			Pairs.Reset();
			for (const TArray<FPair, TInlineAllocator<8>>& Its : Found)
			{
				Pairs.Append(Its);
			}
			for (int32 k = 0; k < Pairs.Num(); ++k)
			{
				Pairs[k].Nth = k;
			}
			Pairs.Sort([](const FPair& X, const FPair& Y) { return X.Far != Y.Far ? X.Far < Y.Far : X.Nth < Y.Nth; });
		};
		Found.SetNum(Num);
		SomaThickShares(Num, [&](int32 i)
		{
			Cells.Each(Where[i], 2.f * Least, [&](int32 j, float Far)
			{
				if (j > i && j < Num && (Faces[i] | Faces[j]) > 0.2f && FMath::Abs((Where[j] - Where[i]) | (Faces[i] + Faces[j]).GetSafeNormal()) < 0.6f * FMath::Sqrt(Far))
				{
					Found[i].Add({ i, j, Far, 0 });
				}
				return true;
			});
		});
		Sorts();
		Next.Init(SomaThickNone, SomaThickNextMost * Num);
		TArray<uint8> Has;
		Has.SetNumZeroed(Num);
		const auto Takes = [&](int32 i, int32 j)
		{
			const FVector3f Way = (Where[j] - Where[i]).GetSafeNormal();
			for (int32 k = 0; k < int32(Has[i]); ++k)
			{
				if (((Where[int32(Next[SomaThickNextMost * i + k])] - Where[i]).GetSafeNormal() | Way) > 0.8f)
				{
					return false;
				}
			}
			return int32(Has[i]) < SomaThickNextMost;
		};
		const auto Joins = [&](int32 i, int32 j)
		{
			Next[SomaThickNextMost * i + Has[i]++] = uint32(j);
			Next[SomaThickNextMost * j + Has[j]++] = uint32(i);
		};
		for (const FPair& Pair : Pairs)
		{
			if (Takes(Pair.A, Pair.B) && Takes(Pair.B, Pair.A))
			{
				Joins(Pair.A, Pair.B);
			}
		}

		// A mesh often consists of pieces whose edges lie some centimetres apart (the joints of a mannequin, a shoe on a foot), and a coat runs on from one to the next. A cell at such an edge has no neighbour over a third of the way round it: it gets the
		// nearest cell of another piece in that direction, up to four and a half cells away.
		SomaThickShares(Num, [&](int32 i)
		{
			Found[i].Reset();
			FVector3f X, Y;
			Faces[i].FindBestAxisVectors(X, Y);
			TArray<float, TInlineAllocator<SomaThickNextMost>> Round;
			for (int32 k = 0; k < int32(Has[i]); ++k)
			{
				const FVector3f To = Where[int32(Next[SomaThickNextMost * i + k])] - Where[i];
				Round.Add(FMath::Atan2(To | Y, To | X));
			}
			Round.Sort();
			float Open = Round.IsEmpty() ? UE_TWO_PI : 0.f, Middle = 0.f;
			for (int32 k = 0; k < Round.Num(); ++k)
			{
				const float Gap = k + 1 < Round.Num() ? Round[k + 1] - Round[k] : Round[0] + UE_TWO_PI - Round[k];
				if (Gap > Open)
				{
					Open = Gap;
					Middle = Round[k] + 0.5f * Gap;
				}
			}
			if (Open < 2.2f)
			{
				return;
			}
			Hems[i] = true;
			const FVector3f Out = X * FMath::Cos(Middle) + Y * FMath::Sin(Middle);
			Cells.Each(Where[i], 4.5f * Least, [&](int32 j, float Far)
			{
				const FVector3f To = Where[j] - Where[i];
				const float Over = To | Faces[i];
				if (j != i && j < Num && (Faces[i] | Faces[j]) > 0.2f && FMath::Abs(Over) < 2.3f * Least && (To | Out) > 0.8f * (To - Faces[i] * Over).Size())
				{
					Found[i].Add({ i, j, Far, 0 });
				}
				return true;
			});
		});
		Sorts();
		TBitArray<> Joined(false, Num);
		for (const FPair& Pair : Pairs)
		{
			const TConstArrayView<uint32> Its(&Next[SomaThickNextMost * Pair.A], int32(Has[Pair.A]));
			if (!Joined[Pair.A] && int32(Has[Pair.A]) < SomaThickNextMost && int32(Has[Pair.B]) < SomaThickNextMost && !Its.Contains(uint32(Pair.B)))
			{
				Joins(Pair.A, Pair.B);
				Joined[Pair.A] = true;
			}
		}
	}

	// Which texels of the film lie in each.
	const FIntPoint Texels = Film.Size();
	const auto TexelOf = [&](const FSomaThickDart& Dart)
	{
		int32 Turned = 0;
		for (int32 k = 0; k < 3; ++k)
		{
			Turned += Is.Mirrored.Num() == Vertices && Is.Mirrored[Is.Triangles[3 * Dart.Face + k]] ? 1 : 0;
		}
		const FVector2f In = FSomaWetMapGpu::PlaceOn(Film.PageOf(Is.SlotOf[Dart.Face], Turned > 1), Texels, Dart.Of(Is, Is.UV));
		return uint32(FMath::Clamp(FMath::FloorToInt32(In.X * float(Texels.X)), 0, Texels.X - 1)) | (uint32(FMath::Clamp(FMath::FloorToInt32(In.Y * float(Texels.Y)), 0, Texels.Y - 1)) << 16);
	};
	Lay.TexelsIn.Init(SomaThickNone, SomaThickTexelsMost * Num);
	{
		TArray<int32> Nearest;
		Nearest.Init(INDEX_NONE, Darts.Num());
		SomaThickShares(Darts.Num(), [&](int32 d)
		{
			const FVector3f P = Darts[d].Of(Is, Is.Rest), N = FacesAt(Darts[d]);
			float Best = MAX_flt;
			Cells.Each(P, 1.2f * Least, [&](int32 i, float Far)
			{
				if (Far < Best && i < Num && (Faces[i] | N) > 0.2f)
				{
					Best = Far;
					Nearest[d] = i;
				}
				return true;
			});
		});
		TArray<uint8> Has;
		Has.SetNumZeroed(Num);
		for (int32 i = 0; i < Num; ++i)
		{
			Lay.TexelsIn[SomaThickTexelsMost * i + Has[i]++] = TexelOf(Middles[i]);
		}
		for (const int32 d : Order)
		{
			if (const int32 i = Nearest[d]; i != INDEX_NONE && int32(Has[i]) < SomaThickTexelsMost)
			{
				Lay.TexelsIn[SomaThickTexelsMost * i + Has[i]++] = TexelOf(Darts[d]);
			}
		}
	}

	// What moves each, how much it may have, and its random numbers.
	Lay.At.SetNumUninitialized(Num);
	Lay.Of.SetNumUninitialized(Num);
	Lay.On.SetNumUninitialized(3 * Num);
	TArray<FVector3f> Down;
	Down.SetNumUninitialized(Num);
	TArray<FIntPoint> Movers;
	Movers.SetNumUninitialized(Num);
	SomaThickShares(Num, [&](int32 i)
	{
		const FSomaThickDart& Dart = Middles[i];
		const float Shares[3] = { 1.f - Dart.Share.X - Dart.Share.Y, Dart.Share.X, Dart.Share.Y };
		TArray<TPair<int32, float>, TInlineAllocator<6>> Moves;
		for (int32 k = 0; bMoves && k < 3; ++k)
		{
			const FSomaThickCoatMesh::FMoves& Its = Mesh.Moves[Is.Triangles[3 * Dart.Face + k]];
			for (const TPair<int32, float>& Each : { TPair<int32, float>(Its.First, Shares[k] * Its.Share), TPair<int32, float>(Its.Second, Shares[k] * (1.f - Its.Share)) })
			{
				TPair<int32, float>* Had = Moves.FindByPredicate([&Each](const TPair<int32, float>& One) { return One.Key == Each.Key; });
				(Had ? *Had : Moves.Emplace_GetRef(Each.Key, 0.f)).Value += Each.Value;
			}
		}
		Moves.Sort([](const TPair<int32, float>& A, const TPair<int32, float>& B) { return A.Value > B.Value; });
		const int32 First = Moves.Num() > 0 ? Moves[0].Key : 0, Second = Moves.Num() > 1 && Moves[1].Value > 0.f ? Moves[1].Key : First;
		const float Share = Second != First ? Moves[0].Value / FMath::Max(Moves[0].Value + Moves[1].Value, 1.e-6f) : 1.f;
		Movers[i] = FIntPoint(First, Second);
		const FVector3f& P = Where[i];
		// (What is thinner than some 5 cm, a finger or an ear, holds less of a coat, down to a third of it. How thick it is there: the nearest cell on the other side, straight through.)
		float Through = 5.f;
		Cells.Each(P - Faces[i] * 2.5f, 2.6f, [&](int32 j, float)
		{
			const FVector3f To = Where[j] - P;
			const float In = -(To | Faces[i]);
			if (j < Num && In > 0.8f && (Faces[j] | Faces[i]) < -0.4f && (To + Faces[i] * In).SizeSquared() < 1.f)
			{
				Through = FMath::Min(Through, In);
			}
			return true;
		});
		// (Toward the hem of a garment it gets thinner, down to a third, in a quarter of a circle: so a strip of cloth has a coat with a round edge. At its full thickness on both sides the two would gape at the hem. What faces aside there lies on the hem itself.)
		float ToHem = SomaThickHems;
		if (bCloth)
		{
			Cells.Each(P, SomaThickHems, [&](int32 j, float Far)
			{
				ToHem = j < Num && (Hems[j] || (!Thin[j] && Thin[i] && FMath::Abs(Faces[j] | Faces[i]) < 0.5f)) ? FMath::Min(ToHem, FMath::Sqrt(Far)) : ToHem;
				return true;
			});
		}
		const float Round = FMath::Lerp(0.3f, 1.f, FMath::Sqrt(1.f - FMath::Square(1.f - ToHem / SomaThickHems)));
		const float May = (bMay ? FMath::Clamp(Dart.Of(Is, Mesh.May), 0.f, 1.f) : 1.f) * FMath::Clamp(Through / 5.f, 0.33f, 1.f) * Round;
		Lay.At[i] = FVector4f(P.X, P.Y, P.Z, May);
		// (How much of it stays, and how much comes to it, differs in streaks along the limb, some 6 cm wide and 34 cm long.)
		const auto AlongOf = [&Mesh](int32 Bone) { return Mesh.Along.IsValidIndex(Bone) ? Mesh.Along[Bone].GetSafeNormal(1.e-6f, FVector3f::DownVector) : FVector3f::DownVector; };
		const FVector3f Along = AlongOf(First), Across0 = (P - Along * (P | Along)) / 6.f + Along * ((P | Along) / 34.f);
		Down[i] = FMath::Lerp(AlongOf(Second), Along, Share).GetSafeNormal(1.e-6f, Along);
		const float Streaks = 0.8f * SomaThickNoise(Across0) + 0.2f * SomaThickNoise(2.f * Across0 + FVector3f(17.f, 5.f, 11.f));
		const uint32 Stays = SomaThickChance(Streaks), Comes = Stays;
		Lay.Of[i] = FUintVector4(SomaThickPacked(Faces[i]), SomaThickByte(Share) << 24, Stays | (Comes << 8), 0u);
		Lay.On[3 * i] = 0u;
		Lay.On[3 * i + 1] = uint32(3 * Dart.Face);
		Lay.On[3 * i + 2] = uint32(FMath::RoundToInt32(Dart.Share.X * 65535.f)) | (uint32(FMath::RoundToInt32(Dart.Share.Y * 65535.f)) << 16);
	});
	// (The bones are numbered as the cells come upon them. Twelve bits: no mesh has as many bones in one of its levels of detail.)
	TMap<int32, int32> Known;
	const auto BoneFor = [&](int32 Bone)
	{
		if (const int32* Had = Known.Find(Bone))
		{
			return uint32(*Had);
		}
		return Lay.Bones.Num() < 4096 ? uint32(Known.Add(Bone, Lay.Bones.Add(Bone))) : 0u;
	};
	for (int32 i = 0; i < Num; ++i)
	{
		const uint32 First = BoneFor(Movers[i].X), Second = BoneFor(Movers[i].Y);
		Lay.Of[i].Y |= First | (Second << 12);
	}
	SomaThickLayCreases(Mesh, Cells, Faces, Least, BoneFor, Lay);

	// A viscous liquid fills the hollows of a body: between the fingers, in creases, where two pieces of a mannequin meet. How much more of it lies in each cell (cm): as much as brings the surface up to the mean of what is round it, in a few rounds. (Not on a garment: how its folds and
	// layers lie beside each other in the reference pose says nothing about how it is worn.)
	TArray<float> Hollow;
	Hollow.SetNumZeroed(Num);
	if (!bCloth)
	{
		TArray<TArray<int32>> Round;
		Round.SetNum(Num);
		SomaThickShares(Num, [&](int32 i)
		{
			Round[i].Reserve(64);
			Cells.Each(Where[i], SomaThickHollows, [&](int32 j, float)
			{
				if (j != i && j < Num)
				{
					Round[i].Add(j);
				}
				return true;
			});
		});
		TArray<float> Had;
		for (int32 Again = 0; Again < 5; ++Again)
		{
			Had = Hollow;
			SomaThickShares(Num, [&](int32 i)
			{
				const FVector3f P = Where[i] + Faces[i] * Had[i];
				float Over = 0.f;
				for (const int32 j : Round[i])
				{
					Over += (Where[j] + Faces[j] * Had[j] - P) | Faces[i];
				}
				Hollow[i] = FMath::Clamp(Had[i] + Over / float(FMath::Max(Round[i].Num(), 1)), 0.f, SomaThickHollowMost);
			});
		}
		for (int32 i = 0; i < Num; ++i)
		{
			Hollow[i] *= FMath::Min(5.f * Lay.At[i].W, 1.f);
		}
	}

	// The runs' ways, and a grid of their points.
	FSomaThickWays Ways;
	SomaThickLayWays(Cells, Faces, Down, Lay.At, Least, Skin, Ways);
	Lay.Runs = MoveTemp(Ways.Runs);
	Lay.RunCells = MoveTemp(Ways.Cells);
	FSomaThickGrid OnWays(Box, 2.f);
	for (const FVector3f& P : Ways.Points)
	{
		OnWays.Add(P);
	}

	// The volume: every voxel that is read for some place on the surface, or for how the coat slopes there (one voxel further to all sides).
	{
		FBox3f Room = Box.ExpandBy(3.f * VoxelCm);
		const FVector3f Size = Room.GetSize();
		Lay.Wide = FMath::Max3(FMath::Max(VoxelCm, 0.1f), float(FMath::Pow(double(Size.X) * double(Size.Y) * double(Size.Z) / SomaThickVoxelsMost, 1.0 / 3.0)), Size.GetMax() / 2000.f);
		Room = Box.ExpandBy(3.f * Lay.Wide);
		Lay.Corner = Room.Min;
		const FVector3f Whole = Room.GetSize() / Lay.Wide;
		Lay.Across = FIntVector(FMath::CeilToInt32(Whole.X), FMath::CeilToInt32(Whole.Y), FMath::CeilToInt32(Whole.Z));
	}
	const FIntVector Across = Lay.Across;
	const float Wide = Lay.Wide;
	TArray<int32> Read;
	{
		// (Many places lie between the same eight voxels: each such cube is seen to once.)
		const FIntVector Cubes = Across + FIntVector(1);
		TBitArray<> Between(false, Cubes.X * Cubes.Y * Cubes.Z), Has(false, Across.X * Across.Y * Across.Z);
		for (const FSomaThickDart& Dart : Darts)
		{
			const FVector3f In = (Dart.Of(Is, Is.Rest) - Lay.Corner) / Wide - FVector3f(0.5f);
			const FIntVector I(FMath::FloorToInt32(In.X), FMath::FloorToInt32(In.Y), FMath::FloorToInt32(In.Z));
			FBitReference bSeen = Between[((I.Z + 1) * Cubes.Y + I.Y + 1) * Cubes.X + I.X + 1];
			if (bSeen)
			{
				continue;
			}
			bSeen = true;
			for (int32 z = FMath::Max(I.Z - 1, 0); z <= FMath::Min(I.Z + 2, Across.Z - 1); ++z)
			{
				for (int32 y = FMath::Max(I.Y - 1, 0); y <= FMath::Min(I.Y + 2, Across.Y - 1); ++y)
				{
					for (int32 x = FMath::Max(I.X - 1, 0); x <= FMath::Min(I.X + 2, Across.X - 1); ++x)
					{
						Has[(z * Across.Y + y) * Across.X + x] = true;
					}
				}
			}
		}
		Read.Reserve(Has.CountSetBits());
		for (TConstSetBitIterator<> It(Has); It; ++It)
		{
			Read.Add(It.GetIndex());
		}
	}
	struct FNear
	{
		int32 Cell;
		float Far;
	};
	using FNears = TArray<FNear, TInlineAllocator<64>>;
	Lay.Voxels.SetNumUninitialized(Read.Num());
	Lay.RunsAt.SetNumUninitialized(Read.Num());
	TArray<bool> Filled;
	Filled.SetNumZeroed(Read.Num());
	SomaThickShares(Read.Num(), [&](int32 r)
	{
		const int32 v = Read[r];
		const FVector3f C = Lay.Corner + FVector3f(float(v % Across.X) + 0.5f, float(v / Across.X % Across.Y) + 0.5f, float(v / (Across.X * Across.Y)) + 0.5f) * Wide;
		// The cells round it that are on the same side of the mesh as the nearest one, by how far they are along the surface. The four nearest count, each the less the further it is, and nothing at the distance of the fifth: so there is no step where one gives way to another.
		FNears Near, Behind;
		int32 Nearest = INDEX_NONE;
		for (float Within = FMath::Max(2.2f * Least, 2.f * Wide); Nearest == INDEX_NONE && Within < 8.f * Least + 4.f * Wide; Within *= 1.6f)
		{
			float Best = MAX_flt;
			Near.Reset();
			Cells.Each(C, Within, [&](int32 i, float Far)
			{
				if (i < Num)
				{
					Near.Add({ i, Far });
					Nearest = Far < Best ? i : Nearest;
					Best = FMath::Min(Best, Far);
				}
				return true;
			});
		}
		if (Nearest == INDEX_NONE)
		{
			return;
		}
		const FVector3f N = Faces[Nearest];
		// (Cloth is thinner than a voxel is wide. What lies right behind the nearest cell and faces the other way is the cloth's other side, and the voxel stands for both sides: two cells of each count, and each side for half. By the nearest cell's side alone one voxel would
		// have the front's thickness and the next one the back's, and a coat that is thicker on one of the two would be full of lumps.)
		for (int32 k = Near.Num() - 1; k >= 0; --k)
		{
			const FVector3f Off = C - Where[Near[k].Cell];
			Near[k].Far = (Off - N * (Off | N)).SizeSquared();
			if ((Faces[Near[k].Cell] | N) < 0.1f)
			{
				if (IsBehind(Nearest, Near[k].Cell))
				{
					Behind.Add(Near[k]);
				}
				Near.RemoveAtSwap(k, EAllowShrinking::No);
			}
		}
		uint32 Which[4] = { 0, 0, 0, 0 }, Bytes[4] = { 0, 0, 0, 0 };
		float Much[4] = { 0.f, 0.f, 0.f, 0.f };
		const bool bThin = Behind.Num() > 1 && Near.Num() > 1;
		const int32 Each = bThin ? 2 : 4;
		const auto Counts = [&](FNears& Side, int32 First)
		{
			Side.Sort([](const FNear& X, const FNear& Y) { return X.Far < Y.Far; });
			const float Ends = Side.Num() > Each ? Side[Each].Far : FMath::Square(2.5f * Least);
			float All = 0.f;
			for (int32 k = 0; k < FMath::Min(Side.Num(), Each); ++k)
			{
				Which[First + k] = uint32(Side[k].Cell);
				Much[First + k] = FMath::Square(FMath::Max(1.f - Side[k].Far / FMath::Max(Ends, 1.e-6f), 0.f)) + (k == 0 ? 1.e-3f : 0.f);
				All += Much[First + k];
			}
			for (int32 k = 0; k < Each; ++k)
			{
				Much[First + k] *= (bThin ? 0.5f : 1.f) / All;
			}
		};
		Counts(Near, 0);
		if (bThin)
		{
			Counts(Behind, 2);
		}
		uint32 Left = 255;
		for (int32 k = 3; k > 0; --k)
		{
			Bytes[k] = FMath::Min(uint32(FMath::RoundToInt32(255.f * Much[k])), Left);
			Left -= Bytes[k];
		}
		Bytes[0] = Left;
		float May = 0.f, Fills = 0.f;
		for (int32 k = 0; k < 4; ++k)
		{
			May += Lay.At[int32(Which[k])].W * float(Bytes[k]) / 255.f;
			Fills += Hollow[int32(Which[k])] * float(Bytes[k]) / 255.f;
		}
		Lay.Voxels[r] = FUintVector4(uint32(v) | (SomaThickByte(May) << 24), Which[0] | (Which[1] << 16), Which[2] | (Which[3] << 16), Bytes[0] | (Bytes[1] << 8) | (Bytes[2] << 16) | (SomaThickByte(Fills / SomaThickHollowMost) << 24));

		// The two runs whose middle is nearest to it, along the surface and against how wide they are.
		struct FBeside
		{
			int32 Run = INDEX_NONE;
			float Aside = MAX_flt;
			float Along = 0.f;
			float Off = MAX_flt;
		};
		FBeside Beside[2];
		OnWays.Each(C, 3.8f, [&](int32 k, float)
		{
			const int32 Run = Ways.Of[k].X, Point = Ways.Of[k].Y;
			const int32 Under = int32(Lay.RunCells[SomaThickRunCells * Run + Point]);
			if ((Faces[Under] | N) < 0.2f && !(bThin && IsBehind(Nearest, Under)))
			{
				return true;
			}
			FVector3f Off = C - Ways.Points[k], Step = k + 1 < Ways.Points.Num() && Ways.Of[k + 1].X == Run ? Ways.Points[k + 1] - Ways.Points[k] : FVector3f::ZeroVector;
			Off -= N * (Off | N);
			Step -= N * (Step | N);
			const float Part = FMath::Clamp((Off | Step) / FMath::Max(Step.SizeSquared(), 1.e-4f), 0.f, 1.f);
			FBeside One;
			One.Run = Run;
			One.Aside = (Off - Step * Part).Size();
			One.Along = SomaThickRunStep * (float(Point) + Part);
			One.Off = One.Aside / Lay.Runs[Run].Y;
			if (One.Off > 0.55f)
			{
				return true;
			}
			if (Beside[0].Run == Run || One.Off < Beside[0].Off)
			{
				if (One.Off < Beside[0].Off)
				{
					Beside[1] = Beside[0].Run == Run ? Beside[1] : Beside[0];
					Beside[0] = One;
				}
			}
			else if (One.Off < Beside[1].Off)
			{
				Beside[1] = One;
			}
			return true;
		});
		const auto Packed = [](const FBeside& One)
		{
			return One.Run == INDEX_NONE ? SomaThickRunNone : uint32(One.Run) | (FMath::Min(uint32(FMath::RoundToInt32(One.Along / 0.08f)), 1023u) << 8) | (FMath::Min(uint32(FMath::RoundToInt32(One.Aside / 0.02f)), 255u) << 18);
		};
		Lay.RunsAt[r] = FUintVector2(Packed(Beside[0]), Packed(Beside[1]));
		Filled[r] = true;
	});
	// (those that no cell is near to are left out)
	int32 Kept = 0;
	for (int32 r = 0; r < Read.Num(); ++r)
	{
		if (Filled[r])
		{
			Lay.Voxels[Kept] = Lay.Voxels[r];
			Lay.RunsAt[Kept++] = Lay.RunsAt[r];
		}
	}
	Lay.Voxels.SetNum(Kept);
	Lay.RunsAt.SetNum(Kept);
	Lay.Took = FPlatformTime::Seconds() - Began;
	return Kept > 0 ? TSharedPtr<const FSomaThickCoatLay, ESPMode::ThreadSafe>(Made) : nullptr;
}
