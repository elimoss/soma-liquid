#include "SomaMeltShape.h"

#include "Chaos/TriangleMeshImplicitObject.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"

/** The largest particles that a liquid may have (cm; USomaFluidComponent::ParticleSize). */
static constexpr float SomaMeltCoarsest = 6.f;

int32 SomaReadsTriangles(const UBodySetup& Of, const FTransform& Where, const FVector& Origin, TArray<FVector3f>& OutCorners, TArray<uint32>& OutTriangles)
{
	const int32 Had = OutTriangles.Num();
	for (const Chaos::FTriangleMeshImplicitObjectPtr& Each : Of.TriMeshGeometries)
	{
		if (!Each.IsValid())
		{
			continue;
		}
		const uint32 Base = uint32(OutCorners.Num());
		const auto& Points = Each->Particles();
		for (uint32 p = 0; p < Points.Size(); ++p)
		{
			OutCorners.Add(FVector3f(Where.TransformPosition(FVector(Points.GetX(int32(p)))) - Origin));
		}
		const auto Adds = [Base, &OutTriangles](const auto& Three)
		{
			OutTriangles.Add(Base + uint32(Three[0]));
			OutTriangles.Add(Base + uint32(Three[1]));
			OutTriangles.Add(Base + uint32(Three[2]));
		};
		const auto& Elements = Each->Elements();
		if (Elements.RequiresLargeIndices())
		{
			for (const auto& Three : Elements.GetLargeIndexBuffer())
			{
				Adds(Three);
			}
		}
		else
		{
			for (const auto& Three : Elements.GetSmallIndexBuffer())
			{
				Adds(Three);
			}
		}
	}
	return (OutTriangles.Num() - Had) / 3;
}

int32 SomaReadsTriangles(const UStaticMesh& Of, const FTransform& Where, const FVector& Origin, TArray<FVector3f>& OutCorners, TArray<uint32>& OutTriangles)
{
	const FStaticMeshRenderData* Drawn = !FPlatformProperties::RequiresCookedData() || Of.bAllowCPUAccess ? Of.GetRenderData() : nullptr;
	// (what is finer than this has not been streamed in)
	const int32 First = Drawn ? int32(Drawn->CurrentFirstLODIdx) : 0;
	if (!Drawn || !Drawn->LODResources.IsValidIndex(First))
	{
		return 0;
	}
	const FStaticMeshLODResources& Its = Drawn->LODResources[First];
	const FPositionVertexBuffer& Points = Its.VertexBuffers.PositionVertexBuffer;
	if (Points.GetNumVertices() == 0 || !Points.GetVertexData() || Its.IndexBuffer.GetNumIndices() < 3 || !Its.IndexBuffer.GetAllowCPUAccess())
	{
		return 0;
	}
	const uint32 Base = uint32(OutCorners.Num());
	for (uint32 p = 0; p < Points.GetNumVertices(); ++p)
	{
		OutCorners.Add(FVector3f(Where.TransformPosition(FVector(Points.VertexPosition(p))) - Origin));
	}
	const FIndexArrayView Three = Its.IndexBuffer.GetArrayView();
	const int32 Many = Three.Num() / 3;
	for (int32 n = 0; n < 3 * Many; ++n)
	{
		OutTriangles.Add(Base + Three[n]);
	}
	return Many;
}

