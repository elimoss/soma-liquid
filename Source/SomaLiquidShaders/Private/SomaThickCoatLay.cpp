#include "SomaThickCoatLay.h"

#include "Async/ParallelFor.h"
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

uint64 FSomaThickCoatLay::Takes() const
{
	// What is laid out, what each cell and each run has, and the volume with two halves of 16 bits to a voxel.
	const uint64 Laid = At.NumBytes() + Of.NumBytes() + Next.NumBytes() + TexelsIn.NumBytes() + Voxels.NumBytes() + Runs.NumBytes() + RunCells.NumBytes() + RunsAt.NumBytes() + On.NumBytes();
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