void FSomaMeltShape::FillsBox(const FBox3f& Room, float Grain, int32 Most)
{
	At.Reset();
	const FVector3f Size = Room.GetSize().ComponentMax(FVector3f(0.1f));
	FIntVector Many(1, 1, 1);
	FVector3f Each = Size;
	// (Too many: they lie further and further apart. And where one layer of it is still too many, further than it is thick; and than the largest are, and what there is of it is less.)
	for (float Apart = FMath::Clamp(Grain, 0.1f, SomaMeltCoarsest), Flat = 1.f; ; )
	{
		// (Its thinnest way sets how far apart they are: a layer more or less counts for most there.)
		const float Thin = Size.GetMin(), Is = Thin / float(FMath::Max(FMath::RoundToInt32(Thin / Apart), 1));
		const float By = FMath::Min(Is, Apart * 1.25f) * Flat;
		Many = FIntVector(FMath::Max(FMath::RoundToInt32(Size.X / By), 1), FMath::Max(FMath::RoundToInt32(Size.Y / By), 1), FMath::Max(FMath::RoundToInt32(Size.Z / By), 1));
		Each = FVector3f(Size.X / float(Many.X), Size.Y / float(Many.Y), Size.Z / float(Many.Z));
		if (double(Many.X) * double(Many.Y) * double(Many.Z) <= double(FMath::Max(Most, 1)))
		{
			break;
		}
		(By < Thin ? Apart : Flat) *= 1.05f;
	}
	const float Lies = FMath::Pow(Each.X * Each.Y * Each.Z, 1.f / 3.f);
	Spacing = FMath::Min(Lies, SomaMeltCoarsest);
	Share = FMath::Cube(Spacing / Lies);
	At.Reserve(Many.X * Many.Y * Many.Z);
	// Each begins a hair beside its place on the grid: they are to lie as in a liquid, and not as in a crystal, which breaks along its layers.
	FRandomStream Chance(7919);
	const auto Beside = [&Chance, this]() { return (Chance.GetFraction() - 0.5f) * 0.05f * Spacing; };
	for (int32 z = 0; z < Many.Z; ++z)
	{
		for (int32 y = 0; y < Many.Y; ++y)
		{
			for (int32 x = 0; x < Many.X; ++x)
			{
				const float X = Beside(), Y = Beside(), Z = Beside();
				At.Add(Room.Min + FVector3f((float(x) + 0.5f) * Each.X + X, (float(y) + 0.5f) * Each.Y + Y, (float(z) + 0.5f) * Each.Z + Z));
			}
		}
	}
}

namespace
{
	/** A lattice of small cells over a thing, and which of them are in it. */
	struct FSomaMeltCells
	{
		FVector3f From = FVector3f::ZeroVector;
		float Wide = 1.f;
		FIntVector Many = FIntVector(1, 1, 1);
		TBitArray<> In;
		int32 Count = 0;

		int32 At(int32 x, int32 y, int32 z) const { return x + Many.X * (y + Many.Y * z); }
		FVector3f Middle(int32 x, int32 y, int32 z) const { return From + Wide * FVector3f(float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f); }

		/** Whether each cell's middle is enclosed: three lines go through it, along the axes, and say so by how many more faces they have gone in through than out of. */
		void Finds(const FBox3f& Room, float InWide, const TArray<FVector3f>& Corners, const TArray<uint32>& Triangles)
		{
			// (the lattice begins a little off the box's own corner, so that no line runs along a face or through a corner)
			Wide = InWide;
			const FVector3f Size = Room.GetSize();
			Many = FIntVector(FMath::CeilToInt32(Size.X / Wide) + 1, FMath::CeilToInt32(Size.Y / Wide) + 1, FMath::CeilToInt32(Size.Z / Wide) + 1);
			From = Room.GetCenter() - 0.5f * Wide * FVector3f(float(Many.X), float(Many.Y), float(Many.Z)) + Wide * FVector3f(0.0137f, 0.0211f, 0.0173f);
			TArray<int8> Says;
			Says.SetNumZeroed(Many.X * Many.Y * Many.Z);
			struct FCross
			{
				int32 Line;
				float How;
				int32 Way;
			};
			TArray<FCross> Crossed;
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 i = (k + 1) % 3, j = (k + 2) % 3;
				Crossed.Reset();
				for (int32 t = 0; t + 2 < Triangles.Num(); t += 3)
				{
					const FVector3f A = (Corners[Triangles[t]] - From) / Wide, B = (Corners[Triangles[t + 1]] - From) / Wide, C = (Corners[Triangles[t + 2]] - From) / Wide;
					const double Twice = (double(B[i]) - A[i]) * (double(C[j]) - A[j]) - (double(B[j]) - A[j]) * (double(C[i]) - A[i]);
					if (FMath::Abs(Twice) < 1.e-9)
					{
						continue;
					}
					const int32 i0 = FMath::Max(FMath::CeilToInt32(FMath::Min3(A[i], B[i], C[i]) - 0.5f), 0), i1 = FMath::Min(FMath::FloorToInt32(FMath::Max3(A[i], B[i], C[i]) - 0.5f), Many[i] - 1);
					const int32 j0 = FMath::Max(FMath::CeilToInt32(FMath::Min3(A[j], B[j], C[j]) - 0.5f), 0), j1 = FMath::Min(FMath::FloorToInt32(FMath::Max3(A[j], B[j], C[j]) - 0.5f), Many[j] - 1);
					for (int32 v = j0; v <= j1; ++v)
					{
						for (int32 u = i0; u <= i1; ++u)
						{
							const double U = double(u) + 0.5, V = double(v) + 0.5;
							const double Wb = ((U - A[i]) * (double(C[j]) - A[j]) - (V - A[j]) * (double(C[i]) - A[i])) / Twice;
							const double Wc = ((double(B[i]) - A[i]) * (V - A[j]) - (double(B[j]) - A[j]) * (U - A[i])) / Twice;
							if (Wb >= 0.0 && Wc >= 0.0 && Wb + Wc < 1.0)
							{
								Crossed.Add({ u + Many[i] * v, float((1.0 - Wb - Wc) * A[k] + Wb * B[k] + Wc * C[k]), Twice > 0.0 ? 1 : -1 });
							}
						}
					}
				}
				Crossed.Sort([](const FCross& L, const FCross& R) { return L.Line != R.Line ? L.Line < R.Line : L.How < R.How; });
				for (int32 c = 0; c < Crossed.Num(); )
				{
					int32 End = c, Over = 0;
					for (; End < Crossed.Num() && Crossed[End].Line == Crossed[c].Line; ++End)
					{
						Over += Crossed[End].Way;
					}
					const int32 Line = Crossed[c].Line;
					FIntVector Cell;
					Cell[i] = Line % Many[i];
					Cell[j] = Line / Many[i];
					// (a line that goes in and never comes out has gone through a hole, and says nothing)
					if (Over == 0)
					{
						int32 Is = 0, w = 0;
						for (; c < End; ++c)
						{
							const int32 To = FMath::Clamp(FMath::CeilToInt32(Crossed[c].How - 0.5f), 0, Many[k]);
							for (; w < To; ++w)
							{
								Cell[k] = w;
								Says[At(Cell.X, Cell.Y, Cell.Z)] += Is != 0 ? 1 : -1;
							}
							Is += Crossed[c].Way;
						}
						for (; w < Many[k]; ++w)
						{
							Cell[k] = w;
							Says[At(Cell.X, Cell.Y, Cell.Z)] -= 1;
						}
					}
					c = End;
				}
			}
			In.Init(false, Says.Num());
			Count = 0;
			for (int32 n = 0; n < Says.Num(); ++n)
			{
				if (Says[n] > 0)
				{
					In[n] = true;
					++Count;
				}
			}
		}
	};
}

void FSomaMeltShape::FillsMesh(const TArray<FVector3f>& Corners, const TArray<uint32>& Triangles, float Grain, int32 Most)
{
	At.Reset();
	Spacing = FMath::Clamp(Grain, 0.1f, SomaMeltCoarsest);
	if (Triangles.Num() == 0)
	{
		return;
	}
	FBox3f Room(ForceInit);
	for (const uint32 Each : Triangles)
	{
		Room += Corners[Each];
	}
	// So many small cells across each particle: a leg of a chair or a board that is as thin as a particle is still as heavy as it is.
	constexpr int32 Finer = 3;
	constexpr int64 MostCells = 48 * 1000 * 1000;
	const FVector3f Size = Room.GetSize();
	// (by the lattice and not by the volume: what is wide and thin has hardly any, and many cells all the same)
	const auto TakesCells = [&Size](float Apart)
	{
		const double Wide = double(Apart) / double(Finer);
		return (FMath::CeilToDouble(double(Size.X) / Wide) + 1.0) * (FMath::CeilToDouble(double(Size.Y) / Wide) + 1.0) * (FMath::CeilToDouble(double(Size.Z) / Wide) + 1.0);
	};
	while (TakesCells(Spacing) > double(MostCells))
	{
		Spacing *= 1.05f;
	}
	FSomaMeltCells Cells;
	int32 Wants = 0;
	for (int32 Tries = 0; Tries < 4; ++Tries)
	{
		Cells.Finds(Room, Spacing / float(Finer), Corners, Triangles);
		Wants = FMath::RoundToInt32(float(Cells.Count) / float(Finer * Finer * Finer));
		if (Wants <= Most || Spacing >= SomaMeltCoarsest)
		{
			break;
		}
		Spacing = FMath::Min(1.02f * Spacing * FMath::Pow(float(Wants) / float(FMath::Max(Most, 1)), 1.f / 3.f), SomaMeltCoarsest);
	}
	Wants = FMath::Max(FMath::Min(Wants, FMath::Max(Most, 1)), Cells.Count > 0 ? 1 : 0);
	if (Wants == 0)
	{
		return;
	}
	Share = FMath::Min(float(double(Wants) * FMath::Cube(double(FMath::Min(Spacing, SomaMeltCoarsest))) / (double(Cells.Count) * FMath::Cube(double(Cells.Wide)))), 1.f);
	// As many particles as it is heavy, spread over it evenly: along a way that goes through all of it and stays near where it is for as long as it can (Morton's), one at each place where another particle's worth has been passed.
	struct FLump
	{
		uint32 Place;
		int32 Holds;
		FVector3f Middle;
	};
	TArray<FLump> Lumps;
	for (int32 z = 0; z < Cells.Many.Z; z += Finer)
	{
		for (int32 y = 0; y < Cells.Many.Y; y += Finer)
		{
			for (int32 x = 0; x < Cells.Many.X; x += Finer)
			{
				FLump Lump{ 0, 0, FVector3f::ZeroVector };
				for (int32 c = z; c < FMath::Min(z + Finer, Cells.Many.Z); ++c)
				{
					for (int32 b = y; b < FMath::Min(y + Finer, Cells.Many.Y); ++b)
					{
						for (int32 a = x; a < FMath::Min(x + Finer, Cells.Many.X); ++a)
						{
							if (Cells.In[Cells.At(a, b, c)])
							{
								++Lump.Holds;
								Lump.Middle += Cells.Middle(a, b, c);
							}
						}
					}
				}
				if (Lump.Holds > 0)
				{
					Lump.Middle /= float(Lump.Holds);
					Lump.Place = FMath::MortonCode3(uint32(x / Finer)) | (FMath::MortonCode3(uint32(y / Finer)) << 1) | (FMath::MortonCode3(uint32(z / Finer)) << 2);
					Lumps.Add(Lump);
				}
			}
		}
	}
	Lumps.Sort([](const FLump& L, const FLump& R) { return L.Place < R.Place; });
	const double Each = double(Cells.Count) / double(Wants);
	double Passed = 0.0, Next = 0.5 * Each;
	FRandomStream Chance(7919);
	At.Reserve(Wants);
	for (const FLump& Lump : Lumps)
	{
		for (Passed += double(Lump.Holds); Passed > Next && At.Num() < Wants; Next += Each)
		{
			At.Add(Lump.Middle + 0.05f * Spacing * FVector3f(Chance.GetFraction() - 0.5f, Chance.GetFraction() - 0.5f, Chance.GetFraction() - 0.5f));
		}
	}
	// Then each goes to the middle of what is nearer to it than to any other, a few times over (Lloyd's way): they lie as far from one another as there is room for, and right up to every face.
	const float Near = 1.6f * Spacing;
	const FIntVector Boxes(FMath::CeilToInt32(Size.X / Near) + 2, FMath::CeilToInt32(Size.Y / Near) + 2, FMath::CeilToInt32(Size.Z / Near) + 2);
	const FVector3f Corner = Room.Min - FVector3f(Near);
	TArray<int32> First, Following;
	TArray<FVector4f> Sum;
	const auto BoxOf = [&Boxes, &Corner, Near](const FVector3f& Place)
	{
		const FVector3f In = (Place - Corner) / Near;
		return FIntVector(FMath::Clamp(FMath::FloorToInt32(In.X), 0, Boxes.X - 1), FMath::Clamp(FMath::FloorToInt32(In.Y), 0, Boxes.Y - 1), FMath::Clamp(FMath::FloorToInt32(In.Z), 0, Boxes.Z - 1));
	};
	for (int32 Round = 0; Round < 6; ++Round)
	{
		First.Init(INDEX_NONE, Boxes.X * Boxes.Y * Boxes.Z);
		Following.Init(INDEX_NONE, At.Num());
		Sum.Init(FVector4f(0.f, 0.f, 0.f, 0.f), At.Num());
		for (int32 n = 0; n < At.Num(); ++n)
		{
			const FIntVector Box = BoxOf(At[n]);
			int32& Its = First[Box.X + Boxes.X * (Box.Y + Boxes.Y * Box.Z)];
			Following[n] = Its;
			Its = n;
		}
		for (int32 z = 0; z < Cells.Many.Z; ++z)
		{
			for (int32 y = 0; y < Cells.Many.Y; ++y)
			{
				for (int32 x = 0; x < Cells.Many.X; ++x)
				{
					if (!Cells.In[Cells.At(x, y, z)])
					{
						continue;
					}
					const FVector3f Is = Cells.Middle(x, y, z);
					const FVector3f In = (Is - Corner) / Near;
					const FIntVector Box = BoxOf(Is);
					int32 Best = INDEX_NONE;
					float Least = UE_BIG_NUMBER;
					// (of the boxes round it those that lie nearer than the best so far, its own first)
					static constexpr int32 Order[3] = { 0, -1, 1 };
					for (const int32 c : Order)
					{
						const int32 bz = Box.Z + c;
						const float dz = Near * (c == 0 ? 0.f : c < 0 ? In.Z - float(Box.Z) : float(Box.Z + 1) - In.Z);
						if (bz < 0 || bz >= Boxes.Z || dz * dz >= Least)
						{
							continue;
						}
						for (const int32 b : Order)
						{
							const int32 by = Box.Y + b;
							const float dy = Near * (b == 0 ? 0.f : b < 0 ? In.Y - float(Box.Y) : float(Box.Y + 1) - In.Y);
							if (by < 0 || by >= Boxes.Y || dz * dz + dy * dy >= Least)
							{
								continue;
							}
							for (const int32 a : Order)
							{
								const int32 bx = Box.X + a;
								const float dx = Near * (a == 0 ? 0.f : a < 0 ? In.X - float(Box.X) : float(Box.X + 1) - In.X);
								if (bx < 0 || bx >= Boxes.X || dz * dz + dy * dy + dx * dx >= Least)
								{
									continue;
								}
								for (int32 n = First[bx + Boxes.X * (by + Boxes.Y * bz)]; n != INDEX_NONE; n = Following[n])
								{
									if (const float Off = FVector3f::DistSquared(At[n], Is); Off < Least)
									{
										Least = Off;
										Best = n;
									}
								}
							}
						}
					}
					if (Best != INDEX_NONE)
					{
						Sum[Best] += FVector4f(Is, 1.f);
					}
				}
			}
		}
		for (int32 n = 0; n < At.Num(); ++n)
		{
			if (Sum[n].W > 0.f)
			{
				At[n] = FVector3f(Sum[n].X, Sum[n].Y, Sum[n].Z) / Sum[n].W;
			}
		}
	}
	Spacing = FMath::Min(Spacing, SomaMeltCoarsest);
}
