#include "SomaFluidSolver.h"

#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"

#include <algorithm>
#include <atomic>

// ---- What is solid

/** The point of a triangle nearest a point. (Ericson, Real-Time Collision Detection, 5.1.5.) */
static FVector3f SomaFluidNearestOnTriangle(const FVector3f& P, const FVector3f& A, const FVector3f& B, const FVector3f& C)
{
	const FVector3f AB = B - A, AC = C - A, AP = P - A;
	const float D1 = AB | AP, D2 = AC | AP;
	if (D1 <= 0.f && D2 <= 0.f)
	{
		return A;
	}
	const FVector3f BP = P - B;
	const float D3 = AB | BP, D4 = AC | BP;
	if (D3 >= 0.f && D4 <= D3)
	{
		return B;
	}
	const float VC = D1 * D4 - D3 * D2;
	if (VC <= 0.f && D1 >= 0.f && D3 <= 0.f)
	{
		return A + AB * (D1 / FMath::Max(D1 - D3, 1.e-12f));
	}
	const FVector3f CP = P - C;
	const float D5 = AB | CP, D6 = AC | CP;
	if (D6 >= 0.f && D5 <= D6)
	{
		return C;
	}
	const float VB = D5 * D2 - D1 * D6;
	if (VB <= 0.f && D2 >= 0.f && D6 <= 0.f)
	{
		return A + AC * (D2 / FMath::Max(D2 - D6, 1.e-12f));
	}
	const float VA = D3 * D6 - D5 * D4;
	if (VA <= 0.f && (D4 - D3) >= 0.f && (D5 - D6) >= 0.f)
	{
		return B + (C - B) * ((D4 - D3) / FMath::Max((D4 - D3) + (D5 - D6), 1.e-12f));
	}
	const float Over = 1.f / FMath::Max(VA + VB + VC, 1.e-12f);
	return A + AB * (VB * Over) + AC * (VC * Over);
}

/** Whether the straight way from one point to another goes through a triangle, and how far along it. (Moeller and Trumbore.) */
static bool SomaFluidCrosses(const FVector3f& From, const FVector3f& To, const FVector3f& A, const FVector3f& B, const FVector3f& C, float& OutAlong)
{
	const FVector3f Way = To - From, E1 = B - A, E2 = C - A;
	const FVector3f P = Way ^ E2;
	const float Det = E1 | P;
	if (FMath::Abs(Det) < 1.e-12f)
	{
		return false;
	}
	const float Inv = 1.f / Det;
	const FVector3f T = From - A;
	const float U = (T | P) * Inv;
	if (U < 0.f || U > 1.f)
	{
		return false;
	}
	const FVector3f Q = T ^ E1;
	const float V = (Way | Q) * Inv;
	if (V < 0.f || U + V > 1.f)
	{
		return false;
	}
	const float Along = (E2 | Q) * Inv;
	if (Along < 0.f || Along > 1.f)
	{
		return false;
	}
	OutAlong = Along;
	return true;
}

void FSomaFluidSolids::Reset()
{
	static std::atomic<uint32> Last{ 0 };
	Made = ++Last;
	NumClouds = 0;
	Sought = nullptr;
	Surfaces.Reset();
	Shapes.Reset();
	Planes.Reset();
	ShapeCells.At.Reset();
}

int32 FSomaFluidSolids::FCloud::PointOf(int32 Place) const
{
	if (Again == INDEX_NONE)
	{
		return Where.IsValidIndex(Place) ? Where[Place] : INDEX_NONE;
	}
	const int32 Point = Algo::LowerBound(From, Place);
	return From.IsValidIndex(Point) && From[Point] == Place ? Point : INDEX_NONE;
}

FSomaFluidSolids::FCloud& FSomaFluidSolids::AddCloud()
{
	// (adding one may move the others: nobody keeps hold of a cloud over this)
	if (NumClouds >= Clouds.Num())
	{
		Clouds.AddDefaulted();
	}
	FCloud& Cloud = Clouds[NumClouds++];
	Cloud.At.Reset();
	Cloud.Faces.Reset();
	Cloud.Going.Reset();
	Cloud.From.Reset();
	Cloud.Where.Reset();
	Cloud.Vertex.Reset();
	Cloud.Missed.Reset();
	Cloud.Part.Reset();
	Cloud.Speaks.Reset();
	Cloud.Covers = 1.2f;
	Cloud.bStands = false;
	Cloud.Tag = INDEX_NONE;
	Cloud.Again = INDEX_NONE;
	Cloud.Body = INDEX_NONE;
	Cloud.Took = 0.f;
	Cloud.bJumped = false;
	Cloud.bSorted = false;
	return Cloud;
}

FIntVector FSomaFluidSolids::FCloud::CellsFor(int32 NumPoints)
{
	// (two cells to a point, and no more than four: whoever looks through those round a place then finds hardly a point
	// there that is another cell's, and clearing and summing them all takes no longer than sorting the points does)
	FIntVector Out(LeastCells);
	for (int32 Axis = 0; int64(Out.X) * Out.Y * Out.Z < 2 * int64(NumPoints) && Out.Z < MostCells; Axis = (Axis + 1) % 3)
	{
		Out[Axis] *= 2;
	}
	return Out;
}

void FSomaFluidSolids::SortCloud(FCloud& Cloud)
{
	Cloud.bSorted = false;
	const int32 Count = Cloud.At.Num();
	if (Count == 0 || Cloud.Faces.Num() != Count || Cloud.Going.Num() != Count)
	{
		return;
	}
	if (Cloud.Speaks.Num() != Count)
	{
		Cloud.Speaks.Reset();
	}
	// (cells as far across as a point reaches, so that what is within reach of a place is in its cell or one next to it)
	Cloud.Cell = FMath::Max(Cloud.Covers, 0.25f);
	// (Those that speak, and every one: each is sorted by itself, from what is only read here. So both at once, and the box round them all beside them, unless there are so few that calling another core takes as long.)
	ParallelFor(TEXT("SomaFluidSortsPoints"), Cloud.Speaks.Num() > 0 ? 3 : 2, 1, [&Cloud](int32 Which)
	{
		if (Which == 1)
		{
			FBox3f Box(ForceInit);
			for (const FVector3f& Point : Cloud.At)
			{
				Box += Point;
			}
			Cloud.Bounds = Box.ExpandBy(Cloud.Covers + 0.01f);
			return;
		}
		SortPoints(Cloud, Which == 0, Which == 0 ? Cloud.Speaking : Cloud.Every);
	}, Count < 4096 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
	Cloud.bSorted = true;
}

void FSomaFluidSolids::SortPoints(const FCloud& Cloud, bool bSpeaking, FCloud::FCells& Into)
{
	// (which of them: numbers of points in Into.CellPoints for now, if it is not simply all)
	const uint8* const Speaks = bSpeaking && Cloud.Speaks.Num() > 0 ? Cloud.Speaks.GetData() : nullptr;
	const int32 All = Cloud.At.Num();
	int32 Count = All;
	if (Speaks)
	{
		Count = 0;
		for (int32 p = 0; p < All; ++p)
		{
			Count += Speaks[p];
		}
	}
	Into.Cells = FCloud::CellsFor(Count);
	const int32 NumCells = Into.Cells.X * Into.Cells.Y * Into.Cells.Z;
	Into.CellStart.SetNumUninitialized(NumCells + 1, EAllowShrinking::No);
	int32* const Start = Into.CellStart.GetData();
	FMemory::Memzero(Start, sizeof(int32) * NumCells);
	Into.Cursor.SetNumUninitialized(All, EAllowShrinking::No);
	const float Over = 1.f / Cloud.Cell;
	ParallelFor(TEXT("SomaFluidCloudCells"), All, 4096, [&Cloud, &Into, Speaks, Over](int32 p)
	{
		if (Speaks && !Speaks[p])
		{
			Into.Cursor[p] = INDEX_NONE;
			return;
		}
		const FVector3f In = Cloud.At[p] * Over;
		Into.Cursor[p] = Into.CellAt(FMath::FloorToInt32(In.X), FMath::FloorToInt32(In.Y), FMath::FloorToInt32(In.Z));
	});
	const int32* const CellOf = Into.Cursor.GetData();
	for (int32 p = 0; p < All; ++p)
	{
		if (CellOf[p] != INDEX_NONE)
		{
			++Start[CellOf[p]];
		}
	}
	// (how many are in each, summed, is where each cell's run ends. It is filled from there, counting the end down as it goes:
	// when all are placed, that is where it starts)
	int32 Sum = 0;
	for (int32 c = 0; c < NumCells; ++c)
	{
		Sum += Start[c];
		Start[c] = Sum;
	}
	Start[NumCells] = Count;
	Into.CellPoints.SetNumUninitialized(Count, EAllowShrinking::No);
	int32* const Points = Into.CellPoints.GetData();
	for (int32 p = All - 1; p >= 0; --p)
	{
		if (CellOf[p] != INDEX_NONE)
		{
			Points[--Start[CellOf[p]]] = p;
		}
	}
	if (!bSpeaking)
	{
		return;
	}
	// (where it is near at all: which cells have points, and then those next to them as well, along each axis in turn. The
	// cells are counted round, and so are a word's bits, which are a row's cells as many times over as they go into it.)
	const int32 Along = Into.Cells.Y, Rows = Along * Into.Cells.Z, InRow = int32(FMath::FloorLog2(uint32(Into.Cells.X)));
	const uint64 Again = InRow < 6 ? ~uint64(0) / ((uint64(1) << Into.Cells.X) - 1) : 1;
	static_assert(FCloud::MostCells == 64);
	uint64 Has[FCloud::MostCells * FCloud::MostCells], Wide[FCloud::MostCells * FCloud::MostCells];
	FMemory::Memzero(Has, sizeof(uint64) * Rows);
	for (int32 c = 0; c < NumCells; ++c)
	{
		if (Start[c + 1] > Start[c])
		{
			Has[c >> InRow] |= Again << (c & (Into.Cells.X - 1));
		}
	}
	for (int32 r = 0; r < Rows; ++r)
	{
		uint64& Row = Has[r];
		Row |= (Row << 1) | (Row >> 63) | (Row >> 1) | (Row << 63);
	}
	Into.CellNear.SetNumUninitialized(Rows, EAllowShrinking::No);
	for (int32 r = 0; r < Rows; ++r)
	{
		const int32 Layer = r & ~(Along - 1);
		Wide[r] = Has[r] | Has[Layer | ((r + 1) & (Along - 1))] | Has[Layer | ((r + Along - 1) & (Along - 1))];
	}
	for (int32 r = 0; r < Rows; ++r)
	{
		Into.CellNear[r] = Wide[r] | Wide[(r + Along) & (Rows - 1)] | Wide[(r + Rows - Along) & (Rows - 1)];
	}
}

void FSomaFluidSolids::FSurface::Sort(float Reach, bool bOften)
{
	bSorted = false;
	const int32 NumTriangles = Triangles.Num() / 3;
	if (At.Num() == 0 || NumTriangles == 0)
	{
		return;
	}
	FBox3f Box(ForceInit);
	for (const FVector3f& Point : At)
	{
		Box += Point;
	}
	Bounds = Box.ExpandBy(Reach + 0.5f);
	const FVector3f Size = Bounds.GetSize();
	Corners.SetNumUninitialized(4 * NumTriangles, EAllowShrinking::No);
	for (int32 t = 0; t < NumTriangles; ++t)
	{
		const FVector3f& A = At[Triangles[3 * t]];
		const FVector3f& B = At[Triangles[3 * t + 1]];
		const FVector3f& C = At[Triangles[3 * t + 2]];
		const FVector3d Faces = ((FVector3d(B) - FVector3d(A)) ^ (FVector3d(C) - FVector3d(A))).GetSafeNormal();
		Corners[4 * t] = FVector4f(A, 0.f);
		Corners[4 * t + 1] = FVector4f(B, 0.f);
		Corners[4 * t + 2] = FVector4f(C, 0.f);
		Corners[4 * t + 3] = FVector4f(FVector3f(Faces), float(Faces | FVector3d(A)));
	}
	// (cells a reach across; larger if that would be more than some for each triangle, or if the triangles are so large that all of them together would lie in very many.
	// A flight of ten steps, of 440 triangles, lay in cells of 40 cm with up to 24 in each: a jet that struck it cost twice what it does on a floor.)
	const float MostCells = FMath::Clamp((bOften ? 4.f : 32.f) * float(NumTriangles), 512.f, 500000.f);
	const int32 MostListed = FMath::Max(bOften ? 8192 : 65536, 8 * NumTriangles);
	float Wide = FMath::Max(Reach, 0.5f);
	while ((Size.X / Wide + 1.f) * (Size.Y / Wide + 1.f) * (Size.Z / Wide + 1.f) > MostCells)
	{
		Wide *= 1.05f;
	}
	Low = Bounds.Min;
	const auto EachCell = [this](int32 Triangle, const auto& Do)
	{
		const FVector3f A(Corners[4 * Triangle]), B(Corners[4 * Triangle + 1]), C(Corners[4 * Triangle + 2]);
		const FVector3f Least = (FVector3f::Min3(A, B, C) - Low) / Cell, Most = (FVector3f::Max3(A, B, C) - Low) / Cell;
		const FIntVector First(FMath::Clamp(FMath::FloorToInt32(Least.X), 0, Cells.X - 1), FMath::Clamp(FMath::FloorToInt32(Least.Y), 0, Cells.Y - 1), FMath::Clamp(FMath::FloorToInt32(Least.Z), 0, Cells.Z - 1));
		const FIntVector Last(FMath::Clamp(FMath::FloorToInt32(Most.X), 0, Cells.X - 1), FMath::Clamp(FMath::FloorToInt32(Most.Y), 0, Cells.Y - 1), FMath::Clamp(FMath::FloorToInt32(Most.Z), 0, Cells.Z - 1));
		const FVector4f& Plane = Corners[4 * Triangle + 3];
		const float Half = (0.5f * Cell + 0.01f) * (FMath::Abs(Plane.X) + FMath::Abs(Plane.Y) + FMath::Abs(Plane.Z)) + 0.01f;
		for (int32 z = First.Z; z <= Last.Z; ++z)
		{
			for (int32 y = First.Y; y <= Last.Y; ++y)
			{
				for (int32 x = First.X; x <= Last.X; ++x)
				{
					// (only where its plane goes through)
					if (FMath::Abs(Over(Triangle, Low + (FVector3f(float(x), float(y), float(z)) + 0.5f) * Cell)) <= Half)
					{
						Do((z * Cells.Y + y) * Cells.X + x);
					}
				}
			}
		}
	};
	int32 NumCells = 0;
	for (;; Wide *= 1.25f)
	{
		Cell = Wide;
		Cells = FIntVector(FMath::FloorToInt32(Size.X / Wide) + 1, FMath::FloorToInt32(Size.Y / Wide) + 1, FMath::FloorToInt32(Size.Z / Wide) + 1);
		NumCells = Cells.X * Cells.Y * Cells.Z;
		CellStart.Init(0, NumCells + 1);
		int32 Listed = 0;
		for (int32 t = 0; t < NumTriangles && (Listed <= MostListed || NumCells == 1); ++t)
		{
			EachCell(t, [this, &Listed](int32 In)
			{
				++CellStart[In + 1];
				++Listed;
			});
		}
		if (Listed <= MostListed || NumCells == 1)
		{
			break;
		}
	}
	for (int32 c = 0; c < NumCells; ++c)
	{
		CellStart[c + 1] += CellStart[c];
	}
	CellTriangles.SetNumUninitialized(CellStart[NumCells], EAllowShrinking::No);
	TArray<int32> Filled;
	Filled.SetNumUninitialized(NumCells);
	FMemory::Memcpy(Filled.GetData(), CellStart.GetData(), sizeof(int32) * NumCells);
	for (int32 t = 0; t < NumTriangles; ++t)
	{
		EachCell(t, [this, &Filled, t](int32 In)
		{
			CellTriangles[Filled[In]++] = t;
		});
	}
	bSorted = true;
}

void FSomaFluidSolids::Sort(float Reach, float Goes, const FBox3f& Liquid)
{
	for (FShape& Shape : Shapes)
	{
		// (the room it takes up, as whoever made it said. And as far round that as a particle can have come at once: one that has gone right
		// through something thin is found by where it was, from behind it.)
		if (!Shape.Bounds.IsValid)
		{
			const float Round = Shape.Kind == FShape::EKind::Ball ? Shape.Radius : Shape.Kind == FShape::EKind::Rod ? Shape.Radius + Shape.HalfLength : Shape.Kind == FShape::EKind::Box ? Shape.Half.Size() : Shape.Round;
			Shape.Bounds = FBox3f(Shape.Middle - FVector3f(Round), Shape.Middle + FVector3f(Round));
		}
		Shape.Bounds = Shape.Bounds.ExpandBy(Reach + Goes);
	}
	ParallelFor(NumClouds + 1, [this, &Liquid](int32 Index)
	{
		if (Index < NumClouds)
		{
			SortCloud(Clouds[Index]);
		}
		else
		{
			SortShapes(Liquid);
		}
	});
	MostPart = 0;
	for (int32 Cloud = 0; Cloud < NumClouds; ++Cloud)
	{
		for (const int32 Part : Clouds[Cloud].Part)
		{
			MostPart = FMath::Max(MostPart, Part);
		}
	}
	for (const auto& Surface : Surfaces)
	{
		MostPart = FMath::Max(MostPart, Surface->Part);
	}
	for (const FShape& Shape : Shapes)
	{
		MostPart = FMath::Max(MostPart, Shape.Part);
	}
}

void FSomaFluidSolids::SortShapes(const FBox3f& Liquid)
{
	// The room in question: as far as the shapes reach, and of that only where the liquid is.
	FBox3f Room(ForceInit);
	for (const FShape& Shape : Shapes)
	{
		Room += Shape.Bounds;
	}
	if (Liquid.IsValid && Room.IsValid && Room.Intersect(Liquid))
	{
		Room = Room.Overlap(Liquid);
	}
	FShapeCells& Into = ShapeCells;
	Into.Low = Room.IsValid ? Room.Min : FVector3f::ZeroVector;
	const FVector3f Wide = Room.IsValid ? Room.GetSize() : FVector3f::ZeroVector;
	// Cells as small as pays: so many that they, and all that is told in them, are written in a moment each frame. (Of a handful of shapes each is asked.)
	constexpr int32 MostCells = 32768, MostTold = 65536, Few = 4;
	// (a hair more than a shape's room, for the graphics chip works out which cell a place is in by itself)
	const FVector3f Hair(0.02f);
	int32 Num = 1;
	int64 Told = Shapes.Num();
	for (float Cell = 20.f;; Cell *= 1.25f)
	{
		const auto Across = [Cell](float Long) { return FMath::Clamp(FMath::CeilToInt32(FMath::Min(Long / Cell, 1.e6f)), 1, MostCells + 1); };
		Into.Per = 1.f / Cell;
		Into.Cells = Shapes.Num() > Few ? FIntVector(Across(Wide.X), Across(Wide.Y), Across(Wide.Z)) : FIntVector(1, 1, 1);
		if (const int64 All = int64(Into.Cells.X) * int64(Into.Cells.Y) * int64(Into.Cells.Z); All <= MostCells)
		{
			Num = int32(All);
			Told = 0;
			for (const FShape& Shape : Shapes)
			{
				const FIntVector First = Into.CellAt(Shape.Bounds.Min - Hair), Last = Into.CellAt(Shape.Bounds.Max + Hair);
				Told += int64(Last.X - First.X + 1) * int64(Last.Y - First.Y + 1) * int64(Last.Z - First.Z + 1);
			}
			if (Told <= MostTold || Num == 1)
			{
				break;
			}
		}
	}
	Into.At.SetNumUninitialized(Num + 1 + int32(Told), EAllowShrinking::No);
	uint32* const At = Into.At.GetData();
	FMemory::Memzero(At, sizeof(uint32) * (Num + 1));
	const auto EachCell = [&Into, &Hair](const FShape& Shape, const auto& Fn)
	{
		const FIntVector First = Into.CellAt(Shape.Bounds.Min - Hair), Last = Into.CellAt(Shape.Bounds.Max + Hair);
		for (int32 z = First.Z; z <= Last.Z; ++z)
		{
			for (int32 y = First.Y; y <= Last.Y; ++y)
			{
				const int32 Row = (z * Into.Cells.Y + y) * Into.Cells.X;
				for (int32 x = First.X; x <= Last.X; ++x)
				{
					Fn(Row + x);
				}
			}
		}
	};
	for (const FShape& Shape : Shapes)
	{
		EachCell(Shape, [At](int32 Cell) { ++At[Cell]; });
	}
	uint32 Ends = uint32(Num + 1);
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		Ends += At[Cell];
		At[Cell] = Ends;
	}
	At[Num] = Ends;
	// (from the last shape to the first, each before those that are there already: so what was a cell's end becomes its beginning)
	for (int32 n = Shapes.Num() - 1; n >= 0; --n)
	{
		EachCell(Shapes[n], [At, n](int32 Cell) { At[--At[Cell]] = uint32(n); });
	}
}

int32 FSomaFluidSolids::PartOf(const FSomaFluidTouch& Touch) const
{
	if (IsCloud(Touch.Solid))
	{
		const FCloud& Cloud = Clouds[Touch.Solid];
		return Cloud.Part.IsValidIndex(Touch.Element) ? Cloud.Part[Touch.Element] : 0;
	}
	return IsSurface(Touch.Solid) ? Surfaces[Touch.Solid - NumClouds]->Part : IsShape(Touch.Solid) ? Shapes[Touch.Solid - NumClouds - Surfaces.Num()].Part : 0;
}

float FSomaFluidSolids::OffShape(const FShape& Shape, const FVector3f& Point, FVector3f& OutFaces) const
{
	const FVector3f In = Shape.Turn.UnrotateVector(Point - Shape.Middle);
	float Distance = 1.e9f;
	FVector3f Faces = FVector3f::UpVector;
	switch (Shape.Kind)
	{
	case FShape::EKind::Ball:
	{
		const float Far = In.Size();
		Distance = Far - Shape.Radius;
		Faces = Far > 1.e-4f ? In / Far : FVector3f::UpVector;
		break;
	}
	case FShape::EKind::Rod:
	{
		const FVector3f Off = In - FVector3f(0.f, 0.f, FMath::Clamp(In.Z, -Shape.HalfLength, Shape.HalfLength));
		const float Far = Off.Size();
		Distance = Far - Shape.Radius;
		Faces = Far > 1.e-4f ? Off / Far : FVector3f::ForwardVector;
		break;
	}
	case FShape::EKind::Box:
	{
		const FVector3f Past = In.GetAbs() - Shape.Half;
		const FVector3f Sign(In.X < 0.f ? -1.f : 1.f, In.Y < 0.f ? -1.f : 1.f, In.Z < 0.f ? -1.f : 1.f);
		if (Past.X <= 0.f && Past.Y <= 0.f && Past.Z <= 0.f)
		{
			// (inside: out by the nearest face)
			if (Past.X >= Past.Y && Past.X >= Past.Z)
			{
				Distance = Past.X;
				Faces = FVector3f(Sign.X, 0.f, 0.f);
			}
			else if (Past.Y >= Past.Z)
			{
				Distance = Past.Y;
				Faces = FVector3f(0.f, Sign.Y, 0.f);
			}
			else
			{
				Distance = Past.Z;
				Faces = FVector3f(0.f, 0.f, Sign.Z);
			}
		}
		else
		{
			const FVector3f Outside(FMath::Max(Past.X, 0.f), FMath::Max(Past.Y, 0.f), FMath::Max(Past.Z, 0.f));
			Distance = Outside.Size();
			Faces = Outside * Sign / FMath::Max(Distance, 1.e-6f);
		}
		break;
	}
	case FShape::EKind::Hull:
	{
		// (how far past the plane it is furthest past: right inside the hull and at its faces, a little short of
		// the truth off its edges and corners)
		Distance = -1.e9f;
		for (int32 p = Shape.PlaneFirst; p < Shape.PlaneFirst + Shape.PlaneNum; ++p)
		{
			const FVector4f& Plane = Planes[p];
			if (const float Past = In.X * Plane.X + In.Y * Plane.Y + In.Z * Plane.Z - Plane.W; Past > Distance)
			{
				Distance = Past;
				Faces = FVector3f(Plane.X, Plane.Y, Plane.Z);
			}
		}
		break;
	}
	}
	OutFaces = Shape.Turn.RotateVector(Faces);
	return Distance;
}

void FSomaFluidSolids::Enters(const FShape& Shape, const FVector3f& From, const FVector3f& Point, float& InOutDistance, FVector3f& InOutFaces) const
{
	if (Shape.Kind != FShape::EKind::Box && Shape.Kind != FShape::EKind::Hull)
	{
		return;
	}
	// (the way from one place to the other, cut off at each face in turn: what is left of it runs inside. It came in by the
	// face it was last outside of.)
	const FVector3f A = Shape.Turn.UnrotateVector(From - Shape.Middle), B = Shape.Turn.UnrotateVector(Point - Shape.Middle);
	float In = 0.f, Out = 1.f, Past = 0.f;
	FVector3f Way = FVector3f::ZeroVector;
	bool bEnters = false;
	const auto Cuts = [&](const FVector3f& Faces, float Was, float Is)
	{
		if (Was > 0.f && Is > 0.f)
		{
			return false;
		}
		if (Was > 0.f)
		{
			if (const float At = Was / (Was - Is); At >= In)
			{
				In = At;
				Way = Faces;
				Past = Is;
				bEnters = true;
			}
		}
		else if (Is > 0.f)
		{
			Out = FMath::Min(Out, Was / (Was - Is));
		}
		return true;
	};
	if (Shape.Kind == FShape::EKind::Box)
	{
		for (int32 n = 0; n < 3; ++n)
		{
			FVector3f Axis = FVector3f::ZeroVector;
			Axis[n] = 1.f;
			if (!Cuts(Axis, A[n] - Shape.Half[n], B[n] - Shape.Half[n]) || !Cuts(-Axis, -A[n] - Shape.Half[n], -B[n] - Shape.Half[n]))
			{
				return;
			}
		}
	}
	else
	{
		for (int32 p = Shape.PlaneFirst; p < Shape.PlaneFirst + Shape.PlaneNum; ++p)
		{
			const FVector4f& Plane = Planes[p];
			const FVector3f Faces(Plane.X, Plane.Y, Plane.Z);
			if (!Cuts(Faces, (A | Faces) - Plane.W, (B | Faces) - Plane.W))
			{
				return;
			}
		}
	}
	if (bEnters && In < Out)
	{
		InOutDistance = Past;
		InOutFaces = Shape.Turn.RotateVector(Way);
	}
}

bool FSomaFluidSolids::PointNearest(int32 Index, const FVector3f& Place, FVector3f& Out) const
{
	if (!IsCloud(Index))
	{
		return false;
	}
	const FCloud& Cloud = Clouds[Index];
	float Least = FMath::Square(Cloud.Covers);
	int32 Is = INDEX_NONE;
	EachNear(Index, Place, Cloud.Covers, [&Least, &Is](int32 p, float OffSquared)
	{
		if (OffSquared < Least)
		{
			Least = OffSquared;
			Is = p;
		}
	}, true);
	if (Is == INDEX_NONE)
	{
		return false;
	}
	Out = Cloud.At[Is];
	return true;
}

bool FSomaFluidSolids::Nearest(const FVector3f& Point, const FVector3f& From, float Reach, FSomaFluidTouch& Out) const
{
	float Best = Reach;
	bool bFound = false;
	int32 Within = 0;
	bool bFolds = false;
	for (int32 c = 0; c < NumClouds; ++c)
	{
		const FCloud& Cloud = Clouds[c];
		if (!Cloud.bSorted || !Cloud.Bounds.IsInside(Point))
		{
			continue;
		}
		// Where the surface is, by the points of it within reach: each says how far over it the place is (along the
		// way the surface faces there), and they are weighed by how near they are.
		const float Covers = Cloud.Covers, CoversSquared = Covers * Covers, OverSquared = 1.f / CoversSquared;
		const FCloud::FCells& By = Cloud.Speaking;
		const FVector3f In = Point / Cloud.Cell;
		const int32 X = FMath::FloorToInt32(In.X), Y = FMath::FloorToInt32(In.Y), Z = FMath::FloorToInt32(In.Z);
		float Weight = 0.f, Over = 0.f, NearestSquared = CoversSquared, WeightHere = 0.f;
		// (Here: of those alone that are turned here)
		FVector3f Faces = FVector3f::ZeroVector, Going = FVector3f::ZeroVector, FacesHere = FVector3f::ZeroVector;
		int32 NearestPoint = INDEX_NONE;
		const uint8* const Missed = Sought && Cloud.Missed.Num() > 0 ? Cloud.Missed.GetData() : nullptr;
		bool bSought = false;
		for (int32 z = Z - 1; z <= Z + 1; ++z)
		{
			for (int32 y = Y - 1; y <= Y + 1; ++y)
			{
				for (int32 x = X - 1; x <= X + 1; ++x)
				{
					const int32 Cell = By.CellAt(x, y, z);
					for (int32 k = By.CellStart[Cell]; k < By.CellStart[Cell + 1]; ++k)
					{
						const int32 p = By.CellPoints[k];
						const FVector3f Off = Point - Cloud.At[p];
						const float Squared = Off.SizeSquared();
						if (Squared >= CoversSquared)
						{
							continue;
						}
						bSought = bSought || (Missed && Missed[p] != 0);
						float Counts = 1.f - Squared * OverSquared;
						Counts *= Counts;
						const float Past = Off | Cloud.Faces[p];
						Weight += Counts;
						Over += Counts * Past;
						Faces += Cloud.Faces[p] * Counts;
						Going += Cloud.Going[p] * Counts;
						if (Past > 0.f)
						{
							WeightHere += Counts;
							FacesHere += Cloud.Faces[p] * Counts;
						}
						if (Squared < NearestSquared)
						{
							NearestSquared = Squared;
							NearestPoint = p;
						}
					}
				}
			}
		}
		if (bSought)
		{
			Sought->fetch_add(1, std::memory_order_relaxed);
		}
		if (NearestPoint == INDEX_NONE || Weight <= 1.e-6f)
		{
			continue;
		}
		FVector3f Way = Faces / Weight;
		float Distance = Over / Weight;
		const float Agree = Way.Size();
		if (Agree > 0.5f)
		{
			Way /= Agree;
		}
		else
		{
			// (between two faces of it that look at each other: it goes by the nearer)
			Way = Cloud.Faces[NearestPoint];
			Distance = (Point - Cloud.At[NearestPoint]) | Way;
		}
		Within += int32(Distance < Reach);
		bFolds |= Agree < 0.95f;
		if (Distance < Best)
		{
			Best = Distance;
			Out.Distance = Distance;
			Out.Faces = Way;
			Out.Going = Going / Weight;
			Out.Solid = c;
			Out.Element = NearestPoint;
			Out.Bends = uint8(254.f * FMath::Clamp(1.f - (Agree > 0.5f ? Agree : WeightHere > 1.e-6f ? FacesHere.Size() / WeightHere : 1.f), 0.f, 1.f) + 0.5f);
			bFound = true;
		}
	}
	for (int32 s = 0; s < Surfaces.Num(); ++s)
	{
		const FSurface* Surface = Surfaces[s].Get();
		if (!Surface || !Surface->bSorted || !(Surface->Bounds.IsInside(Point) || Surface->Bounds.IsInside(From)))
		{
			continue;
		}
		const float Over = 1.f / Surface->Cell;
		const FVector3f Least = (FVector3f::Min(Point, From) - FVector3f(Reach) - Surface->Low) * Over, Most = (FVector3f::Max(Point, From) + FVector3f(Reach) - Surface->Low) * Over;
		const bool bMoved = !From.Equals(Point, 1.e-5f);
		float NearestSquared = Reach * Reach, Crossed = 2.f, Found = Reach + 0.01f;
		int32 Triangle = INDEX_NONE, CrossedTriangle = INDEX_NONE;
		FVector3f On = FVector3f::ZeroVector;
		for (int32 z = FMath::Max(FMath::FloorToInt32(Least.Z), 0); z <= FMath::Min(FMath::FloorToInt32(Most.Z), Surface->Cells.Z - 1); ++z)
		{
			for (int32 y = FMath::Max(FMath::FloorToInt32(Least.Y), 0); y <= FMath::Min(FMath::FloorToInt32(Most.Y), Surface->Cells.Y - 1); ++y)
			{
				for (int32 x = FMath::Max(FMath::FloorToInt32(Least.X), 0); x <= FMath::Min(FMath::FloorToInt32(Most.X), Surface->Cells.X - 1); ++x)
				{
					const int32 Cell = (z * Surface->Cells.Y + y) * Surface->Cells.X + x;
					for (int32 k = Surface->CellStart[Cell]; k < Surface->CellStart[Cell + 1]; ++k)
					{
						const int32 t = Surface->CellTriangles[k];
						if (t == Triangle || t == CrossedTriangle)
						{
							continue;
						}
						// (its plane first: from further off that than what has been found, on the same side as before, it is neither the nearest nor gone through)
						if (const float Stands = Surface->Over(t, Point), Stood = Surface->Over(t, From); FMath::Abs(Stands) > Found && Stands * Stood > 0.f && FMath::Abs(Stood) > 0.01f)
						{
							continue;
						}
						const FVector3f& A = Surface->At[Surface->Triangles[3 * t]];
						const FVector3f& B = Surface->At[Surface->Triangles[3 * t + 1]];
						const FVector3f& C = Surface->At[Surface->Triangles[3 * t + 2]];
						float Along = 0.f;
						// (of two gone through at the same place, or as near, the first of the mesh's own: which cell it was found in first says nothing)
						if (bMoved && SomaFluidCrosses(From, Point, A, B, C, Along) && (Along < Crossed || (Along == Crossed && t < CrossedTriangle)))
						{
							Crossed = Along;
							CrossedTriangle = t;
						}
						const FVector3f Here = SomaFluidNearestOnTriangle(Point, A, B, C);
						if (const float Far = FVector3f::DistSquared(Point, Here); Far < NearestSquared || (Far == NearestSquared && t < Triangle))
						{
							NearestSquared = Far;
							Found = FMath::Sqrt(Far) + 0.01f;
							Triangle = t;
							On = Here;
						}
					}
				}
			}
		}
		const int32 Uses = CrossedTriangle != INDEX_NONE ? CrossedTriangle : Triangle;
		if (Uses == INDEX_NONE)
		{
			continue;
		}
		const FVector3f& A = Surface->At[Surface->Triangles[3 * Uses]];
		const FVector3f& B = Surface->At[Surface->Triangles[3 * Uses + 1]];
		const FVector3f& C = Surface->At[Surface->Triangles[3 * Uses + 2]];
		FVector3f Flat = ((B - A) ^ (C - A)).GetSafeNormal(1.e-12f, FVector3f::UpVector);
		float Distance = 0.f;
		FVector3f Way = Flat;
		if (CrossedTriangle != INDEX_NONE)
		{
			// (it has gone through: it is inside by how far it is past, and the way out is the way it came from)
			if (((From - A) | Flat) < 0.f)
			{
				Flat = -Flat;
			}
			Way = Flat;
			Distance = FMath::Min((Point - A) | Flat, 0.f);
		}
		else
		{
			// (solid from both sides: so far off it, on whichever side it is)
			Distance = FMath::Sqrt(NearestSquared);
			if (Distance > 1.e-4f)
			{
				Way = (Point - On) / Distance;
			}
			else if (((From - A) | Flat) < 0.f)
			{
				Way = -Flat;
			}
		}
		// (a floor and a wall can be one mesh)
		bFolds = true;
		if (Distance < Best)
		{
			Best = Distance;
			Out.Distance = Distance;
			Out.Faces = Way;
			Out.Going = Surface->Going + (Surface->Turning ^ (Point - Surface->Middle));
			Out.Solid = NumClouds + s;
			Out.Element = Uses;
			Out.Bends = 0;
			bFound = true;
		}
	}
	const bool bCame = !From.Equals(Point, 1.e-5f);
	for (const uint32 s : ShapesNear(Point))
	{
		const FShape& Shape = Shapes[s];
		if (!Shape.Bounds.IsInside(Point))
		{
			continue;
		}
		FVector3f Faces;
		float Distance = OffShape(Shape, Point, Faces);
		if (bCame)
		{
			Enters(Shape, From, Point, Distance, Faces);
		}
		Within += int32(Distance < Reach);
		if (Distance < Best)
		{
			Best = Distance;
			Out.Distance = Distance;
			Out.Faces = Faces;
			Out.Going = Shape.Going + (Shape.Turning ^ (Point - Shape.Middle));
			Out.Solid = NumClouds + Surfaces.Num() + int32(s);
			Out.Element = INDEX_NONE;
			Out.Bends = 0;
			bFound = true;
		}
	}
	Out.bMore = bFolds || Within > 1;
	return bFound;
}

bool FSomaFluidSolids::Another(const FVector3f& Point, float Reach, const FSomaFluidTouch* const* Had, int32 NumHad, FSomaFluidTouch& Out) const
{
	// (another way: by more than some forty-five degrees. And in front of those: what sticks out has faces that look
	// different ways too, but none of them stands up in front of another)
	const auto IsOther = [Had, NumHad](const FVector3f& Faces)
	{
		for (int32 n = 0; n < NumHad; ++n)
		{
			if ((Faces | Had[n]->Faces) >= 0.7f)
			{
				return false;
			}
		}
		return true;
	};
	// (how high a place stands over each of those: the least of it)
	const auto Stands = [&Point, Had, NumHad](const FVector3f& Place)
	{
		float Least = UE_BIG_NUMBER;
		for (int32 n = 0; n < NumHad; ++n)
		{
			Least = FMath::Min(Least, Had[n]->Distance + ((Place - Point) | Had[n]->Faces));
		}
		return Least;
	};
	float Best = Reach;
	bool bFound = false;
	for (int32 c = 0; c < NumClouds; ++c)
	{
		const FCloud& Cloud = Clouds[c];
		if (!Cloud.bSorted || !Cloud.Bounds.IsInside(Point))
		{
			continue;
		}
		const float Covers = Cloud.Covers, CoversSquared = Covers * Covers, OverSquared = 1.f / CoversSquared;
		const FCloud::FCells& By = Cloud.Speaking;
		const FVector3f In = Point / Cloud.Cell;
		const int32 X = FMath::FloorToInt32(In.X), Y = FMath::FloorToInt32(In.Y), Z = FMath::FloorToInt32(In.Z);
		float Weight = 0.f, Over = 0.f, NearestSquared = CoversSquared;
		FVector3f Faces = FVector3f::ZeroVector, Going = FVector3f::ZeroVector;
		int32 NearestPoint = INDEX_NONE;
		const uint8* const Missed = Sought && Cloud.Missed.Num() > 0 ? Cloud.Missed.GetData() : nullptr;
		bool bSought = false;
		for (int32 z = Z - 1; z <= Z + 1; ++z)
		{
			for (int32 y = Y - 1; y <= Y + 1; ++y)
			{
				for (int32 x = X - 1; x <= X + 1; ++x)
				{
					const int32 Cell = By.CellAt(x, y, z);
					for (int32 k = By.CellStart[Cell]; k < By.CellStart[Cell + 1]; ++k)
					{
						const int32 p = By.CellPoints[k];
						const FVector3f Off = Point - Cloud.At[p];
						const float Squared = Off.SizeSquared(), Past = Off | Cloud.Faces[p];
						// (a point of the far side of something thin looks another way too, but has this one behind it)
						if (Squared >= CoversSquared || Past < -0.25f * Covers || !IsOther(Cloud.Faces[p]) || Stands(Cloud.At[p]) < 0.05f * Covers)
						{
							continue;
						}
						bSought = bSought || (Missed && Missed[p] != 0);
						float Counts = 1.f - Squared * OverSquared;
						Counts *= Counts;
						Weight += Counts;
						Over += Counts * Past;
						Faces += Cloud.Faces[p] * Counts;
						Going += Cloud.Going[p] * Counts;
						if (Squared < NearestSquared)
						{
							NearestSquared = Squared;
							NearestPoint = p;
						}
					}
				}
			}
		}
		if (bSought)
		{
			Sought->fetch_add(1, std::memory_order_relaxed);
		}
		if (NearestPoint == INDEX_NONE || Weight <= 1.e-6f)
		{
			continue;
		}
		FVector3f Way = Faces / Weight;
		float Distance = Over / Weight;
		if (const float Agree = Way.Size(); Agree > 0.5f)
		{
			Way /= Agree;
		}
		else
		{
			Way = Cloud.Faces[NearestPoint];
			Distance = (Point - Cloud.At[NearestPoint]) | Way;
		}
		if (Distance < Best && IsOther(Way))
		{
			Best = Distance;
			Out.Distance = Distance;
			Out.Faces = Way;
			Out.Going = Going / Weight;
			Out.Solid = c;
			Out.Element = NearestPoint;
			bFound = true;
		}
	}
	for (int32 s = 0; s < Surfaces.Num(); ++s)
	{
		const FSurface* Surface = Surfaces[s].Get();
		if (!Surface || !Surface->bSorted || !Surface->Bounds.IsInside(Point))
		{
			continue;
		}
		const float Over = 1.f / Surface->Cell;
		const FVector3f Least = (Point - FVector3f(Best) - Surface->Low) * Over, Most = (Point + FVector3f(Best) - Surface->Low) * Over;
		for (int32 z = FMath::Max(FMath::FloorToInt32(Least.Z), 0); z <= FMath::Min(FMath::FloorToInt32(Most.Z), Surface->Cells.Z - 1); ++z)
		{
			for (int32 y = FMath::Max(FMath::FloorToInt32(Least.Y), 0); y <= FMath::Min(FMath::FloorToInt32(Most.Y), Surface->Cells.Y - 1); ++y)
			{
				for (int32 x = FMath::Max(FMath::FloorToInt32(Least.X), 0); x <= FMath::Min(FMath::FloorToInt32(Most.X), Surface->Cells.X - 1); ++x)
				{
					const int32 Cell = (z * Surface->Cells.Y + y) * Surface->Cells.X + x;
					for (int32 k = Surface->CellStart[Cell]; k < Surface->CellStart[Cell + 1]; ++k)
					{
						const int32 t = Surface->CellTriangles[k];
						if (FMath::Abs(Surface->Over(t, Point)) > Best + 0.01f)
						{
							continue;
						}
						const FVector3f& A = Surface->At[Surface->Triangles[3 * t]];
						const FVector3f& B = Surface->At[Surface->Triangles[3 * t + 1]];
						const FVector3f& C = Surface->At[Surface->Triangles[3 * t + 2]];
						const FVector3f Off = Point - SomaFluidNearestOnTriangle(Point, A, B, C);
						const float Far = Off.Size();
						if (Far >= Best || Far < 1.e-4f || !IsOther(Off / Far) || FMath::Max3(Stands(A), Stands(B), Stands(C)) < 0.1f * Reach)
						{
							continue;
						}
						Best = Far;
						Out.Distance = Far;
						Out.Faces = Off / Far;
						Out.Going = Surface->Going + (Surface->Turning ^ (Point - Surface->Middle));
						Out.Solid = NumClouds + s;
						Out.Element = t;
						bFound = true;
					}
				}
			}
		}
	}
	for (const uint32 s : ShapesNear(Point))
	{
		const FShape& Shape = Shapes[s];
		if (!Shape.Bounds.IsInside(Point))
		{
			continue;
		}
		FVector3f Faces;
		const float Distance = OffShape(Shape, Point, Faces);
		if (Distance < Best && IsOther(Faces))
		{
			// (a little way up from where it is nearest, along the way those face, it is still there: a wall. Not so the edge of
			// a box that lies level with the floor.)
			bool bStands = true;
			for (int32 n = 0; n < NumHad && bStands; ++n)
			{
				FVector3f Away;
				bStands = OffShape(Shape, Point - Faces * Distance + Had[n]->Faces * (0.3f * Reach), Away) < 0.85f * 0.3f * Reach;
			}
			if (!bStands)
			{
				continue;
			}
			Best = Distance;
			Out.Distance = Distance;
			Out.Faces = Faces;
			Out.Going = Shape.Going + (Shape.Turning ^ (Point - Shape.Middle));
			Out.Solid = NumClouds + Surfaces.Num() + int32(s);
			Out.Element = INDEX_NONE;
			bFound = true;
		}
	}
	return bFound;
}

// ---- The liquid

/** How much a particle counts for at so far from another (the square of that, as a share of the reach). 1 at no distance, 0 at the reach. */
static FORCEINLINE float SomaFluidCounts(float FarSquared)
{
	const float K = FMath::Max(1.f - FarSquared, 0.f);
	return K * K * K;
}

/**
 * Of two that lie in reach of each other, how late the pair is kept where one of them has more round it than there is room for: drawn by
 * lot from their numbers, and the sooner the more the two count for each other. The same from either side.
 */
static constexpr int32 SomaFluidLots = 128;
static FORCEINLINE int32 SomaFluidLot(int32 One, int32 Other, float FarSquared)
{
	const uint32 Low = uint32(FMath::Min(One, Other)), High = uint32(FMath::Max(One, Other));
	uint32 Mixed = (Low * 0x9E3779B1u) ^ (High * 0x85EBCA77u + 0x27D4EB2Fu);
	Mixed ^= Mixed >> 15;
	Mixed *= 0x2C1B3C6Du;
	Mixed ^= Mixed >> 12;
	Mixed *= 0x297A2D39u;
	Mixed ^= Mixed >> 15;
	const float Drawn = (float(Mixed >> 9) + 0.5f) / 8388608.f, Late = Drawn / FMath::Max(SomaFluidCounts(FarSquared), 1.e-6f);
	// (an eighth of a doubling to a lot, from a thousandth on)
	return FMath::Clamp(int32(FMath::AsUInt(Late) >> 20) - ((127 - 10) << 3), 0, SomaFluidLots - 1);
}

/**
 * How much what lies next to a particle at a distance (squared, as a share of the reach) counts for as that side of it: in
 * what flows between the two (Presses), and in how hard they hold each other (Shears).
 */
static FORCEINLINE float SomaFluidSides(float FarSquared)
{
	return FMath::Max(1.f - FarSquared * FarSquared, 0.f);
}

/** The ways out from a particle, spread evenly all round it, along which it is looked whether anything lies next to it. */
struct FSomaFluidWays
{
	static constexpr int32 Num = 32;
	float X[Num], Y[Num], Z[Num];
	FSomaFluidWays()
	{
		for (int32 n = 0; n < Num; ++n)
		{
			const float Up = 1.f - (2.f * float(n) + 1.f) / float(Num), Out = FMath::Sqrt(1.f - Up * Up), Turn = 2.399963f * float(n);
			X[n] = Out * FMath::Cos(Turn);
			Y[n] = Out * FMath::Sin(Turn);
			Z[n] = Up;
		}
	}
};
static const FSomaFluidWays SomaFluidWays;

void FSomaFluidSolver::WaysForChip(FVector4f (&Out)[24])
{
	const float* const Each[3] = { SomaFluidWays.X, SomaFluidWays.Y, SomaFluidWays.Z };
	for (int32 n = 0; n < 24; ++n)
	{
		const float* Four = Each[n / 8] + 4 * (n % 8);
		Out[n] = FVector4f(Four[0], Four[1], Four[2], Four[3]);
	}
}

/**
 * A number as sixteen bits have it, and without so many of its last digits then. What holds for two particles over a step is
 * kept so on the chip, which goes through it dozens of times a step (PressWith and HoldWith in SomaFluidStep.usf), and what is
 * worked out here is to come to the same.
 */
static FORCEINLINE float SomaFluidShort(float Is, int32 Without = 0)
{
	return FMath::AsFloat((FMath::AsUInt(Is) + 0x1000u) & (~0u << (13 + Without)));
}

/** A symmetric 3 by 3 (told as xx, yy, zz, xy, xz, yz) times a vector. */
static FORCEINLINE FVector3f SomaFluidTimes(const float* By, const FVector3f& Of)
{
	return FVector3f(By[0] * Of.X + By[3] * Of.Y + By[4] * Of.Z, By[3] * Of.X + By[1] * Of.Y + By[5] * Of.Z, By[4] * Of.X + By[5] * Of.Y + By[2] * Of.Z);
}

/**
 * What holds a particle by so much whichever way (Own, more than nothing) and besides along lines (By: the sum of their squares, as xx, yy, zz, xy, xz, yz),
 * turned round. It goes by the powers of Own, none of which can be less than nothing. Where the lines hold some thousand times as hard as the rest does,
 * as between two of a thick liquid that are pressed together, the determinant of the two in one has lost all its digits: it came out at anything, less than nothing
 * as well, and what was mended with that flew apart.
 */
static FORCEINLINE void SomaFluidTurned(float Own, const float* By, float* Out)
{
	const float XX = By[0], YY = By[1], ZZ = By[2], XY = By[3], XZ = By[4], YZ = By[5];
	const float A = FMath::Max(YY * ZZ - YZ * YZ, 0.f), B = FMath::Max(XX * ZZ - XZ * XZ, 0.f), C = FMath::Max(XX * YY - XY * XY, 0.f);
	const float D = XZ * YZ - XY * ZZ, E = XY * YZ - XZ * YY, F = XY * XZ - XX * YZ;
	const float Over = 1.f / (Own * (Own * (Own + XX + YY + ZZ) + A + B + C) + FMath::Max(XX * A + XY * D + XZ * E, 0.f));
	Out[0] = (A + Own * (Own + YY + ZZ)) * Over;
	Out[1] = (B + Own * (Own + XX + ZZ)) * Over;
	Out[2] = (C + Own * (Own + XX + YY)) * Over;
	Out[3] = (D - Own * XY) * Over;
	Out[4] = (E - Own * XZ) * Over;
	Out[5] = (F - Own * YZ) * Over;
}

/**
 * The least of the three ways a thing is drawn out by, whichever way that is (xx, yy, zz, xy, xz, yz: the least of its three characteristic
 * numbers, by Cardano's formula, the angle in it replaced by a polynomial that is within a thousandth of it).
 */
static FORCEINLINE float SomaFluidLeast(const float* C)
{
	const float Mean = (C[0] + C[1] + C[2]) / 3.f, X = C[0] - Mean, Y = C[1] - Mean, Z = C[2] - Mean;
	const float Squares = (X * X + Y * Y + Z * Z + 2.f * (C[3] * C[3] + C[4] * C[4] + C[5] * C[5])) / 6.f;
	if (Squares < 1.e-12f)
	{
		return Mean;
	}
	const float Root = FMath::Sqrt(Squares), Det = X * (Y * Z - C[5] * C[5]) - C[3] * (C[3] * Z - C[5] * C[4]) + C[4] * (C[3] * C[5] - Y * C[4]);
	const float U = FMath::Sqrt(FMath::Clamp(0.5f - 0.25f * Det / (Squares * Root), 0.f, 1.f));
	return Mean - Root * (1.f + U * (1.1538f + U * (-0.2137f + U * (0.0775f + U * -0.0177f))));
}

/** What the strands are drawn out by (as xx, yy, zz, xy, xz, yz), after what lay along X, Y and Z has gone to where these three now are: F C F'. */
static FORCEINLINE void SomaFluidDraws(float (&C)[6], const FVector3f& X, const FVector3f& Y, const FVector3f& Z)
{
	const FVector3f A = X * C[0] + Y * C[3] + Z * C[4], B = X * C[3] + Y * C[1] + Z * C[5], D = X * C[4] + Y * C[5] + Z * C[2];
	C[0] = A.X * X.X + B.X * Y.X + D.X * Z.X;
	C[1] = A.Y * X.Y + B.Y * Y.Y + D.Y * Z.Y;
	C[2] = A.Z * X.Z + B.Z * Y.Z + D.Z * Z.Z;
	C[3] = A.X * X.Y + B.X * Y.Y + D.X * Z.Y;
	C[4] = A.X * X.Z + B.X * Y.Z + D.X * Z.Z;
	C[5] = A.Y * X.Z + B.Y * Y.Z + D.Y * Z.Z;
}

/** A symmetric 3 by 3 turned round, with a fiftieth of all of it more every way, so that it can be turned round whatever lies which way; and once more, so that next to nothing is changed by that where enough lies every way. */
static FORCEINLINE void SomaFluidTurnsBack(const float (&M)[6], float (&Back)[6])
{
	const float More = 0.02f * (M[0] + M[1] + M[2]) + 1.e-9f, XX = M[0] + More, YY = M[1] + More, ZZ = M[2] + More;
	const float A = YY * ZZ - M[5] * M[5], B = M[4] * M[5] - M[3] * ZZ, D = M[3] * M[5] - M[4] * YY, Over = 1.f / (XX * A + M[3] * B + M[4] * D);
	const float K[6] = { A * Over, (XX * ZZ - M[4] * M[4]) * Over, (XX * YY - M[3] * M[3]) * Over, B * Over, D * Over, (M[3] * M[4] - XX * M[5]) * Over };
	Back[0] = K[0] + More * (K[0] * K[0] + K[3] * K[3] + K[4] * K[4]);
	Back[1] = K[1] + More * (K[3] * K[3] + K[1] * K[1] + K[5] * K[5]);
	Back[2] = K[2] + More * (K[4] * K[4] + K[5] * K[5] + K[2] * K[2]);
	Back[3] = K[3] + More * (K[0] * K[3] + K[3] * K[1] + K[4] * K[5]);
	Back[4] = K[4] + More * (K[0] * K[4] + K[3] * K[5] + K[4] * K[2]);
	Back[5] = K[5] + More * (K[3] * K[4] + K[1] * K[5] + K[5] * K[2]);
}

/**
 * How much of what a particle feels round it is faced by a solid, for one that is so far from the solid's surface (X:
 * as a share of how far it feels), the solid taken as flat: as if the liquid went on behind that surface, each bit of it
 * counting for 1 - (r / reach)^4. Through: the sum of the ways to it (all of them straight at the solid); Lies: how much
 * of it there is; Straight: the sum of the squares of how straight at the solid each is. In particles, for a reach of
 * 1/0.6 of what a particle is wide.
 */
struct FSomaFluidWall
{
	float Through = 0.f, Lies = 0.f, Straight = 0.f;
	explicit FSomaFluidWall(float X)
	{
		constexpr float Cubed = 1.f / (0.6f * 0.6f * 0.6f);
		X = FMath::Clamp(X, 1.e-4f, 1.f);
		const float X2 = X * X, X3 = X2 * X, X7 = X3 * X3 * X;
		Through = UE_PI * Cubed * (4.f / 21.f - 0.8f * X2 + 2.f / 3.f * X3 - 2.f / 35.f * X7);
		Lies = UE_TWO_PI * Cubed * (4.f / 21.f - X / 3.f + X3 / 6.f - X7 / 42.f);
		Straight = UE_TWO_PI / 3.f * Cubed * (4.f / 21.f - X3 / 12.f + X3 * FMath::Loge(X) - 3.f / 28.f * X7);
	}
};
/** And how much there is all round a particle in the midst of the liquid. */
static constexpr float SomaFluidWhole = 11.f;
/** How far a slit between two solids that face each other gives way to pressure, as if so much of a particle's round were open to the air there; and how much it holds one that is moved along it (PressSets). */
static constexpr float SomaFluidSlitGives = 0.05f;
/**
 * What is wanting round one in the top layer of a level surface, to that side (FSomaFluidWall::Through, half a particle's
 * width under it), and what is wanting all round one of a thread of single particles.
 */
static constexpr float SomaFluidOpenSide = 1.985f, SomaFluidOpenRound = 9.26f;
/**
 * How wide the strip of a level surface is that joins two particles of it: 0.577 of how far apart they are (each has six
 * others round it, a particle's width off), told as a share of half the way round a thread of single particles.
 */
static constexpr float SomaFluidStripFlat = 0.326f;

static FORCEINLINE uint32 SomaFluidBucket(int32 X, int32 Y, int32 Z)
{
	return (uint32(X) * 73856093u) ^ (uint32(Y) * 19349663u) ^ (uint32(Z) * 83492791u);
}

int32 FSomaFluidSolver::Add(const FVector3f& Where, const FVector3f& Velocity, uint8 OfKind, float LeavesIn)
{
	if (At.Num() >= MostParticles)
	{
		return INDEX_NONE;
	}
	At.Add(Where);
	Going.Add(Velocity);
	Fastest = FMath::Max(Fastest, Velocity.Size());
	Kind.Add(OfKind);
	Thrown.Add(0);
	MarkedAt.Add(Where);
	Veins.Add(0);
	if (CutFrom.Num() > 0)
	{
		CutFrom.Add(FVector4f(ForceInitToZero));
	}
	Shows.Add(1.f);
	Dries.Add(0.f);
	Cold.Add(0.f);
	Stays.Add(0.f);
	Age.Add(-FMath::Max(LeavesIn, 0.f));
	Lain.Add(0.f);
	if (bKeepsStrands)
	{
		Strands.AddDefaulted();
		Ran.Add(Velocity);
	}
	Touches.AddDefaulted();
	AlsoTouches.AddDefaulted(MostWalls - 1);
	Rides.Add(0.f);
	RideOff.Add(FVector3f::ZeroVector);
	RideGoing.Add(FVector3f::ZeroVector);
	RideSolid.Add(INDEX_NONE);
	RideElement.Add(INDEX_NONE);
	Neighbours.Add(0);
	Sheared.Add(FVector3f::ZeroVector);
	Pressed.Add(0.f);
	PressGoes.Add(FVector3f::ZeroVector);
	PressedFirst.Add(0.f);
	PressGoesFirst.Add(FVector3f::ZeroVector);
	PressedLately.Add(0.f);
	PressedFirstLately.Add(0.f);
	Crowded.Add(1.f);
	FilmThick.Add(Spacing);
	LeansOn.Add(0);
	LeansFar.Add(1.e9f);
	DrawAt.Add(Where);
	DrawTurn.Add(FQuat4f::Identity);
	DrawSpread.Add(FVector3f::ZeroVector);
	return At.Num() - 1;
}

void FSomaFluidSolver::SetCutFrom(int32 Index, const FVector4f& Where)
{
	if (At.IsValidIndex(Index))
	{
		CutFrom.SetNumZeroed(At.Num());
		CutFrom[Index] = Where;
	}
}

float FSomaFluidSolver::ThickOf(int32 Index) const
{
	const float Own = StuffOf(Index).Viscosity;
	const uint8 Coldness = ColdnessOf(Index);
	return Coldness == 0 ? Own : Own * FMath::Pow(FMath::Max(Coldest / FMath::Max(Own, 1.e-6f), 1.f), float(Coldness) / 255.f);
}

void FSomaFluidSolver::Sets(int32 Index, float For)
{
	Stays[Index] = FMath::Max(For, 0.f);
	if (For > 0.f)
	{
		Going[Index] = FVector3f::ZeroVector;
		if (Sheared.IsValidIndex(Index))
		{
			Sheared[Index] = FVector3f::ZeroVector;
		}
		if (Strands.IsValidIndex(Index))
		{
			Strands[Index].LetsGo();
		}
	}
}

void FSomaFluidSolver::Remove(int32 Index)
{
	if (!At.IsValidIndex(Index))
	{
		return;
	}
	At.RemoveAtSwap(Index, EAllowShrinking::No);
	Going.RemoveAtSwap(Index, EAllowShrinking::No);
	Kind.RemoveAtSwap(Index, EAllowShrinking::No);
	Thrown.RemoveAtSwap(Index, EAllowShrinking::No);
	MarkedAt.RemoveAtSwap(Index, EAllowShrinking::No);
	Veins.RemoveAtSwap(Index, EAllowShrinking::No);
	if (CutFrom.Num() > 0)
	{
		CutFrom.RemoveAtSwap(Index, EAllowShrinking::No);
	}
	Shows.RemoveAtSwap(Index, EAllowShrinking::No);
	Dries.RemoveAtSwap(Index, EAllowShrinking::No);
	Cold.RemoveAtSwap(Index, EAllowShrinking::No);
	Stays.RemoveAtSwap(Index, EAllowShrinking::No);
	Age.RemoveAtSwap(Index, EAllowShrinking::No);
	Lain.RemoveAtSwap(Index, EAllowShrinking::No);
	if (bKeepsStrands)
	{
		Strands.RemoveAtSwap(Index, EAllowShrinking::No);
		Ran.RemoveAtSwap(Index, EAllowShrinking::No);
	}
	Touches.RemoveAtSwap(Index, EAllowShrinking::No);
	for (int32 n = 1; n < MostWalls; ++n)
	{
		AlsoTouches[(MostWalls - 1) * Index + n - 1] = AlsoTouches[AlsoTouches.Num() - MostWalls + n];
	}
	AlsoTouches.SetNum(AlsoTouches.Num() - (MostWalls - 1), EAllowShrinking::No);
	Rides.RemoveAtSwap(Index, EAllowShrinking::No);
	RideOff.RemoveAtSwap(Index, EAllowShrinking::No);
	RideGoing.RemoveAtSwap(Index, EAllowShrinking::No);
	RideSolid.RemoveAtSwap(Index, EAllowShrinking::No);
	RideElement.RemoveAtSwap(Index, EAllowShrinking::No);
	Neighbours.RemoveAtSwap(Index, EAllowShrinking::No);
	// (kept only while there is one for every particle: else it is begun afresh in the next step)
	if (Sheared.Num() == At.Num() + 1)
	{
		Sheared.RemoveAtSwap(Index, EAllowShrinking::No);
	}
	else
	{
		Sheared.Reset();
	}
	const auto Drops = [this, Index](auto& Each)
	{
		if (Each.Num() == At.Num() + 1)
		{
			Each.RemoveAtSwap(Index, EAllowShrinking::No);
		}
		else
		{
			Each.Reset();
		}
	};
	Drops(Pressed);
	Drops(PressGoes);
	Drops(PressedFirst);
	Drops(PressGoesFirst);
	Drops(PressedLately);
	Drops(PressedFirstLately);
	Drops(Crowded);
	Drops(LeansOn);
	Drops(LeansFar);
	if (FilmThick.Num() == At.Num() + 1)
	{
		FilmThick.RemoveAtSwap(Index, EAllowShrinking::No);
	}
	else
	{
		FilmThick.Reset();
	}
	DrawAt.RemoveAtSwap(Index, EAllowShrinking::No);
	DrawTurn.RemoveAtSwap(Index, EAllowShrinking::No);
	DrawSpread.RemoveAtSwap(Index, EAllowShrinking::No);
	// (what was found of each one's neighbours goes by the old numbers: it is found afresh in the next step)
	NearNum.Reset();
}

void FSomaFluidSolver::Gives(TConstArrayView<int32> Which, FSomaFluidSolver& To, const FVector3f& By, bool bToStep)
{
	const int32 Count = Num(), Had = To.Num();
	if (Which.Num() == 0 || &To == this)
	{
		return;
	}
	// (every list that Add gives a place and Remove takes one from; of those that are kept only while there is one for every particle,
	// one that is not there stays away: it is begun afresh in the next step)
	const auto Moves = [Count, Had, Which](auto& From, auto& Into, const auto& Without)
	{
		const bool bHas = From.Num() == Count;
		if (Into.Num() == Had)
		{
			Into.Reserve(Had + Which.Num());
			for (const int32 i : Which)
			{
				Into.Add(bHas ? From[i] : Without);
			}
		}
		else
		{
			Into.Reset();
		}
		if (!bHas)
		{
			From.Reset();
			return;
		}
		for (int32 n = Which.Num() - 1; n >= 0; --n)
		{
			From.RemoveAtSwap(Which[n], EAllowShrinking::No);
		}
	};
	// (a pressure is told by what it does within a step: there, by one as long as the others' was)
	const float Longer = Had > 0 && To.PressedFor > 0.f && PressedFor > 0.f ? To.PressedFor / PressedFor : 1.f;
	To.PressedFor = Had > 0 && To.PressedFor > 0.f ? To.PressedFor : PressedFor;
	const FVector3f None = FVector3f::ZeroVector;
	Moves(At, To.At, None);
	Moves(Going, To.Going, None);
	Moves(Kind, To.Kind, uint8(0));
	Moves(Thrown, To.Thrown, uint8(0));
	Moves(MarkedAt, To.MarkedAt, None);
	Moves(Veins, To.Veins, uint16(0));
	if (CutFrom.Num() > 0 || To.CutFrom.Num() > 0)
	{
		To.CutFrom.SetNumZeroed(Had);
		Moves(CutFrom, To.CutFrom, FVector4f(ForceInitToZero));
	}
	Moves(Shows, To.Shows, 1.f);
	Moves(Dries, To.Dries, 0.f);
	Moves(Cold, To.Cold, 0.f);
	Moves(Stays, To.Stays, 0.f);
	Moves(Age, To.Age, 0.f);
	Moves(Lain, To.Lain, 0.f);
	Moves(Rides, To.Rides, 0.f);
	Moves(RideOff, To.RideOff, None);
	Moves(RideGoing, To.RideGoing, None);
	Moves(RideSolid, To.RideSolid, int32(INDEX_NONE));
	Moves(RideElement, To.RideElement, int32(INDEX_NONE));
	Moves(Neighbours, To.Neighbours, uint8(0));
	Moves(Sheared, To.Sheared, None);
	Moves(Pressed, To.Pressed, 0.f);
	Moves(PressGoes, To.PressGoes, None);
	Moves(PressedFirst, To.PressedFirst, 0.f);
	Moves(PressGoesFirst, To.PressGoesFirst, None);
	Moves(PressedLately, To.PressedLately, 0.f);
	Moves(PressedFirstLately, To.PressedFirstLately, 0.f);
	Moves(Crowded, To.Crowded, 1.f);
	Moves(FilmThick, To.FilmThick, Spacing);
	Moves(LeansOn, To.LeansOn, int32(0));
	Moves(LeansFar, To.LeansFar, 1.e9f);
	Moves(DrawAt, To.DrawAt, None);
	Moves(DrawTurn, To.DrawTurn, FQuat4f::Identity);
	Moves(DrawSpread, To.DrawSpread, None);
	// (how the strands in it are drawn out, which is kept as long as any of a solver's liquids springs back)
	const float Paces = Had > 0 && To.StepWas > 0.f && StepWas > 0.f ? StepWas / To.StepWas : 1.f;
	To.StepWas = Had > 0 && To.StepWas > 0.f ? To.StepWas : StepWas;
	To.bKeepsStrands = Had > 0 ? To.bKeepsStrands : bKeepsStrands;
	if (To.bKeepsStrands)
	{
		Moves(Strands, To.Strands, FStrands());
		Moves(Ran, To.Ran, None);
		for (int32 i = Had; i < To.Num(); ++i)
		{
			To.Ran[i] = bKeepsStrands ? To.Ran[i] * Paces : To.Going[i];
		}
	}
	else if (bKeepsStrands)
	{
		for (int32 n = Which.Num() - 1; n >= 0; --n)
		{
			Strands.RemoveAtSwap(Which[n], EAllowShrinking::No);
			Ran.RemoveAtSwap(Which[n], EAllowShrinking::No);
		}
	}
	// (what they touched is known by numbers that the next solids do not have)
	FSomaFluidTouch Not;
	Not.Element = FSomaFluidTouch::NotLookedFor;
	To.Touches.SetNum(Had, EAllowShrinking::No);
	To.AlsoTouches.SetNum((MostWalls - 1) * Had, EAllowShrinking::No);
	for (const int32 i : Which)
	{
		To.Touches.Add(bToStep ? Not : Touches[i]);
		for (int32 k = 1; k < MostWalls; ++k)
		{
			To.AlsoTouches.Add(bToStep ? FSomaFluidTouch() : AlsoTouches[(MostWalls - 1) * i + k - 1]);
		}
	}
	for (int32 n = Which.Num() - 1; n >= 0; --n)
	{
		Touches.RemoveAtSwap(Which[n], EAllowShrinking::No);
		for (int32 k = 1; k < MostWalls; ++k)
		{
			AlsoTouches[(MostWalls - 1) * Which[n] + k - 1] = AlsoTouches[AlsoTouches.Num() - MostWalls + k];
		}
		AlsoTouches.SetNum(AlsoTouches.Num() - (MostWalls - 1), EAllowShrinking::No);
	}
	for (int32 i = Had; i < To.Num(); ++i)
	{
		To.RideSolid[i] = To.RideElement[i] = INDEX_NONE;
		To.At[i] += By;
		To.DrawAt[i] += By;
		To.MarkedAt[i] += By;
		To.Fastest = FMath::Max(To.Fastest, To.Going[i].Size());
	}
	const auto Lasts = [Had, Longer](auto& Each)
	{
		for (int32 i = Had; i < Each.Num() && Longer != 1.f; ++i)
		{
			Each[i] *= Longer;
		}
	};
	Lasts(To.Pressed);
	Lasts(To.PressedFirst);
	Lasts(To.PressedLately);
	Lasts(To.PressedFirstLately);
	NearNum.Reset();
	To.NearNum.Reset();
}

void FSomaFluidSolver::Empty()
{
	ChipRun.Reset();
	At.Reset();
	Going.Reset();
	Kind.Reset();
	Thrown.Reset();
	MarkedAt.Reset();
	Veins.Reset();
	CutFrom.Reset();
	Shows.Reset();
	Dries.Reset();
	Cold.Reset();
	Stays.Reset();
	Age.Reset();
	Lain.Reset();
	Strands.Reset();
	Ran.Reset();
	Touches.Reset();
	AlsoTouches.Reset();
	Rides.Reset();
	RideOff.Reset();
	RideGoing.Reset();
	RideSolid.Reset();
	RideElement.Reset();
	RodeClouds.Reset();
	RodeFrom.Reset();
	Neighbours.Reset();
	Sheared.Reset();
	Pressed.Reset();
	PressGoes.Reset();
	PressedFirst.Reset();
	PressGoesFirst.Reset();
	PressedLately.Reset();
	PressedFirstLately.Reset();
	Crowded.Reset();
	FilmThick.Reset();
	LeansOn.Reset();
	LeansFar.Reset();
	PushOf.Reset();
	DrawAt.Reset();
	DrawTurn.Reset();
	DrawSpread.Reset();
	NearNum.Reset();
}

void FSomaFluidSolver::AsIn(const FSomaFluidSolver& Other)
{
	Spacing = Other.Spacing;
	Gravity = Other.Gravity;
	Stuffs = Other.Stuffs;
	StrandsShut = Other.StrandsShut;
	Rubs = Other.Rubs;
	TopSpeed = Other.TopSpeed;
	ChipCell = Other.ChipCell;
	ChipLooks = Other.ChipLooks;
	ChipSeen = Other.ChipSeen;
	bChipEvenLayers = Other.bChipEvenLayers;
}

float FSomaFluidSolver::VolumeOfAll() const
{
	return Volume() * float(Num());
}

FBox3f FSomaFluidSolver::Bounds() const
{
	FBox3f Box(ForceInit);
	for (const FVector3f& Point : At)
	{
		Box += Point;
	}
	return Box;
}

/** A cell of the grid the particles are bucketed by, as one number: for telling apart the cells that share a bucket. */
static FORCEINLINE uint64 SomaFluidCell(int32 X, int32 Y, int32 Z)
{
	return uint64(uint32(X) & 0x1FFFFFu) | (uint64(uint32(Y) & 0x1FFFFFu) << 21) | (uint64(uint32(Z) & 0x1FFFFFu) << 42);
}

void FSomaFluidSolver::Bucketed(const TArray<FVector3f>& Where)
{
	const int32 Count = Where.Num();
	const float Over = 1.f / Reach();
	const int32 Buckets = int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Count, 1024))));
	const uint32 Mask = uint32(Buckets - 1);
	BucketOf.SetNumUninitialized(Count, EAllowShrinking::No);
	BucketStart.Init(0, Buckets + 1);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector3f& P = Where[i];
		const int32 Bucket = int32(SomaFluidBucket(FMath::FloorToInt32(P.X * Over), FMath::FloorToInt32(P.Y * Over), FMath::FloorToInt32(P.Z * Over)) & Mask);
		BucketOf[i] = Bucket;
		++BucketStart[Bucket + 1];
	}
	for (int32 b = 0; b < Buckets; ++b)
	{
		BucketStart[b + 1] += BucketStart[b];
	}
	Sorted.SetNumUninitialized(Count, EAllowShrinking::No);
	Cursor.SetNumUninitialized(Buckets, EAllowShrinking::No);
	FMemory::Memcpy(Cursor.GetData(), BucketStart.GetData(), sizeof(int32) * Buckets);
	for (int32 i = 0; i < Count; ++i)
	{
		Sorted[Cursor[BucketOf[i]]++] = i;
	}
}

void FSomaFluidSolver::FindNeighbours()
{
	const int32 Count = Num();
	const float Far = Reach(), Over = 1.f / Far;
	Bucketed(Next);
	const uint32 Mask = uint32(BucketStart.Num() - 2);
	Near.SetNumUninitialized(Count * MostNear, EAllowShrinking::No);
	NearNum.SetNumUninitialized(Count, EAllowShrinking::No);
	// The particles as their buckets have them, side by side: where each is and which cell it is in. What
	// is looked through for a particle's neighbours then lies together in memory. (Two of the cells round a particle
	// can share a bucket: a particle is taken with its own cell only, so none is taken twice.)
	NearAt.SetNumUninitialized(Count, EAllowShrinking::No);
	NearCell.SetNumUninitialized(Count, EAllowShrinking::No);
	ParallelFor(TEXT("SomaFluidNeighboursSorted"), Count, 4096, [this, Over](int32 k)
	{
		const int32 j = Sorted[k];
		const FVector3f P = Next[j];
		NearAt[k] = P;
		NearCell[k] = SomaFluidCell(FMath::FloorToInt32(P.X * Over), FMath::FloorToInt32(P.Y * Over), FMath::FloorToInt32(P.Z * Over));
	});
	// Two are next to each other for both or for neither. (Kept as they came, one could push another and not be pushed back: a jet
	// that struck threw some of itself off at any speed; and the equations for the evening out of speeds, which are
	// solved as ones that are the same from either side, were not.) Of more than are kept (where a stream strikes, or what is thrown
	// lands, liquid can lie that close) lots are drawn for the pairs, the same from either side, and as many are kept as there is room for.
	// (The nearest were kept, until 2026-12-24. Where hundreds lie in reach, whom one has nearest seldom has it among its own nearest: of
	// liquid that was crushed on a floor thousands were left with no other next to them, nothing held those, and they went through each other
	// down to a point, and out of it at up to 580 m/s. By lot, two crowded ones agree on nearly all that either keeps.)
	NearReach.SetNumUninitialized(Count, EAllowShrinking::No);
	NearWays.SetNumUninitialized(Count, EAllowShrinking::No);
	std::atomic<bool> bFull{ false };
	// (by the numbers that they have on the chip, so that both draw the same)
	const int32* const Places = PlaceOf.Num() == Count ? PlaceOf.GetData() : nullptr;
	const auto LotOf = [Places, OverSquared = Over * Over](int32 One, int32 Other, float Squared)
	{
		return SomaFluidLot(Places ? Places[One] : One, Places ? Places[Other] : Other, Squared * OverSquared);
	};
	ParallelFor(TEXT("SomaFluidNeighbours"), Count, 512, [this, Far, Over, Mask, &LotOf, &bFull](int32 i)
	{
		const FVector3f P = Next[i];
		const int32 X = FMath::FloorToInt32(P.X * Over), Y = FMath::FloorToInt32(P.Y * Over), Z = FMath::FloorToInt32(P.Z * Over);
		int32* Mine = &Near[i * MostNear];
		const auto Each = [&](auto&& Does)
		{
			for (int32 z = Z - 1; z <= Z + 1; ++z)
			{
				for (int32 y = Y - 1; y <= Y + 1; ++y)
				{
					for (int32 x = X - 1; x <= X + 1; ++x)
					{
						const uint64 Cell = SomaFluidCell(x, y, z);
						const uint32 Bucket = SomaFluidBucket(x, y, z) & Mask;
						for (int32 k = BucketStart[Bucket]; k < BucketStart[Bucket + 1]; ++k)
						{
							if (NearCell[k] == Cell && Sorted[k] != i)
							{
								if (const float Squared = FVector3f::DistSquared(P, NearAt[k]); Squared < Far * Far)
								{
									Does(Sorted[k], Squared);
								}
							}
						}
					}
				}
			}
		};
		int32 Found = 0;
		Each([&](int32 j, float) { if (Found < MostNear) { Mine[Found] = j; } ++Found; });
		NearReach[i] = float(SomaFluidLots);
		NearWays[i] = 0;
		if (Found > MostNear)
		{
			int32 In[SomaFluidLots];
			FMemory::Memzero(In, sizeof(In));
			// (and which ways out of it any of them stands in: it is asked of all of them whether a crowded one lies at the surface, not only
			// of those it keeps)
			uint32 Ways = 0;
			Each([&](int32 j, float Squared)
			{
				++In[LotOf(i, j, Squared)];
				if (const float Length = FMath::Sqrt(Squared); Length * Over <= 0.9f && Length > 1.e-4f)
				{
					const FVector3f Way = (Next[j] - P) / Length;
					for (int32 n = 0; n < FSomaFluidWays::Num; ++n)
					{
						Ways |= Way.X * SomaFluidWays.X[n] + Way.Y * SomaFluidWays.Y[n] + Way.Z * SomaFluidWays.Z[n] >= 0.819f ? 1u << n : 0u;
					}
				}
			});
			NearWays[i] = Ways;
			int32 Under = 0, Has = 0;
			while (Under < SomaFluidLots && Has + In[Under] <= MostNear)
			{
				Has += In[Under++];
			}
			Found = 0;
			Each([&](int32 j, float Squared) { if (LotOf(i, j, Squared) < Under) { Mine[Found++] = j; } });
			std::sort(Mine, Mine + Found);
			NearReach[i] = float(Under);
			bFull.store(true, std::memory_order_relaxed);
		}
		NearNum[i] = uint8(Found);
	});
	if (bFull.load(std::memory_order_relaxed))
	{
		ParallelFor(TEXT("SomaFluidNeighboursBoth"), Count, 1024, [this, &LotOf](int32 i)
		{
			int32* Mine = &Near[i * MostNear];
			int32 Kept = 0;
			for (int32 n = 0; n < NearNum[i]; ++n)
			{
				if (NearReach[Mine[n]] >= float(SomaFluidLots) || float(LotOf(i, Mine[n], FVector3f::DistSquared(Next[i], Next[Mine[n]]))) < NearReach[Mine[n]])
				{
					Mine[Kept++] = Mine[n];
				}
			}
			NearNum[i] = uint8(Kept);
		});
	}
}

void FSomaFluidSolver::Rests()
{
	if (RestFor != Spacing)
	{
		// (its own count and that of the others in reach, set out a spacing apart)
		const float OverSquared = FMath::Square(1.f / Reach());
		RestFor = Spacing;
		RestCrowd = 0.f;
		for (int32 z = -2; z <= 2; ++z)
		{
			for (int32 y = -2; y <= 2; ++y)
			{
				for (int32 x = -2; x <= 2; ++x)
				{
					RestCrowd += SomaFluidCounts(float(x * x + y * y + z * z) * Spacing * Spacing * OverSquared);
				}
			}
		}
	}
}

void FSomaFluidSolver::LooksRound(int32 Index, const FVector3f& Where, const FSomaFluidSolids& Solids)
{
	FSomaFluidTouch* Mine = &AlsoTouches[(MostWalls - 1) * Index];
	const FSomaFluidTouch* Had[MostWalls] = { &Touches[Index], nullptr, nullptr };
	bool bMore = Touches[Index].Solid != INDEX_NONE && Touches[Index].bMore;
	for (int32 n = 0; n < MostWalls - 1; ++n)
	{
		Mine[n] = FSomaFluidTouch();
		bMore = bMore && Solids.Another(Where, Reach(), Had, n + 1, Mine[n]);
		Had[n + 1] = &Mine[n];
	}
}

FSomaFluidSolver::FWalls FSomaFluidSolver::WallsOf(int32 Index) const
{
	FWalls Walls;
	const float Far = Reach(), Over = 1.f / Far;
	const FSomaFluidTouch& One = Touches[Index];
	if (One.Solid == INDEX_NONE || One.Distance >= Far)
	{
		return Walls;
	}
	Walls.Num = 1;
	Walls.Is[0] = &One;
	for (int32 n = 0; n < MostWalls - 1; ++n)
	{
		if (const FSomaFluidTouch& Each = AlsoTouches[(MostWalls - 1) * Index + n]; Each.Solid != INDEX_NONE && Each.Distance < Far)
		{
			Walls.Is[Walls.Num++] = &Each;
		}
	}
	if (Walls.Num > 1)
	{
		// (Each is told as if the liquid went on behind a flat surface: half of all round, for one that is right at it. Behind
		// two that stand square to each other lies three quarters of all round, not all of it: what is behind both is as
		// much of the one's as the other is of all round, by how far round they face from each other; and less of it the
		// further off they are, for the edge where they meet is further than either.)
		float Off[MostWalls], Of[MostWalls];
		for (int32 n = 0; n < Walls.Num; ++n)
		{
			Off[n] = FMath::Max(Walls.Is[n]->Distance, 0.f) * Over;
			Of[n] = FSomaFluidWall(Off[n]).Lies / SomaFluidWhole;
		}
		for (int32 n = 0; n < Walls.Num; ++n)
		{
			for (int32 m = n + 1; m < Walls.Num; ++m)
			{
				const float Turned = FMath::Clamp(Walls.Is[n]->Faces | Walls.Is[m]->Faces, -1.f, 1.f);
				const float Shared = FMath::Max((0.5f + (Turned + Turned * Turned * Turned / 6.f) / UE_PI) * (1.f - 0.5f * (Off[n] + Off[m])), 0.f);
				Walls.Counts[n] -= Shared * Of[m];
				Walls.Counts[m] -= Shared * Of[n];
			}
		}
	}
	return Walls;
}

void FSomaFluidSolver::GetPressures(float& OutLowest, float& OutHighest) const
{
	OutLowest = OutHighest = 0.f;
	for (int32 i = 0; i < Pressed.Num(); ++i)
	{
		const float Each = Pressed[i] + (PressedFirst.IsValidIndex(i) ? PressedFirst[i] : 0.f);
		OutLowest = FMath::Min(OutLowest, Each);
		OutHighest = FMath::Max(OutHighest, Each);
	}
	OutLowest /= FMath::Max(PressedFor, 1.e-6f);
	OutHighest /= FMath::Max(PressedFor, 1.e-6f);
}

void FSomaFluidSolver::SortsByPlace()
{
	// By the cell each is in, the cells in Morton's order: those next to each other in space are then next to each other in
	// memory, nearly all of them. (In the order they came in, each of the chip's cores had to fetch what lies round a particle
	// from all over: with twenty thousand of them the rounds of the pressure took twice as long.) By ten bits at a time.
	const int32 Count = Num();
	const float Over = 1.f / Reach();
	const auto Spread = [](uint32 V)
	{
		V &= 1023u;
		V = (V | (V << 16)) & 0x030000FFu;
		V = (V | (V << 8)) & 0x0300F00Fu;
		V = (V | (V << 4)) & 0x030C30C3u;
		return (V | (V << 2)) & 0x09249249u;
	};
	PlaceKeys.SetNumUninitialized(2 * Count, EAllowShrinking::No);
	ByPlace.SetNumUninitialized(Count, EAllowShrinking::No);
	uint64* From = PlaceKeys.GetData();
	uint64* To = From + Count;
	uint32 Starts[3][1024] = {};
	for (int32 i = 0; i < Count; ++i)
	{
		const uint32 Key = Spread(uint32(FMath::FloorToInt32(At[i].X * Over))) | (Spread(uint32(FMath::FloorToInt32(At[i].Y * Over))) << 1) | (Spread(uint32(FMath::FloorToInt32(At[i].Z * Over))) << 2);
		From[i] = (uint64(Key) << 32) | uint32(i);
		++Starts[0][Key & 1023u];
		++Starts[1][(Key >> 10) & 1023u];
		++Starts[2][Key >> 20];
	}
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		uint32 Sum = 0;
		for (uint32& Start : Starts[Pass])
		{
			const uint32 Has = Start;
			Start = Sum;
			Sum += Has;
		}
		const int32 Lower = 32 + 10 * Pass;
		for (int32 i = 0; i < Count; ++i)
		{
			To[Starts[Pass][(From[i] >> Lower) & 1023u]++] = From[i];
		}
		Swap(From, To);
	}
	for (int32 k = 0; k < Count; ++k)
	{
		ByPlace[k] = int32(uint32(From[k]));
	}
	PlaceOf.SetNumUninitialized(Count, EAllowShrinking::No);
	for (int32 k = 0; k < Count; ++k)
	{
		PlaceOf[ByPlace[k]] = k;
	}
}

template <typename MakesType, typename GoesType>
int32 FSomaFluidSolver::Evens(int32 Most, float Enough, float LetRest, float Least, bool& bOutSteady, const MakesType& Makes, const GoesType& Goes) const
{
	// (in the form of Chronopoulos and Gear, which goes over the particles twice a round and needs one sum over all of them)
	// How far a round goes, and how much of the last one's way it keeps, is one number for all the liquid there is. That finds the answer in
	// the fewest rounds, as long as there is one. The pressure in a lump of liquid that is shut in on every side has none: one as high as you like
	// does no more there than none at all, so the rounds go further and further to look for what would answer whatever presses on it, and
	// take all the rest along. Four drops inside a step of a staircase threw all the liquid of a level about at the most that any of it goes.
	// It shows before that in how little comes of a round's way for its length. From there on they go in steps that are fixed
	// beforehand, whatever is left (Chebyshev's, for all of which the equations make between a hundredth and twice of each particle's own
	// share: more than twice they never do, for that share is never less than its neighbours' together). Each place then comes right by
	// itself, a little more slowly, and what is shut in gets no further than so many small steps take it.
	struct FSums
	{
		double Has = 0.0, Made = 0.0;
		float Left = 0.f;
	};
	const int32 Count = Num();
	TArray<int32> Patches;
	TArray<FSums> Sums;
	Patches.SetNumUninitialized(FMath::DivideAndRoundUp(Count, PatchOf));
	for (int32 p = 0; p < Patches.Num(); ++p)
	{
		Patches[p] = p;
	}
	double HadWas = 1.0, GoWas = 1.0, Long = 0.0;
	int32 Steady = 0;
	bOutSteady = false;
	for (int32 Round = 0; Round < Most; ++Round)
	{
		Sums.SetNumUninitialized(Patches.Num(), EAllowShrinking::No);
		ParallelFor(TEXT("SomaFluidMakes"), Patches.Num(), 4, [this, &Patches, &Sums, &Makes, Count](int32 p)
		{
			FSums Sum;
			for (int32 k = Patches[p] * PatchOf, End = FMath::Min(k + PatchOf, Count); k < End; ++k)
			{
				Makes(ByPlace[k], Sum.Has, Sum.Made, Sum.Left);
			}
			Sums[p] = Sum;
		});
		FSums All;
		for (const FSums& Sum : Sums)
		{
			All.Has += Sum.Has;
			All.Made += Sum.Made;
			All.Left = FMath::Max(All.Left, Sum.Left);
		}
		double Keeps = Round == 0 ? 0.0 : All.Has / HadWas;
		const double Under = All.Made - Keeps * All.Has / GoWas;
		// (how long the way is, squared, against what is left alone)
		Long = 1.0 + Keeps * Long;
		Steady += Steady > 0 || (Least > 0.f && Under < double(Least) * Long * All.Has) ? 1 : 0;
		if (!(All.Left > Enough && All.Has > 1.e-20 && (Under > 1.e-20 || Steady > 0)))
		{
			return Round;
		}
		// (what was left before this round says whether a patch rests after it. In the first two, what has to be mended next to
		// a patch has not told in it yet)
		double Go = All.Has / Under;
		if (Steady > 0)
		{
			bOutSteady = true;
			Keeps = Steady > 1 ? (Steady > 2 ? 0.25 : 0.5) * FMath::Square(0.995 * GoWas) : 0.0;
			Go = 1.0 / (1.005 - Keeps / GoWas);
		}
		const float Resting = Round >= RestsFrom ? LetRest : -1.f;
		ParallelFor(TEXT("SomaFluidGoes"), Patches.Num(), 4, [this, &Patches, &Sums, &Goes, Count, Go, Keeps, Resting](int32 p)
		{
			const bool bRests = Sums[p].Left <= Resting;
			for (int32 k = Patches[p] * PatchOf, End = FMath::Min(k + PatchOf, Count); k < End; ++k)
			{
				Goes(ByPlace[k], float(Go), float(Keeps), bRests);
			}
		});
		int32 Stay = 0;
		for (int32 p = 0; p < Patches.Num(); ++p)
		{
			if (Sums[p].Left > Resting)
			{
				Patches[Stay++] = Patches[p];
			}
		}
		Patches.SetNum(Stay, EAllowShrinking::No);
		HadWas = All.Has;
		GoWas = Go;
	}
	return Most;
}

void FSomaFluidSolver::FindAirWays()
{
	// For each particle: how many of FSomaFluidWays::Num (32) directions lead out of the liquid. A direction is closed if a neighbour lies within about
	// 40 degrees of it, or if a solid faces it. All others are open.
	// A particle in a level surface has 4 to 5 open directions. A particle deep in the liquid has none, or one or two where there is a gap between its
	// neighbours. The second number tells the two apart: it is 0 for a share of open directions under a tenth and 1 from a fifth on. Solids close
	// directions that would be open without them: a particle at the top of a vessel two particles wide has only 3.5 open ones. The share is therefore
	// taken of the directions that the solids leave free.
	const int32 Count = Num();
	const float OverFar = 1.f / Reach();
	AirWays.SetNumUninitialized(Count, EAllowShrinking::No);
	PressWall.SetNumUninitialized(MostWalls * Count, EAllowShrinking::No);
	ParallelFor(TEXT("SomaFluidAirWays"), Count, 512, [this, OverFar](int32 i)
	{
		// (how far each direction is closed, 0 to 1: by anything, and by the solids alone)
		constexpr int32 NumWays = FSomaFluidWays::Num;
		float Shut[NumWays], ShutBySolid[NumWays];
		for (int32 n = 0; n < NumWays; ++n)
		{
			Shut[n] = (NearWays[i] >> n) & 1 ? 1.f : 0.f;
			ShutBySolid[n] = 0.f;
		}
		const FVector3f P = Next[i];
		const int32* Others = &Near[i * MostNear];
		const FWalls Walls = WallsOf(i);
		// (how far another particle lies between this one and each of the solids)
		float Between[MostWalls] = { 0.f, 0.f, 0.f };
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const FVector3f Off = Next[Others[k]] - P;
			const float Length = FMath::Max(Off.Size(), 1.e-4f), Near01 = FMath::Clamp((1.f - Length * OverFar) * 10.f, 0.f, 1.f);
			const FVector3f Way = Off / Length;
			for (int32 n = 0; n < NumWays; ++n)
			{
				const float Along = Way.X * SomaFluidWays.X[n] + Way.Y * SomaFluidWays.Y[n] + Way.Z * SomaFluidWays.Z[n];
				Shut[n] = FMath::Max(Shut[n], FMath::Clamp((Along - 0.574f) * 4.08f, 0.f, 1.f) * Near01);
			}
			for (int32 w = 0; w < Walls.Num; ++w)
			{
				Between[w] = FMath::Max(Between[w], FMath::Clamp((-(Way | Walls.Is[w]->Faces) - 0.574f) * 4.08f, 0.f, 1.f));
			}
		}
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			constexpr float Touching = 0.3f;
			// (what a solid has gone over, or what was put into one, is taken to lie at its surface, where this very step puts it. Taken to be as
			// deep in it as it is, a lump of drops that lay more than a centimetre deep was shut in on every side: Evens)
			const float Truly = FMath::Max(Touch.Distance, 0.f) * OverFar;
			const float Taken = Truly <= Touching ? Truly : Touching + (Truly - Touching) * FMath::Max(Between[w], FMath::SmoothStep(0.6f, 0.85f, Truly));
			PressWall[MostWalls * i + w] = Taken;
			for (int32 n = 0; n < NumWays; ++n)
			{
				const float Into = -(Touch.Faces.X * SomaFluidWays.X[n] + Touch.Faces.Y * SomaFluidWays.Y[n] + Touch.Faces.Z * SomaFluidWays.Z[n]);
				ShutBySolid[n] = FMath::Max(ShutBySolid[n], FMath::Clamp((Into - Taken) * 6.67f, 0.f, 1.f));
			}
		}
		float Out = 0.f, Free = 0.f;
		for (int32 n = 0; n < NumWays; ++n)
		{
			Out += 1.f - FMath::Max(Shut[n], ShutBySolid[n]);
			Free += 1.f - ShutBySolid[n];
		}
		// (at least 4: between solids that leave fewer directions free, a single open one would count as a surface)
		AirWays[i] = FVector2f(Out, FMath::SmoothStep(0.1f, 0.2f, Out / FMath::Max(Free, 4.f)));
	});
}

void FSomaFluidSolver::PressSets(float Dt)
{
	// A liquid keeps its volume whatever is done to it: as much flows out of any bit of it as flows in. What sees to
	// that is its pressure. It is higher where the liquid would be pressed together, and lower than the air's where the
	// liquid would be drawn apart, for no air can get in to fill the gap: so what sinks draws the rest after it, and what
	// hangs under something cannot leave it but by flowing along it to where it hangs lowest.
	// Each particle is taken to have the liquid next to it on every side, and what flows between two of them goes at the
	// mean of their speeds: so much through each side (With: the nearer the more). The pressure is what makes what flows
	// through all its sides come to nothing: one set of equations for all the particles at once, solved by conjugate
	// gradients, from what it came to in the last steps. (He, Wu, Wang, Yu and Zhou, A Variational Staggered Particle
	// Framework for Incompressible Free-Surface Flows, 2020, has the pressure worked out between particles so, and with no
	// particles for the air or the solids; how the sides are shared out between liquid, solid and air is ours.)
	// A side that is solid: what the liquid does there is given. It goes neither into the solid nor away from it.
	// A side with neither liquid nor solid on it is open to the air: the pressure is the air's there, nothing, half a
	// particle's width from its middle. How much of a side that is, is what is wanting of a full round of them: so a level
	// surface, a layer on a wall or under a ceiling, one particle deep or many, comes out at just the pressure that the
	// weight of the liquid makes or draws there, and stays where it is. But only if there is a way out: where something
	// lies next to the particle whichever way one looks from it, what is wanting is a gap between particles of a liquid
	// that is being drawn out, and there is no air in it. (Told by how much is wanting alone, honey that hung from
	// something let go of it as soon as its particles were drawn a little apart there.)
	// And an open direction counts as air only near the liquid's surface (FindAirWays). Deep in the liquid, a gap between a particle's neighbours
	// leaves a direction open as well, but behind that gap there is more liquid, not air. (Until 2026-12-28 PressSets applied the pressure of the air,
	// zero, on that side of the particle, while the liquid above pressed on its other sides. That accelerated the particle to as much as 1.5 m/s.
	// In water 10 cm deep, with steps as long as a frame, there were always some such particles, and the water never came to rest.)
	// And what is wanting inside the liquid is drawn shut, and what is too much pressed out, by a fifth of it a step: or a
	// string of honey swells as it is drawn out, little by little, until it is a string of grains.
	// The same goes for a gap between the liquid and a solid: while nothing else of the liquid lies in between, and it is
	// no wider than a particle, the liquid is taken to reach to the solid, is held by it as if it touched it, and the gap
	// is drawn shut. (Held less the wider the gap, a coat of honey that lay a little loose on the underside of a ball came
	// off it all at once.)
	// And one that lies on a solid stands for a film there, however few lie round it: open to the air over it, and not at its
	// sides, where the film goes on thinner than its particles can say. (Open all round, as a drop in the air is, water that
	// had spread out over something let go of its underside, and never got to where it hangs lowest.)
	// What lies between two solids that face each other, a body and the floor it lies on, two legs that pass, is shut in: little of it
	// or nothing is open, and the solids come together whatever the liquid does. Where all the ways out of such a slit were shut, no pressure
	// lets out what they press in: the equations had no answer, and the rounds that looked for it, which are one for all the liquid there
	// is, gave all of it pressures that threw it about at hundreds of metres a second, a pool in the next room as well. And one with next
	// to nothing beside it there, that the solids press on a little askew, was shot along the slit like a pip from between two fingers.
	// But a slit so narrow is finer than its particles, and what they stand for can still run out along it, slowly, held by a solid on
	// both sides. So it gives way to pressure by a little (SomaFluidSlitGives), and is moved along the slit the less by what presses on it.
	// The pressure must not come late. What answers a wave a few thousandths of a second after its time still pushes the way
	// the water already goes, and gives each swing more than water loses in it: a tank of it that had come to rest began to
	// rock from side to side by itself, up to a centimetre up and down, and never stopped. It came late for two reasons.
	// The equations are solved only until they are nearly right, so what comes out lies a little toward what they were begun
	// from, and that was always the past. So they are begun from where the pressure is going: from as far ahead of what it was
	// as that lay ahead of the step before, evened out over a few steps (Begins). No further than what half a particle's width
	// of the liquid weighs: where something strikes, the pressure leaps up and down again, and to go on that way only takes
	// more rounds to come back from.
	// And the surface lies where the last step left it, while the pressure is worked out for the whole of this one: what a
	// wave heaps up in the meantime weighed nothing before the next. So the air is taken to begin where the surface will be at
	// the step's end (Rises), but no more than a fiftieth of a particle's width nearer or further. (Without that bound a tank
	// came to rest sooner still, and every ripple in it too: one of six centimetres was down to a fifth in a fifth of a second.)
	const int32 Count = Num();
	const float Own = Spacing, Far = Reach(), OverFar = 1.f / Far, Least = 0.5f * Own;
	const auto Free = [Own](const FSomaFluidTouch& Touch)
	{
		return Touch.Solid != INDEX_NONE ? FMath::SmoothStep(0.5f * Own, 0.9f * Own, Touch.Distance) : 1.f;
	};
	if (Pressed.Num() != Count || PressedFirst.Num() != Count)
	{
		Pressed.Init(0.f, Count);
		PressedFirst.Init(0.f, Count);
	}
	if (PressGoes.Num() != Count || PressGoesFirst.Num() != Count)
	{
		PressGoes.Init(FVector3f::ZeroVector, Count);
		PressGoesFirst.Init(FVector3f::ZeroVector, Count);
	}
	if (PressedLately.Num() != Count || PressedFirstLately.Num() != Count)
	{
		PressedLately = Pressed;
		PressedFirstLately = PressedFirst;
	}
	// (what a pressure does over a step grows with how long that is, and frames are not all as long)
	const float Longer = PressedFor > 0.f ? Dt / PressedFor : 1.f, Most = 0.5f * Own * Gravity.Size() * Dt;
	PressedFor = Dt;
	const auto Begins = [Longer, Most](float& Has, float& Lately)
	{
		const float Is = Has * Longer, Late = Lately * Longer;
		Lately = Late + (Is - Late) * (1.f / 3.f);
		Has = Is + FMath::Clamp(0.5f * (Is - Lately), -Most, Most);
	};
	PressWith.SetNumUninitialized(Count * MostNear, EAllowShrinking::No);
	PressOwn.SetNumUninitialized(Count, EAllowShrinking::No);
	PressLeft.SetNumUninitialized(Count, EAllowShrinking::No);
	PressWay.SetNumUninitialized(Count, EAllowShrinking::No);
	PressWayDoes.SetNumUninitialized(Count, EAllowShrinking::No);
	PressDone.SetNumUninitialized(Count, EAllowShrinking::No);
	StrandLoose.SetNumUninitialized(bAnyStrands ? Count : 0, EAllowShrinking::No);
	PressOpen.SetNumUninitialized(Count, EAllowShrinking::No);
	PressRound.SetNumUninitialized(Count, EAllowShrinking::No);
	PressAir.SetNumUninitialized(Count, EAllowShrinking::No);
	PressMends.SetNumUninitialized(Count, EAllowShrinking::No);
	PressBack.SetNumUninitialized(6 * Count, EAllowShrinking::No);
	PressShuts.SetNumUninitialized(MostWalls * Count, EAllowShrinking::No);
	const float Mends = 0.2f / Dt;
	FindAirWays();
	ParallelFor(TEXT("SomaFluidPressSet"), Count, 512, [this, &Free, &Begins, Own, Far, OverFar, Least, Mends, Dt](int32 i)
	{
		float* Withs = &PressWith[i * MostNear];
		float* Back = &PressBack[6 * i];
		PressAir[i] = FVector3f::ZeroVector;
		FMemory::Memzero(Back, sizeof(float) * 6);
		if (IsGiven(i))
		{
			FMemory::Memzero(Withs, sizeof(float) * MostNear);
			PressOwn[i] = 1.f;
			PressOpen[i] = PressMends[i] = Pressed[i] = PressedFirst[i] = PressedLately[i] = PressedFirstLately[i] = 0.f;
			PressRound[i] = PressGoes[i] = PressGoesFirst[i] = FVector3f::ZeroVector;
			return;
		}
		Begins(Pressed[i], PressedLately[i]);
		Begins(PressedFirst[i], PressedFirstLately[i]);
		const FVector3f P = Next[i];
		const int32* Others = &Near[i * MostNear];
		float Sum = 0.f, Lies = 0.f, Spans = 0.f;
		// (how what counts of its sides lies, for what the pressure does to it: xx, yy, zz, xy, xz, yz)
		float Square[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
		const auto Adds = [](float* To, const FVector3f& Way, float By)
		{
			To[0] += By * Way.X * Way.X;
			To[1] += By * Way.Y * Way.Y;
			To[2] += By * Way.Z * Way.Z;
			To[3] += By * Way.X * Way.Y;
			To[4] += By * Way.X * Way.Z;
			To[5] += By * Way.Y * Way.Z;
		};
		// (the share of its neighbours that lie at the liquid's surface, the nearer ones counting for more: AirWays)
		float AtSurface = 0.f;
		FVector3f Round = FVector3f::ZeroVector;
		const FWalls Walls = WallsOf(i);
		// (how much each of the solids presses on it, by how near it is; and how far two of them that face each other shut it in: 0 to 1)
		float Nearby[MostWalls] = { 0.f, 0.f, 0.f }, Slit = 0.f;
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const int32 j = Others[k];
			const FVector3f Off = Next[j] - P;
			const float Length = FMath::Max(Off.Size(), 1.e-4f), With = SomaFluidSides(FMath::Square(Length * OverFar)), Over = SomaFluidShort(With / FMath::Max(Length, Least), 1);
			const FVector3f Way = Off / Length;
			// (what is still in a pipe goes as it is sent whatever the pressure, and that is the air's there. And through what is set nothing goes, so there it says nothing: as at a wall)
			const bool bSet = IsSet(j);
			Withs[k] = bSet || InPipe(j) ? 0.f : Over;
			Sum += bSet ? 0.f : Over;
			Lies += With;
			Round += Way * With;
			Spans += With * Length;
			Adds(Square, Way, With);
			AtSurface += With * AirWays[j].Y;
		}
		// (an open direction counts as air if the particle itself lies at the surface, or if about a seventh of its neighbours do)
		const float Out = AirWays[i].X / float(FSomaFluidWays::Num);
		PressOpen[i] = FMath::SmoothStep(0.02f, 0.1f, Out * FMath::Max(AirWays[i].Y, FMath::SmoothStep(0.05f, 0.15f, AtSurface / FMath::Max(Lies, 1.e-6f))));
		float Air[6];
		for (int32 n = 0; n < 6; ++n)
		{
			Air[n] = (n < 3 ? SomaFluidWhole / 3.f : 0.f) - Square[n];
		}
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			const float Truly = FMath::Max(Touch.Distance, 0.f) * OverFar, Taken = PressWall[MostWalls * i + w];
			Nearby[w] = Walls.Counts[w] * FMath::Clamp(2.f - 2.f * Taken, 0.f, 1.f);
			for (int32 v = 0; v < w; ++v)
			{
				Slit = FMath::Max(Slit, -(Touch.Faces | Walls.Is[v]->Faces) * Nearby[w] * Nearby[v]);
			}
			// (drawn shut only while there is too little round it: what is as close together as at rest has its volume)
			PressShuts[MostWalls * i + w] = (Truly - Taken) * Far * Mends * FMath::Clamp((1.05f - Crowded[i]) * 5.f, 0.f, 1.f);
			const FSomaFluidWall Wall(Taken);
			const float Part = Walls.Counts[w], Straight = Wall.Straight * Part, Level = 0.5f * (Wall.Lies * Part - Straight);
			Lies += Wall.Lies * Part;
			Round -= Touch.Faces * (Wall.Through * Part);
			// (what a solid says is how the liquid goes at it straight on; not how it goes along it)
			Adds(Square, Touch.Faces, Straight);
			Adds(Air, Touch.Faces, Level - Straight);
			Air[0] -= Level;
			Air[1] -= Level;
			Air[2] -= Level;
		}
		const float Wants = SomaFluidWhole - Lies, Side = Round.Size();
		// (What the air has of its sides is what is wanting of a full round, and never less than nothing. With more than a full round
		// about it, that came out below nothing: what the pressure did to one crushed on a floor with a side open was up to nine
		// times too large, and it flew off.)
		for (int32 n = 0; n < 3; ++n)
		{
			Air[n] += FMath::Max(-Wants, 0.f) / 3.f;
		}
		if (bAnyStrands)
		{
			// (how loosely the others lie round it, for how open it lies: StrandsGo. Liquid that lies as close as at rest has so much
			// round it by how open it lies: found from balls, slabs and rods of it, within three hundredths. All open directions count
			// here, also those that don't count as air for the pressure)
			StrandLoose[i] = 1.f - Lies / (SomaFluidWhole * (1.f + Out * (1.27f * Out - 1.85f)));
		}
		// (how far from its middle the air begins)
		const float AirFrom = 0.5f * Own + FMath::Clamp(Rises[i] * Dt, -0.02f * Own, 0.02f * Own);
		// (to a side: a level surface; all round: a thread, a drop)
		// (and never nothing: one on its own in a slit has solid on both sides and no other next to it)
		PressOwn[i] = FMath::Max(Sum + PressOpen[i] * (Side + 0.8f * Free(Touches[i]) * FMath::Max(Wants - 2.f * Side, 0.f)) / AirFrom, 0.02f * SomaFluidWhole / Own) + SomaFluidSlitGives * Slit * SomaFluidWhole / Own;
		PressRound[i] = Round * (1.f - PressOpen[i]);
		// (Spans over six: what a flow that draws together all round, by so much a second, carries through its sides)
		PressMends[i] = (1.f - PressOpen[i]) * FMath::Clamp(Wants / SomaFluidWhole, -0.4f, 0.4f) * Mends * Spans / 6.f;
		if (const float Open = PressOpen[i]; Open > 0.f)
		{
			PressAir[i] = SomaFluidTimes(Air, Round) * (Open / (AirFrom * FMath::Max3(Side, 0.5f * Free(Touches[i]) * Wants, 1.e-3f)));
			for (int32 n = 0; n < 6; ++n)
			{
				Square[n] += Open * Air[n];
			}
		}
		for (int32 n = 0; n < 3; ++n)
		{
			Square[n] += SomaFluidSlitGives * Slit * SomaFluidWhole;
		}
		// (turned round: what is done to it through its sides, times this, is its change of speed)
		const float XX = Square[0], YY = Square[1], ZZ = Square[2], XY = Square[3], XZ = Square[4], YZ = Square[5];
		const float A = YY * ZZ - YZ * YZ, B = XZ * YZ - XY * ZZ, C = XY * YZ - XZ * YY;
		if (const float Det = XX * A + XY * B + XZ * C; Det >= 1.e-3f)
		{
			const float Over = 1.f / Det;
			Back[0] = A * Over;
			Back[1] = (XX * ZZ - XZ * XZ) * Over;
			Back[2] = (XX * YY - XY * XY) * Over;
			Back[3] = B * Over;
			Back[4] = C * Over;
			Back[5] = (XY * XZ - XX * YZ) * Over;
		}
	});
}

void FSomaFluidSolver::Presses(float Dt, bool bWeight)
{
	// Solves what PressSets has set for the speeds as they are, and changes them by what comes of it. Twice a step.
	// First (bWeight) for the speeds the last step left with what gravity has added to them: it bears the weight of the
	// liquid, before the evening out reckons with that. (Evened out first, what lay on a solid was held up by it against the
	// whole fall of a step; the pressure lifts all of the liquid alike, and drove that on up. Honey in a tank crept up its
	// walls and down in its middle for as long as it stood there, and what hung under a ball tore into shreds.)
	// Then for the evened speeds: what the evening out has driven together or apart is put right, and here the volume is seen
	// to: gaps are drawn shut, and what is too close is parted.
	const int32 Count = Num();
	const float Far = Reach(), OverFar = 1.f / Far, Least = 0.5f * Spacing;
	TArray<float>& Has = bWeight ? PressedFirst : Pressed;
	TArray<FVector3f>& Goes = bWeight ? PressGoesFirst : PressGoes;
	TArray<FVector3f>& Speeds = bWeight ? Was : Going;
	ParallelFor(TEXT("SomaFluidPressAsks"), Count, 1024, [this, &Has, &Goes, &Speeds, OverFar, Dt, bWeight](int32 i)
	{
		if (IsGiven(i))
		{
			PressLeft[i] = 0.f;
			return;
		}
		const FVector3f P = Next[i], Mine = Speeds[i];
		const int32* Others = &Near[i * MostNear];
		float Leaves = bWeight ? 0.f : PressMends[i];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const int32 j = Others[k];
			const FVector3f Off = Next[j] - P;
			const float Length = FMath::Max(Off.Size(), 1.e-4f);
			// (halfway to another it goes as the two do on average; at what is set, as that does)
			Leaves += (IsSet(j) ? 1.f : 0.5f) * SomaFluidSides(FMath::Square(Length * OverFar)) / Length * ((Speeds[j] - Mine) | Off);
		}
		const FWalls Walls = WallsOf(i);
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			Leaves += FSomaFluidWall(PressWall[MostWalls * i + w]).Through * Walls.Counts[w]
				* (((Mine - Touch.Going) | Touch.Faces) + (bWeight ? 0.f : PressShuts[MostWalls * i + w]));
		}
		// (Where more lies on one side of it than on the other, a pressure that grows evenly would drive something through its
		// sides together, though it drives all the liquid there alike, and none of it closer to the rest. So that much is
		// taken off again, by what the pressure did there in the last step. Without it a pool at rest was not quite at rest,
		// and pressed itself a tenth too close.)
		PressLeft[i] = (Goes[i] | PressRound[i]) * Dt - Leaves;
	});
	// (from here on PressLeft is what is left to mend over what its own counts for)
	const auto Makes = [this](const TArray<float>& Of, int32 i)
	{
		float Sum = Of[i] * PressOwn[i];
		const int32* Others = &Near[i * MostNear];
		const float* Withs = &PressWith[i * MostNear];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			Sum -= Of[Others[k]] * Withs[k];
		}
		return Sum;
	};
	ParallelFor(TEXT("SomaFluidPressBegins"), Count, 1024, [this, &Has, &Makes](int32 i)
	{
		PressLeft[i] = (PressLeft[i] - Makes(Has, i)) / PressOwn[i];
		PressWay[i] = PressWayDoes[i] = 0.f;
	});
	// (until what flows out of each and into it is even to a hundredth of what a step's fall would carry through the side of it that faces a solid)
	const float Enough = FMath::Max(PressEnough * 0.25f * SomaFluidWhole * Gravity.Size() * Dt, 1.e-5f);
	bool bSteady = false;
	const int32 Used = Evens(MostPressRounds, Enough, LetsRest * Enough, LeastDoes, bSteady, [this, &Makes](int32 i, double& AllHas, double& AllMade, float& AllLeft)
	{
		const float Made = Makes(PressLeft, i), Left = PressLeft[i] * PressOwn[i];
		PressDone[i] = Made;
		AllHas += double(Left) * double(PressLeft[i]);
		AllMade += double(Made) * double(PressLeft[i]);
		AllLeft = FMath::Max(AllLeft, FMath::Abs(Left));
	}, [this, &Has](int32 i, float Go, float Keeps, bool bRests)
	{
		PressWay[i] = PressLeft[i] + PressWay[i] * Keeps;
		PressWayDoes[i] = PressDone[i] + PressWayDoes[i] * Keeps;
		Has[i] += PressWay[i] * Go;
		PressLeft[i] = bRests ? 0.f : PressLeft[i] - PressWayDoes[i] * Go / PressOwn[i];
	});
	PressRounds += Used;
	PressSteady += bSteady ? 1 : 0;
	// What the pressure does to each one's speed: the change of speed that is nearest to what it does through each of its
	// sides (by how much each counts). Where the pressure grows evenly, as in a liquid at rest, that is exactly how it
	// grows, however the particles lie.
	ParallelFor(TEXT("SomaFluidPressGoes"), Count, 1024, [this, &Has, &Speeds, OverFar, Least, bWeight](int32 i)
	{
		Shift[i] = FVector3f::ZeroVector;
		if (IsGiven(i))
		{
			return;
		}
		const FVector3f P = Next[i];
		const float Mine = Has[i];
		const int32* Others = &Near[i * MostNear];
		FVector3f Does = PressAir[i] * -Mine;
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const int32 j = Others[k];
			const FVector3f Off = Next[j] - P;
			const float Length = FMath::Max(Off.Size(), 1.e-4f), With = SomaFluidSides(FMath::Square(Length * OverFar));
			if (IsSet(j))
			{
				// (as at a wall: whatever the pressure is, it goes no further into that)
				Does -= Off * (With * ((Speeds[i] - Speeds[j]) | Off) / (Length * Length));
				continue;
			}
			Does -= Off * (With * (Has[j] - Mine) / (Length * FMath::Max(Length, Least)));
		}
		const FWalls Walls = WallsOf(i);
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			Does -= Touch.Faces * (FSomaFluidWall(PressWall[MostWalls * i + w]).Straight * Walls.Counts[w]
				* (((Speeds[i] - Touch.Going) | Touch.Faces) + (bWeight ? 0.f : PressShuts[MostWalls * i + w])));
		}
		Shift[i] = SomaFluidTimes(&PressBack[6 * i], Does);
	});
	const float OverDt = 1.f / Dt;
	for (int32 i = 0; i < Count; ++i)
	{
		// (and no faster than any of it goes, whatever the pressure says)
		Speeds[i] = (Speeds[i] + Shift[i]).GetClampedToMaxSize(TopSpeed);
		Goes[i] = Shift[i] * OverDt;
		if (bWeight)
		{
			Evened[i] += Shift[i];
		}
	}
}

// How hard the strands hold on to something solid, next to how hard they hold on to one another: so that they do with the same share as the
// liquid's own hold on it has (three over how thick it lies, squared: Shears), which is the square of this.
static constexpr float SomaFluidStrandsGrip = 1.7320508f;
// How many times as hard as at first they pull when they are as good as taut, at most; and how long it is remembered how far a particle has strayed (s).
static constexpr float TautAtMost = 5.f, StrayedFor = 0.2f;

void FSomaFluidSolver::SeesStrands()
{
	const bool bKept = bKeepsStrands, bHad = bAnyStrands;
	bKeepsStrands = Stuffs.ContainsByPredicate([](const FSomaFluidStuff& Stuff) { return Stuff.Springs > 0.f; });
	bAnyStrands = false;
	if (!bKeepsStrands)
	{
		if (bKept)
		{
			Strands.Empty();
			Ran.Empty();
		}
		return;
	}
	if (!bKept)
	{
		Strands.Init(FStrands(), Num());
		Ran = Going;
	}
	for (int32 i = 0; i < Num() && !bAnyStrands; ++i)
	{
		const FSomaFluidStuff& Stuff = StuffOf(i);
		bAnyStrands = Stuff.Springs > 0.f && (Strands[i].Hold > 0.f || Stuff.Knits > 0.f);
	}
	if (bHad && !bAnyStrands)
	{
		// (all of it has torn for good: what it was drawn out by is forgotten)
		for (FStrands& Has : Strands)
		{
			Has.LetsGo();
		}
	}
}

void FSomaFluidSolver::StrandsGo(float Dt)
{
	// What springs back does because of long strands in it that hold on to one another. As the liquid goes, they go with it: they are turned
	// with it and drawn out by it. They pull along the way they are drawn, the harder the further; and as time goes by they let go of one
	// another, and take hold anew where they are then, undrawn. That is all: how it is drawn out into threads, how those stay even, how they
	// snap back when they part, how it wobbles and then flows, all comes of that. (Green and Tobolsky, A New Approach to the Theory of
	// Relaxing Polymeric Media, 1946; that they go taut as they near their full length, and let go the sooner: Peterlin, 1966, and Bird, Dotson
	// and Johnson, 1980, known as FENE-P.)
	const int32 Count = Num();
	if (!bAnyStrands)
	{
		return;
	}
	const float PerSquared = 1.f / FMath::Square(Reach());
	StrandHeld.SetNumUninitialized(Count, EAllowShrinking::No);
	StrandStiff.SetNumUninitialized(Count, EAllowShrinking::No);
	StrandFree.SetNumUninitialized(Count, EAllowShrinking::No);
	StrandLeast.SetNumUninitialized(Count, EAllowShrinking::No);
	StrandShuts.SetNumUninitialized(Count, EAllowShrinking::No);
	StrandTurns.SetNumUninitialized(Count, EAllowShrinking::No);
	ParallelFor(TEXT("SomaFluidStrandsHeld"), Count, 4096, [this](int32 i)
	{
		StrandHeld[i] = IsGiven(i) || StuffOf(i).Springs <= 0.f ? 0.f : Strands[i].Hold;
	});
	ParallelFor(TEXT("SomaFluidStrandsGo"), Count, 512, [this, Dt, PerSquared](int32 i)
	{
		const FSomaFluidStuff& Stuff = StuffOf(i);
		FStrands& Has = Strands[i];
		StrandFree[i] = StrandLeast[i] = StrandShuts[i] = StrandStiff[i] = 0.f;
		StrandTurns[i] = FVector3f::ZeroVector;
		if (Stuff.Springs <= 0.f || IsGiven(i))
		{
			Has.LetsGo();
			return;
		}
		float C[6] = { 1.f + Has.Drawn[0], 1.f + Has.Drawn[1], 1.f + Has.Drawn[2], Has.Drawn[3], Has.Drawn[4], Has.Drawn[5] };
		if (Has.Hold > 0.f)
		{
			// Where the others lay round it before the last step (Lay), and how much further off each has come since, by where it lay (Went, row by row).
			const FVector3f P = Next[i], Mine = Ran[i];
			const int32* Others = &Near[i * MostNear];
			float Lay[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f }, All = 0.f;
			FVector3f Went[3] = { FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector }, AllOff = FVector3f::ZeroVector, AllPast = FVector3f::ZeroVector;
			for (int32 k = 0; k < NearNum[i]; ++k)
			{
				const int32 j = Others[k];
				if (StrandHeld[j] <= 0.f)
				{
					continue;
				}
				const FVector3f Past = (Ran[j] - Mine) * StepWas, Off = Next[j] - P - Past;
				const float By = SomaFluidSides(Off.SizeSquared() * PerSquared);
				Lay[0] += By * Off.X * Off.X;
				Lay[1] += By * Off.Y * Off.Y;
				Lay[2] += By * Off.Z * Off.Z;
				Lay[3] += By * Off.X * Off.Y;
				Lay[4] += By * Off.X * Off.Z;
				Lay[5] += By * Off.Y * Off.Z;
				Went[0] += Off * (Past.X * By);
				Went[1] += Off * (Past.Y * By);
				Went[2] += Off * (Past.Z * By);
				All += By;
				AllOff += Off * By;
				AllPast += Past * By;
			}
			if (const float Sum = Lay[0] + Lay[1] + Lay[2]; Sum > 1.e-9f)
			{
				// How all of it has turned (Half: half the turn's tangent, along its axis), and how it is drawn out besides that: that, as far as
				// it is known, for in a thread nothing says how what lies across it has gone. (Taken as the turn alone where it is not known,
				// and as nothing, a thread that swings would be drawn out by swinging.)
				const float Over = 1.f / Sum, XX = (Lay[1] + Lay[2]) * Over + 1.e-4f, YY = (Lay[0] + Lay[2]) * Over + 1.e-4f, ZZ = (Lay[0] + Lay[1]) * Over + 1.e-4f, XY = -Lay[3] * Over, XZ = -Lay[4] * Over, YZ = -Lay[5] * Over;
				const float A = YY * ZZ - YZ * YZ, B = XZ * YZ - XY * ZZ, D = XY * YZ - XZ * YY, By = 1.f / FMath::Max(XX * A + XY * B + XZ * D, 1.e-12f);
				const float Back[6] = { A * By, (XX * ZZ - XZ * XZ) * By, (XX * YY - XY * XY) * By, B * By, D * By, (XY * XZ - XX * YZ) * By };
				const FVector3f Half = SomaFluidTimes(Back, FVector3f(Went[2].Y - Went[1].Z, Went[0].Z - Went[2].X, Went[1].X - Went[0].Y)) * (0.5f * Over);
				const float Turns = 2.f / (1.f + Half.SizeSquared());
				// (what a turn adds to a way)
				const auto Turned = [&Half, Turns](const FVector3f& V) { const FVector3f Across = Half ^ V; return (Across + (Half ^ Across)) * Turns; };
				const FVector3f RX = Turned(FVector3f(1.f, 0.f, 0.f)), RY = Turned(FVector3f(0.f, 1.f, 0.f)), RZ = Turned(FVector3f(0.f, 0.f, 1.f));
				const FVector3f LX(Lay[0], Lay[3], Lay[4]), LY(Lay[3], Lay[1], Lay[5]), LZ(Lay[4], Lay[5], Lay[2]);
				float K[6];
				SomaFluidTurnsBack(Lay, K);
				FVector3f F[3];
				for (int32 r = 0; r < 3; ++r)
				{
					F[r] = SomaFluidTimes(K, Went[r] - (LX * RX[r] + LY * RY[r] + LZ * RZ[r])) + FVector3f(RX[r] + (r == 0 ? 1.f : 0.f), RY[r] + (r == 1 ? 1.f : 0.f), RZ[r] + (r == 2 ? 1.f : 0.f));
				}
				// (How far it has gone otherwise than all that by itself: what is drawn out by one particle coming away from the next is seen by
				// nothing else, and a thread would part there without a pull. Forgotten in a fifth of a second.)
				const FVector3f Goes(F[0] | AllOff, F[1] | AllOff, F[2] | AllOff);
				Has.Strayed = (Has.Strayed + Turned(Has.Strayed) - (AllPast + AllOff - Goes) / All) / (1.f + StepWas * (1.f / StrayedFor + 1.f / FMath::Max(Stuff.Remembers, 1.e-4f)));
				if (const float Far = Has.Strayed.Size(); Far > 0.5f * Spacing)
				{
					Has.Strayed *= 0.5f * Spacing / Far;
				}
				// (And it keeps its volume: what it is drawn out one way it draws in by across it, most the ways of which least is known.)
				const float Grows = FMath::Clamp((F[0] | (F[1] ^ F[2])) - 1.f, -0.5f, 0.5f), OverAll = 1.f / (K[0] + K[1] + K[2]), Twice = 0.5f * Grows * Grows;
				for (int32 r = 0; r < 3; ++r)
				{
					const FVector3f Once = SomaFluidTimes(K, F[r]) * OverAll;
					F[r] += Once * (Twice - Grows) + SomaFluidTimes(K, Once) * (Twice * OverAll);
				}
				SomaFluidDraws(C, FVector3f(F[0].X, F[1].X, F[2].X), FVector3f(F[0].Y, F[1].Y, F[2].Y), FVector3f(F[0].Z, F[1].Z, F[2].Z));
				// (Handed on is how far the turn takes a thing sideways, by how far off that lies: half of it. The tangent has no end. By that, drops
				// that flew past one another were liquid that spun ever so fast, and its strands threw one up again harder than any had come.)
				StrandTurns[i] = Half / (1.f + Half.SizeSquared());
			}
		}
		// What is drawn further than its strands can be breaks: so many of them a second as it is further. (Told by what is stored in them,
		// which goes by the sum of the three ways: in a thread drawn out to so many times its length it is that squared and two over that.)
		float Holds = Has.Hold;
		if (Stuff.Tears > 1.f && Holds > 0.f)
		{
			const float Most = Stuff.Tears * Stuff.Tears + 2.f / Stuff.Tears;
			Holds /= 1.f + StepWas / 0.002f * FMath::Max((C[0] + C[1] + C[2]) / Most - 1.f, 0.f);
			Holds = Holds < 0.01f ? 0.f : Holds;
		}
		// What has torn knits again, and what knits is not drawn out: it takes hold where it is. And what lets go takes hold anew where it is:
		// the sooner the nearer it is to taut.
		const auto Taut = [&Stuff](float Sum) { return Stuff.Stretches > 0.f ? 1.f / FMath::Max(1.f - FMath::Max(Sum, 0.f) / FMath::Square(Stuff.Stretches), 1.f / TautAtMost) : 1.f; };
		const float Whole = FMath::Max(C[0] + C[1] + C[2] - 3.f, 1.e-6f), Lets = Taut(Whole) / FMath::Max(Stuff.Remembers, 1.e-4f);
		const float Knit = Stuff.Knits > 0.f ? (1.f - Holds) * StepWas / (Stuff.Knits + StepWas) : 0.f;
		// (never more than twice as far as makes them taut, so that nothing that is caught between two things can wind itself up)
		const float Now = Holds + Knit, Keeps = (Now > 0.f ? Holds / Now : 0.f) / (1.f + StepWas * Lets) * FMath::Min(4.f * FMath::Square(Stuff.Stretches > 0.f ? Stuff.Stretches : 15.f) / Whole, 1.f);
		Has.Hold = Now;
		for (int32 n = 0; n < 6; ++n)
		{
			Has.Drawn[n] = (C[n] - (n < 3 ? 1.f : 0.f)) * Keeps;
		}
		const float Sum = Has.Drawn[0] + Has.Drawn[1] + Has.Drawn[2], Least = SomaFluidLeast(Has.Drawn);
		StrandLeast[i] = Least;
		// (what lets go within the step does not pull at its end)
		StrandStiff[i] = Stuff.Springs * Has.Hold * Taut(Sum) / (1.f + Dt / FMath::Max(Stuff.Remembers, 1.e-4f));
		// Along the lines between the particles a pull of so much every way is laid on by a fifth of the sum of the three and two fifths of each; so
		// this much is taken off every way alike for it to pull only the way it is drawn, and not across that. (Less of it where it is hardly
		// drawn at all: how the particles shift there is as much as how far it is drawn, and what is taken off for that would press it.)
		const float On = FMath::Max(Sum, 0.f) / (FMath::Max(Sum, 0.f) + 0.3f);
		StrandFree[i] = On * 0.2f * (2.f * Least + Sum);
		// And where the others lie loosely round it, the gaps between it and them are drawn shut (Shears): nothing can open up inside a liquid,
		// for the air presses on it from outside, up to what its strands pull with (StrandsShut: as much of that as there is to be).
		StrandShuts[i] = On * StrandsShut * FMath::Min(30.f * FMath::Max(StrandLoose[i] - 0.1f, 0.f), 4.f);
	});
}

void FSomaFluidSolver::StrandsSlide(float Dt)
{
	// What lies on something solid holds on to it as much as to the liquid that would be there if the solid were liquid: it is
	// slid along it, and drawn out as it comes away from it.
	ParallelFor(TEXT("SomaFluidStrandsSlide"), Num(), 4096, [this, Dt](int32 i)
	{
		FStrands& Has = Strands[i];
		if (Has.Hold <= 0.f || StuffOf(i).Springs <= 0.f || IsGiven(i))
		{
			return;
		}
		const FWalls Walls = WallsOf(i);
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			const float Stand = Stands(), Thick = FMath::Clamp(FilmThick[i], 0.158f * Spacing, Spacing);
			const FVector3f Past = (Ran[i] - Touch.Going) * Dt;
			const float Away = Past | Touch.Faces, Before = FMath::Max(Touch.Distance - Away, Stand);
			const float Grips = FMath::Clamp((1.25f * Spacing - Before) / (0.6f * Spacing), 0.f, 1.f) * FMath::Min(2.f * StuffOf(i).Clings, 1.f);
			if (Grips <= 0.f)
			{
				continue;
			}
			const FVector3f Goes = (Past + Touch.Faces * (FMath::Max(Touch.Distance, Stand) - Before - Away)) * (SomaFluidStrandsGrip * Grips / Thick);
			float C[6] = { 1.f + Has.Drawn[0], 1.f + Has.Drawn[1], 1.f + Has.Drawn[2], Has.Drawn[3], Has.Drawn[4], Has.Drawn[5] };
			SomaFluidDraws(C, FVector3f(1.f, 0.f, 0.f) + Goes * Touch.Faces.X, FVector3f(0.f, 1.f, 0.f) + Goes * Touch.Faces.Y, FVector3f(0.f, 0.f, 1.f) + Goes * Touch.Faces.Z);
			for (int32 n = 0; n < 6; ++n)
			{
				Has.Drawn[n] = C[n] - (n < 3 ? 1.f : 0.f);
			}
		}
	});
}

void FSomaFluidSolver::Shears(float Dt)
{
	// How hard the liquid is to shear: two of its particles next to each other hold back how fast they come apart or
	// together along the line between them, and nothing else. So a lump of it turns as it likes, and what is drawn out,
	// bent or slid is held. (Evened out by how their speeds differ whichever way, a string of honey was held a third as
	// hard as honey is, and no lump of it could turn.)
	// How hard goes by how the others lie round each: all round it, as in the midst of the liquid, or along a line, as in
	// a thread, or between. What is asked is that so much of the liquid is held as hard as it really is when it is drawn
	// out: three times its viscosity, whatever its shape (Trouton). In the midst of the liquid the sum over its neighbours
	// says how hard with a fifth of each, for they lie every way; in a thread with the whole of it. And no two hold each
	// other harder than a thread of the liquid of one particle would, drawn out between them.
	// The surface tension is worked out with it (ShearAcross), and so is the hold of a solid, which is that of a layer of the
	// liquid one particle deep on what it lies on, or as thick as the film is there (FilmThick).
	// All that is one set of equations for all the speeds at the end of the step, solved by conjugate gradients, begun from
	// what they came to in the last step.
	const int32 Count = Num();
	const float PerSquared = 1.f / FMath::Square(Reach());
	ShearWith.SetNumUninitialized(Count * MostNear, EAllowShrinking::No);
	ShearBlock.SetNumUninitialized(Count * 6, EAllowShrinking::No);
	ShearOwn.SetNumUninitialized(Count, EAllowShrinking::No);
	ShearAsked.SetNumUninitialized(Count, EAllowShrinking::No);
	ShearLeft.SetNumUninitialized(Count, EAllowShrinking::No);
	ShearWay.SetNumUninitialized(Count, EAllowShrinking::No);
	ShearDone.SetNumUninitialized(Count, EAllowShrinking::No);
	ShearMends.SetNumUninitialized(Count, EAllowShrinking::No);
	ShearWayDoes.SetNumUninitialized(Count, EAllowShrinking::No);
	ParallelFor(TEXT("SomaFluidRound"), Count, 1024, [this, Dt, PerSquared](int32 i)
	{
		const FVector3f P = Next[i];
		// (xx, yy, zz, xy, xz, yz)
		float Lies[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
		const int32* Others = &Near[i * MostNear];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const FVector3f Off = Next[Others[k]] - P;
			const float With = SomaFluidSides(Off.SizeSquared() * PerSquared);
			Lies[0] += With * Off.X * Off.X;
			Lies[1] += With * Off.Y * Off.Y;
			Lies[2] += With * Off.Z * Off.Z;
			Lies[3] += With * Off.X * Off.Y;
			Lies[4] += With * Off.X * Off.Z;
			Lies[5] += With * Off.Y * Off.Z;
		}
		// (a third where they lie every way, one where they lie along a line)
		const float Moment = FMath::Max(Lies[0] + Lies[1] + Lies[2], 1.e-9f);
		const float Lined = (Lies[0] * Lies[0] + Lies[1] * Lies[1] + Lies[2] * Lies[2] + 2.f * (Lies[3] * Lies[3] + Lies[4] * Lies[4] + Lies[5] * Lies[5])) / (Moment * Moment);
		Shearing[i] = 6.f * Dt / (Moment * FMath::Clamp(1.2f * Lined - 0.2f, 0.2f, 1.f));
	});
	ParallelFor(TEXT("SomaFluidEven"), Count, 512, [this, Dt, PerSquared](int32 i)
	{
		const FVector3f P = Next[i];
		const float Mine = ThickNow[i], Shared = Shearing[i], Own = Spacing;
		// (what its strands pull it with, by how far they are drawn; and what of the rest is only that all that lies round it turns)
		const float Stiff = bAnyStrands ? StrandStiff[i] : 0.f;
		FVector3f Tugs = FVector3f::ZeroVector, Turning = FVector3f::ZeroVector;
		FVector3f Asked = Was[i] + Tensed[i];
		float Weight = 1.f, Along[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
		const int32* Others = &Near[i * MostNear];
		FVector4f* Withs = &ShearWith[i * MostNear];
		const float* Acrosses = &ShearAcross[i * MostNear];
		float* Block = &ShearBlock[i * 6];
		if (IsGiven(i))
		{
			// (its speed is given: those round it are evened out against that, and it is not)
			FMemory::Memzero(Withs, sizeof(FVector4f) * MostNear);
			ShearOwn[i] = Block[0] = Block[1] = Block[2] = 1.f;
			Block[3] = Block[4] = Block[5] = 0.f;
			ShearAsked[i] = Was[i];
			return;
		}
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const int32 j = Others[k];
			const FVector3f Off = Next[j] - P;
			const float Squared = FMath::Max(Off.SizeSquared(), 1.e-6f), Across = Acrosses[k];
			// (Two liquids that lie against each other pull at each other as hard as each is pulled at, so most of the slip
			// between them is in the thinner one: they hold each other by twice the one's thickness times the other's over the
			// two together, which for a liquid and itself is its own. Cleary and Monaghan 1999. By the middle of the two, water
			// on honey was held as if it were half as thick as honey.)
			const float Theirs = ThickNow[j], Both = 2.f * Mine * Theirs / FMath::Max(Mine + Theirs, 1.e-9f);
			const float Shares = FMath::Min(0.5f * (Shared + Shearing[j]) * SomaFluidSides(Squared * PerSquared), 3.f * Dt / Squared), With = Both * Shares;
			// (the liquid itself holds the two along the line between them only; the surface tension whichever way. And a
			// little evening out whatever the liquid and whichever way: it keeps a thin one from jittering)
			float Holds = With / Squared, AnyWay = Across + 0.03f / RestCrowd * SomaFluidCounts(Squared * PerSquared);
			if (Stiff > 0.f && StrandStiff[j] > 0.f)
			{
				// What the strands between the two pull with (see StrandsGo): by the same share as how hard the liquid is to shear. How far
				// they are drawn along the line between the two is the mean of how far they are at each; and how much further apart the two
				// have come than all that lies round them has, by how far each has strayed, draws them out as much as anything else does.
				// (All of it the same for both, the other way round: so nothing they do moves the two together.)
				const float Ties = 2.f * Stiff * StrandStiff[j] / (Stiff + StrandStiff[j]) * Shares / Dt;
				const FStrands& One = Strands[i];
				const FStrands& Other = Strands[j];
				const float Sum[6] = { One.Drawn[0] + Other.Drawn[0], One.Drawn[1] + Other.Drawn[1], One.Drawn[2] + Other.Drawn[2], One.Drawn[3] + Other.Drawn[3], One.Drawn[4] + Other.Drawn[4], One.Drawn[5] + Other.Drawn[5] };
				const float Drawn = 0.5f * (Off | SomaFluidTimes(Sum, Off)) / Squared, Longer = FMath::Max(1.f + Drawn, 0.2f);
				// (And the air, where the two lie further apart than liquid at rest does: most of it as the strands are drawn along that gap, a
				// little of it whichever way they are. When it drew every way alike, across a gap or not, it held on harder also to what was
				// pushed together: a jet two particles thick worked itself up by that within a second, until it tore.)
				const float Shuts = 0.5f * (StrandShuts[i] + StrandShuts[j]) * FMath::Clamp((Squared / (Own * Own) - 0.81f) / 0.63f, 0.f, 1.f);
				const float Draws = Drawn - 0.5f * (StrandFree[i] + StrandFree[j]) + Shuts * (0.85f * Drawn + 0.075f * (Sum[0] + Sum[1] + Sum[2]) - 0.65f * (StrandLeast[i] + StrandLeast[j]));
				Tugs += Off * (Ties * (0.5f * Draws + Longer * ((Other.Strayed - One.Strayed) | Off) / Squared));
				// (And what this step adds to that, worked out for its end: as they are drawn out further, and as the line between the two
				// turns. How it turns with all that lies round them, as in the last step, adds nothing.)
				const float Turns = 0.5f * Ties * Dt * Dt * FMath::Max(Draws, 0.f);
				Holds += Ties * Dt * Dt * Longer * (1.f + Shuts) / Squared;
				AnyWay += Turns;
				Turning += ((StrandTurns[i] + StrandTurns[j]) ^ Off) * (0.5f * Turns);
			}
			const float Root = FMath::Sqrt(Holds), Every = SomaFluidShort(AnyWay);
			const FVector3f Line(SomaFluidShort(Off.X * Root), SomaFluidShort(Off.Y * Root), SomaFluidShort(Off.Z * Root));
			Withs[k] = FVector4f(Line.X, Line.Y, Line.Z, Every);
			Weight += Every;
			Along[0] += Line.X * Line.X;
			Along[1] += Line.Y * Line.Y;
			Along[2] += Line.Z * Line.Z;
			Along[3] += Line.X * Line.Y;
			Along[4] += Line.X * Line.Z;
			Along[5] += Line.Y * Line.Z;
		}
		const FWalls Walls = WallsOf(i);
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			// (as thick as the film is there: no thinner than one particle's volume over the bare patch round it, no thicker than a particle's layer)
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			const float Thick = FMath::Clamp(FilmThick[i], 0.158f * Own, Own);
			const float Grips = FMath::Clamp((1.25f * Own - Touch.Distance) / (0.6f * Own), 0.f, 1.f);
			float With = Mine * 3.f * Dt / (Thick * Thick) * Grips;
			if (Stiff > 0.f)
			{
				// (and its strands have taken hold of the solid as of the liquid that would be there if it were liquid: as far as it clings to one)
				const float* Drawn = Strands[i].Drawn;
				const float Holds = Grips * FMath::Min(2.f * StuffOf(i).Clings, 1.f);
				Tugs -= (SomaFluidTimes(Drawn, Touch.Faces) - Touch.Faces * StrandLeast[i]) * (SomaFluidStrandsGrip * Stiff / Thick * Holds);
				With += Stiff * FMath::Max(1.f + 0.5f * (Drawn[0] + Drawn[1] + Drawn[2]), 1.f) * FMath::Square(SomaFluidStrandsGrip * Dt / Thick) * Holds;
			}
			Asked += Touch.Going * With;
			Weight += With;
		}
		if (Stiff > 0.f)
		{
			Asked += Tugs * Dt;
			if (StepWas > 0.f)
			{
				Asked -= Turning * (2.f / StepWas);
			}
		}
		ShearOwn[i] = Weight;
		ShearAsked[i] = Asked;
		// (what its own speed does to what is asked of it, turned round: each round then mends each particle for itself)
		SomaFluidTurned(Weight, Along, Block);
	});
	const auto Makes = [this](const TArray<FVector3f>& Of, int32 i)
	{
		const FVector3f Mine = Of[i];
		FVector3f Sum = Mine * ShearOwn[i];
		const int32* Others = &Near[i * MostNear];
		const FVector4f* Withs = &ShearWith[i * MostNear];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const FVector3f Line(Withs[k].X, Withs[k].Y, Withs[k].Z), Theirs = Of[Others[k]];
			Sum += Line * ((Mine - Theirs) | Line) - Theirs * Withs[k].W;
		}
		return Sum;
	};
	ParallelFor(TEXT("SomaFluidShearBegins"), Count, 512, [this, &Makes](int32 i)
	{
		ShearLeft[i] = ShearAsked[i] - Makes(Evened, i);
		ShearMends[i] = SomaFluidTimes(&ShearBlock[i * 6], ShearLeft[i]);
		ShearWay[i] = ShearWayDoes[i] = FVector3f::ZeroVector;
	});
	// (until no particle's speed is out by more than a fiftieth of what gravity adds in the step)
	const float Enough = FMath::Max(FMath::Square(HoldEnough * Gravity.Size() * Dt), 1.e-8f);
	bool bSteady = false;
	const int32 Used = Evens(MostRounds, Enough, LetsRest * LetsRest * Enough, 0.f, bSteady, [this, &Makes](int32 i, double& AllHas, double& AllMade, float& AllLeft)
	{
		const FVector3f Made = Makes(ShearMends, i), Left = ShearLeft[i];
		ShearDone[i] = Made;
		AllHas += double(Left | ShearMends[i]);
		AllMade += double(Made | ShearMends[i]);
		AllLeft = FMath::Max(AllLeft, Left.SizeSquared());
	}, [this](int32 i, float Go, float Keeps, bool bRests)
	{
		ShearWay[i] = ShearMends[i] + ShearWay[i] * Keeps;
		ShearWayDoes[i] = ShearDone[i] + ShearWayDoes[i] * Keeps;
		Evened[i] += ShearWay[i] * Go;
		ShearLeft[i] -= ShearWayDoes[i] * Go;
		ShearMends[i] = bRests ? FVector3f::ZeroVector : SomaFluidTimes(&ShearBlock[i * 6], ShearLeft[i]);
	});
	LastRounds = FMath::Max(LastRounds, Used);
	RoundsDone += Used;
	for (int32 i = 0; i < Count; ++i)
	{
		Sheared[i] = Evened[i] - Was[i];
		Going[i] = Evened[i];
	}
}

void FSomaFluidSolver::Spreads(float Dt)
{
	// The particles are where the liquid is told, not bits of it that have to stay next to each other. As it is drawn out
	// they come to lie far apart one way and close together across it; and where it is drawn away from what it hangs from, those
	// that lie on that stay on it and the next ones leave them. As many lie in any part of the liquid as before, but there are
	// gaps between them, and across a gap as wide as they feel each other the liquid would part, where real honey is only drawn
	// thinner. So each step each is moved a little towards where fewer lie. No liquid moves by it, and it is no part of their
	// speed. (Particle shifting, as Xu, Stansby and Laurence, 2009, and Lind and others, 2012, have it.)
	// How far goes by how fast the liquid is drawn out there: at rest nothing is moved. At the surface they are moved along it
	// only.
	// Afterwards Spreads reduces the speed at which some particles pass their neighbours: PastNear, a particle's speed less the mean speed of its neighbours.
	// There are two cases. Without either of the two reductions, deep water did not come to rest in steps as long as a frame (until 2026-12-28).
	// 1. The corrections of this step have pushed the particle back: the parting of crowded particles (SomaFluidApart), the solids (KeepsOut) or the evening
	// out in this function. The corrections change where a particle lies, but not its speed, which comes from Moved. A particle that moved 1 mm past its
	// neighbours and was then put back by 1 mm has not moved past them. If its speed still includes that millimetre, the particle moves past its neighbours
	// again in the next step and is put back again. In water 10 cm deep these speeds amplified each other, and all particles moved at 3 to 20 cm/s for as
	// long as the water stood there. So the speed loses what the corrections have undone, at most down to the mean of the neighbours: the corrections never
	// accelerate a particle. But this loss also damps liquid that swings from side to side (water 3 to 4 cm deep: three to six times as fast as without it),
	// and it is only needed where the liquid is deep for the length of the step. The measure for that is Driven: how far, in its own widths, the pressure
	// could move a particle in this step if one side of the particle were open (in liquid at rest: g * depth * Dt^2 / Spacing^2). Below 2 no speed is lost,
	// from 4 on all of what the corrections have undone.
	// 2. The particle would move further past its neighbours in this step than the radius within which particles are neighbours. It would then have passed
	// them without a force between them. The step rule allows that to a few particles (MayBeQuick), for the drops that fly off. Inside the liquid such
	// particles shot from one gap to the next and left new gaps behind. In 5 of 8 runs with water 14 and 20 cm deep, at 40 to 47 steps a second, that did
	// not end. So a particle passes the mean of its neighbours by at most that radius.
	// At the liquid's surface (PressOpen) no speed is lost, because thin puddles did not come to rest with it, and drops have to be free to leave.
	const int32 Count = Num();
	const float Own = Spacing, Far = Reach(), Per = 1.f / Far;
	PastNear.SetNumUninitialized(Count, EAllowShrinking::No);
	// (what lies on one side of a particle in the midst of the liquid pushes it so hard)
	const float Whole = UE_PI / 30.f * FMath::Cube(Far / Own);
	ParallelFor(TEXT("SomaFluidSpreads"), Count, 512, [this, Own, Far, Per, Whole, Dt](int32 i)
	{
		Shift[i] = PastNear[i] = FVector3f::ZeroVector;
		if (IsGiven(i))
		{
			return;
		}
		const FVector3f P = Next[i], Mine = Going[i];
		FVector3f Pushes = FVector3f::ZeroVector, Round = FVector3f::ZeroVector, Past = FVector3f::ZeroVector;
		float Draws = 0.f, Spans = 1.e-9f, PastOf = 1.e-9f;
		const int32* Others = &Near[i * MostNear];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const int32 j = Others[k];
			const FVector3f Off = Next[j] - P;
			const float Squared = Off.SizeSquared(), Length = FMath::Max(FMath::Sqrt(Squared), 1.e-4f), Q = Length * Per;
			if (Q >= 1.f)
			{
				continue;
			}
			const FVector3f Way = Off / Length;
			Pushes -= Way * FMath::Square(1.f - Q);
			Round += Way * SomaFluidSides(Q * Q);
			const float Counts = SomaFluidCounts(Q * Q);
			const FVector3f Theirs = Going[j] - Mine;
			Draws += Counts * FMath::Square(Theirs | Way);
			Spans += Counts * Squared;
			Past -= Theirs * Counts;
			PastOf += Counts;
		}
		PastNear[i] = Past / PastOf;
		const FWalls Walls = WallsOf(i);
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			// (a solid as if the liquid went on behind its surface)
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			const float X = FMath::Clamp(Touch.Distance * Per, 0.f, 1.f), X2 = X * X, Part = Walls.Counts[w];
			Pushes += Touch.Faces * (30.f * Whole * Part * (1.f / 30.f - X2 / 3.f + X2 * X * 2.f / 3.f - X2 * X2 * 0.5f + X2 * X2 * X * 2.f / 15.f));
			Round -= Touch.Faces * (FSomaFluidWall(X).Through * Part);
		}
		// (how fast it is drawn out, as a share of its length a second: in a string of it just how fast that grows)
		const float Drawn = FMath::Sqrt(5.f * Draws / Spans);
		FVector3f Goes = Pushes * (6.f * Drawn * Dt * Own / Whole);
		if (const float Side = Round.Size(); Side > 1.e-3f)
		{
			Goes -= Round * ((Goes | Round) * PressOpen[i] / (Side * Side));
		}
		Shift[i] = Goes.GetClampedToMaxSize(0.1f * Own);
	});
	for (int32 i = 0; i < Count; ++i)
	{
		KeepsOut(i, Shift[i]);
		if (IsGiven(i))
		{
			continue;
		}
		// (how far the corrections of this step have moved the particle, and how far it goes past its neighbours without what they have undone)
		const FVector3f Pushed = Next[i] - Unparted[i], Goes = PastNear[i] * Dt;
		const float Driven = (PressedFirst[i] + Pressed[i]) * Dt / FMath::Square(Own);
		const FVector3f Undone = Pushed * (FMath::SmoothStep(2.f, 4.f, Driven) * FMath::Clamp(-(Goes | Pushed) / FMath::Max(Pushed.SizeSquared(), 1.e-12f), 0.f, 1.f)), Past = Goes + Undone;
		Moved[i] += (Undone + Past.GetClampedToMaxSize(Far) - Past) * (1.f - PressOpen[i]);
	}
}

void FSomaFluidSolver::Leans(const FSomaFluidSolids& Solids)
{
	// Whose push it is that a particle feels. One right at a solid leans on that; any other on what the one next to it leans on that is
	// nearest to it, going through the liquid from one to the next. They ask one another so many rounds a step, and go on from what they had in
	// the last step: that an orb of liquid has struck something is known all through it within a few steps, as soon as it is felt. What has
	// come off again and flies free forgets it within a few frames, for then nobody has it at first hand.
	// (Worked out from the pressure at the solid, as one would, the push came out at 1.4 to 1.6 times what an orb had brought: what the
	// pressure does to a particle's speed is worked out for the liquid to keep its volume, and is not what a particle hands to those next to it to the
	// last bit where it falls off as steeply as it does in a blow. What a particle has lost there is no doubt about.)
	const int32 Count = Num();
	const float Touching = Spacing;
	if (LeansOn.Num() != Count || LeansFar.Num() != Count)
	{
		LeansOn.Init(0, Count);
		LeansFar.Init(1.e9f, Count);
	}
	LeantOn.SetNumUninitialized(Count, EAllowShrinking::No);
	LeantFar.SetNumUninitialized(Count, EAllowShrinking::No);
	for (int32 Round = 0; Round < LeanRounds; ++Round)
	{
		Swap(LeansOn, LeantOn);
		Swap(LeansFar, LeantFar);
		ParallelFor(TEXT("SomaFluidLeans"), Count, 1024, [this, &Solids, Touching](int32 i)
		{
			const FSomaFluidTouch& Touch = Touches[i];
			const bool bTouches = Touch.Solid != INDEX_NONE && Touch.Distance < Touching;
			float Least = bTouches ? Touch.Distance : 1.e9f;
			int32 By = INDEX_NONE;
			const FVector3f P = At[i];
			const int32* Mine = &Near[i * MostNear];
			for (int32 k = 0; k < NearNum[i]; ++k)
			{
				const int32 j = Mine[k];
				if (const float Far = LeantFar[j] + FVector3f::Dist(P, At[j]); Far < Least)
				{
					Least = Far;
					By = j;
				}
			}
			LeansFar[i] = Least;
			LeansOn[i] = By != INDEX_NONE ? LeantOn[By] : bTouches ? Solids.PartOf(Touch) : 0;
		});
	}
}

void FSomaFluidSolver::PushesBack(float Dt)
{
	const float Most = LeansThrough * Spacing, Falls = Gravity.Size() * Dt;
	const FVector3f Down = Gravity.GetSafeNormal();
	for (int32 i = 0, Count = Num(); i < Count; ++i)
	{
		if (LeansOn[i] <= 0 || LeansOn[i] >= PushOf.Num() || LeansFar[i] >= Most)
		{
			continue;
		}
		// What lies on a part and is at rest there loses in each step just what gravity gives it: that is its weight. So as much of what it
		// loses downward is left out (CoatWeighs) for all that lies within a few particles of the solid, a coat, a film, a puddle round a
		// foot, and for what a pull holds up, however deep it is; and that wholly up to twice as much, or what still trembles in a coat would be a
		// push. Of what is stopped as it comes down it is next to nothing, and of what falls past it is nothing at all.
		const float Loses = Lost[i] | Down;
		const float Rests = (Loses <= 2.f * Falls ? FMath::Max(Loses, 0.f) : FMath::Lerp(Loses, Falls, FMath::SmoothStep(2.f * Falls, 3.f * Falls, Loses)))
			* FMath::Max(1.f - FMath::SmoothStep(3.f * Spacing, 6.f * Spacing, LeansFar[i]), Upheld[i]) * (1.f - CoatWeighs);
		const FSomaFluidStuff& Stuff = StuffOf(i);
		const float Mass = Volume() * Stuff.Density * Stuff.Hits;
		const FVector3f Gives = (Lost[i] - Down * Rests) * Mass, Turns = (LostTurns[i] - (At[i] ^ Down) * Rests) * Mass;
		FPush& Push = PushOf[LeansOn[i]];
		Push.Push[0] += Gives.X;
		Push.Push[1] += Gives.Y;
		Push.Push[2] += Gives.Z;
		Push.Turns[0] += Turns.X;
		Push.Turns[1] += Turns.Y;
		Push.Turns[2] += Turns.Z;
		Push.Brings += Gives | (Going[i] + Lost[i]);
	}
}

void FSomaFluidSolver::KeepsOut(int32 Index, const FVector3f& By)
{
	if (IsSet(Index))
	{
		// (it stays, also where something solid has come into it)
		return;
	}
	// (Out of the one can be into another, where the two are nearer to each other than square: a few times round leaves
	// next to nothing of that. How far off each solid it is then is kept with them.)
	const float Stand = Stands();
	FSomaFluidTouch* Is[MostWalls];
	int32 Has = 0;
	if (Touches[Index].Solid != INDEX_NONE)
	{
		Is[Has++] = &Touches[Index];
	}
	for (int32 n = 0; n < MostWalls - 1; ++n)
	{
		if (FSomaFluidTouch& Each = AlsoTouches[(MostWalls - 1) * Index + n]; Each.Solid != INDEX_NONE)
		{
			Is[Has++] = &Each;
		}
	}
	FVector3f Goes = By;
	for (int32 n = 0; n < (Has > 1 ? 3 * Has : Has); ++n)
	{
		const FSomaFluidTouch& Touch = *Is[n % Has];
		Goes += Touch.Faces * FMath::Max(Stand - (Touch.Distance + (Goes | Touch.Faces)), 0.f);
	}
	Next[Index] += Goes;
	for (int32 n = 0; n < Has; ++n)
	{
		Is[n]->Distance += Goes | Is[n]->Faces;
	}
}

float FSomaFluidPull::ShareAt(const FVector3f& P, float Before, FVector3f& OutOff, float& OutWide, FVector3f& OutGoes) const
{
	float Least = 1.e18f;
	for (const FRod& Rod : Rods)
	{
		const FVector3f From = Rod.A - Rod.GoesA * Before, Along = Rod.B - Rod.GoesB * Before - From;
		const float Long = Along.SizeSquared(), T = Long > 1.e-6f ? FMath::Clamp(((P - From) | Along) / Long, 0.f, 1.f) : 0.f;
		const float Wide = FMath::Max(FMath::Lerp(Rod.WideA, Rod.WideB, T), 0.1f);
		const FVector3f Off = P - (From + Along * T);
		if (const float Share = Off.SizeSquared() / FMath::Square(Wide); Share < Least)
		{
			Least = Share;
			OutWide = Wide;
			OutOff = Off;
			OutGoes = Rod.GoesA + (Rod.GoesB - Rod.GoesA) * T;
		}
	}
	return FMath::Sqrt(Least);
}

bool FSomaFluidPull::Reaches(const FVector3f& P, float Before) const
{
	FVector3f Off, Goes;
	float Wide;
	return ShareAt(P, Before, Off, Wide, Goes) < Loses;
}

FVector3f FSomaFluidPull::On(const FVector3f& P, const FVector3f& Speed, const FVector3f& Gravity, float Dt, float Before) const
{
	FVector3f Off = FVector3f::ZeroVector, Goes = FVector3f::ZeroVector;
	float Wide = 1.f;
	const float Share = ShareAt(P, Before, Off, Wide, Goes);
	if (Share >= Loses)
	{
		return Speed;
	}
	// (it lets go over the last third of its reach: let go of at once, what is thrown off the liquid's edge would be cut from it there)
	const float Holds = FMath::Min(1.f, (Loses - Share) / (0.3f * Loses));
	const float Stiff = FMath::Min(2.f * Worth / FMath::Square(Wide), Most / FMath::Max(Off.Size(), 1.e-4f));
	const FVector3f Then = (Speed - Goes - Gravity * (Carries * Dt) - Off * (Stiff * Dt)) / (1.f + Drag * Dt + Stiff * Dt * Dt);
	return Speed + (Then + Goes - Speed) * Holds;
}

int32 FSomaFluidSolver::HeldBy(int32 Index) const
{
	for (int32 n = 0; n < Pulls.Num(); ++n)
	{
		if (Pulls[n].bHolds && Pulls[n].IsOn(Kind[Index]) && Pulls[n].Reaches(At[Index]))
		{
			return n;
		}
	}
	return INDEX_NONE;
}

void FSomaFluidSolver::Substep(float Dt, const FSomaFluidSolids& Solids, int32 Which, int32 Of)
{
	const int32 Count = Num();
	if (Count == 0 || Dt <= 1.e-6f)
	{
		return;
	}
	const float Far = Reach(), Over = 1.f / Far;
	// (one over how far a particle feels another, and that squared: what a distance is told by where it counts)
	const float Per = 0.6f / Spacing, PerSquared = FMath::Square(Per);
	// (Where the step's time goes, for the trace: 0 finding neighbours, 1 bareness, gravity and cohesion, 2 setting
	// up the evening out of speeds, 3 its rounds, 5 the pressure, 4 moving and what is solid, 6 crowding, 7 the rest.)
	double SpentAt = FPlatformTime::Seconds();
	const auto Spend = [this, &SpentAt](int32 Slot)
	{
		const double SpentNow = FPlatformTime::Seconds();
		Spent[Slot] += SpentNow - SpentAt;
		SpentAt = SpentNow;
	};
	Rests();
	SeesStrands();
	Next.SetNumUninitialized(Count, EAllowShrinking::No);
	Shift.SetNumUninitialized(Count, EAllowShrinking::No);
	Was.SetNumUninitialized(Count, EAllowShrinking::No);
	Evened.SetNumUninitialized(Count, EAllowShrinking::No);
	Lambda.SetNumUninitialized(Count, EAllowShrinking::No);
	Lost.SetNumUninitialized(Count, EAllowShrinking::No);
	LostTurns.SetNumUninitialized(Count, EAllowShrinking::No);
	Upheld.SetNumUninitialized(Count, EAllowShrinking::No);
	ThickNow.SetNumUninitialized(Count, EAllowShrinking::No);
	for (int32 i = 0; i < Count; ++i)
	{
		ThickNow[i] = ThickOf(i);
	}
	if (Crowded.Num() != Count)
	{
		Crowded.Init(1.f, Count);
	}
	Shearing.SetNumUninitialized(Count, EAllowShrinking::No);
	if (Sheared.Num() != Count)
	{
		Sheared.Init(FVector3f::ZeroVector, Count);
	}
	if (FilmThick.Num() != Count)
	{
		FilmThick.Init(Spacing, Count);
	}
	// Where each is, and what lies round it, as the last step left it (found afresh if particles have been put in
	// or taken away since); and how bare it lies there.
	FMemory::Memcpy(Next.GetData(), At.GetData(), sizeof(FVector3f) * Count);
	Bared.SetNumUninitialized(Count, EAllowShrinking::No);
	if (NearNum.Num() != Count || Near.Num() < Count * MostNear || NearWays.Num() != Count)
	{
		FindNeighbours();
	}
	Spend(0);
	// How bare is told by which side of a particle is open, not by how many lie round it: the surface tension draws those at
	// the surface close together along it, and told by how many there are, they were soon no longer bare, and the pull gone:
	// a drop of honey drawn long stopped halfway to being round, the sooner the finer the particles, and the underside of a
	// coat of it stayed ragged. (A solid counts as a layer of the liquid under its surface would: one that lies on a solid,
	// with others round it, is as bare as one in the top layer of a pool, which is what it is.)
	BaredFlat.SetNumUninitialized(Count, EAllowShrinking::No);
	Rises.SetNumUninitialized(Count, EAllowShrinking::No);
	ParallelFor(TEXT("SomaFluidBared"), Count, 1024, [this, Over](int32 i)
	{
		const FVector3f P = Next[i];
		const int32* Mine = &Near[i * MostNear];
		float Lies = 0.f;
		FVector3f Round = FVector3f::ZeroVector;
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const FVector3f Off = Next[Mine[k]] - P;
			const float Length = FMath::Max(Off.Size(), 1.e-4f), With = SomaFluidSides(FMath::Square(Length * Over));
			Lies += With;
			Round += Off * (With / Length);
		}
		const FWalls Walls = WallsOf(i);
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			// (across a gap no wider than a particle as if it touched: as in Presses)
			const FSomaFluidTouch& Touch = *Walls.Is[w];
			const float Truly = FMath::Max(Touch.Distance, 0.f) * Over;
			const FSomaFluidWall Wall(Truly <= 0.3f ? Truly : 0.3f + (Truly - 0.3f) * FMath::SmoothStep(0.6f, 0.85f, Truly));
			Lies += Wall.Lies * Walls.Counts[w];
			Round -= Touch.Faces * (Wall.Through * Walls.Counts[w]);
		}
		// (what is wanting to one side, as a share of what is at a level surface; and what is wanting all round, as a
		// share of what is in a thread of single particles)
		const float Side = Round.Size();
		BaredFlat[i] = SomaFluidStripFlat * Side / SomaFluidOpenSide;
		Bared[i] = FMath::Min(BaredFlat[i] + FMath::Clamp((SomaFluidWhole - Lies - 2.f * Side) / SomaFluidOpenRound, 0.f, 1.f), 1.f);
		// (and how fast the last step left it going out that way: PressSets)
		Rises[i] = Side > 1.e-3f ? -(Going[i] | Round) / Side : 0.f;
	});
	const float Top = TopSpeed;
	const FVector3f Pull = Gravity;
	// The order of a step. First what acts on the liquid changes its speeds: gravity, and its surface tension.
	// Then the speeds are evened out by how hard the liquid is to shear, with what it lies on holding it. Then it
	// moves, and last what is crowded is parted and kept out of what is solid. (Moved first and evened out after,
	// thick liquid of fine particles went a step's free fall into itself each step, nearly half a particle's width
	// at two steps a frame and a millimetre and a half, before anything held it; what parts the crowd answered
	// that, and the two threw it about.)
	// (how much of what the last step's evening out did is laid on before this step's: no more than a step's fall, and a little over)
	const float Lays = 1.1f * Pull.Size() * Dt;
	// What is drawn toward its own middle (FSomaFluidPull::bToItsMiddle): where that is as the step begins, and how all of it together would go by its weight alone. It is reckoned here, in each step.
	// Told from outside it would be a frame old: at thirty frames a second a blob was driven about by its own pull so, or pressed flat by it. And what it does to all of it together is nothing.
	struct FMiddle
	{
		int32 Of = INDEX_NONE;
		FVector3f At = FVector3f::ZeroVector, Goes = FVector3f::ZeroVector;
		float Stiff = 0.f;
	};
	TArray<FMiddle, TInlineAllocator<8>> Middles;
	int16 MiddleOf[256];
	for (int32 n = 0; n < Pulls.Num(); ++n)
	{
		if (!Pulls[n].bToItsMiddle || Pulls[n].Rods.Num() == 0)
		{
			continue;
		}
		if (Middles.Num() == 0)
		{
			FMemory::Memset(MiddleOf, 0xff, sizeof(MiddleOf));
		}
		for (int32 k = 0; k < 256; ++k)
		{
			if (Pulls[n].IsOn(k))
			{
				MiddleOf[k] = int16(Middles.Num());
			}
		}
		Middles.AddDefaulted_GetRef().Of = n;
	}
	const bool bMiddles = Middles.Num() > 0;
	if (bMiddles)
	{
		struct FSum
		{
			FVector At = FVector::ZeroVector, Goes = FVector::ZeroVector;
			int32 Has = 0;
		};
		TArray<FSum, TInlineAllocator<8>> Sums;
		Sums.SetNum(Middles.Num());
		for (int32 i = 0; i < Count; ++i)
		{
			if (const int32 m = MiddleOf[Kind[i]]; m >= 0 && !IsGiven(i) && Pulls[Middles[m].Of].Reaches(At[i], PullsFrom))
			{
				Sums[m].At += FVector(At[i]);
				Sums[m].Goes += FVector(Going[i]);
				++Sums[m].Has;
			}
		}
		for (int32 m = 0; m < Middles.Num(); ++m)
		{
			const FSomaFluidPull& Each = Pulls[Middles[m].Of];
			const double Share = 1.0 / double(FMath::Max(Sums[m].Has, 1));
			Middles[m].At = FVector3f(Sums[m].At * Share);
			Middles[m].Goes = FVector3f(Sums[m].Goes * Share) + Pull * Dt;
			Middles[m].Stiff = 2.f * Each.Worth / FMath::Square(FMath::Max(Each.Rods[0].WideA, 0.1f));
		}
	}
	ParallelFor(TEXT("SomaFluidPulled"), Count, 4096, [this, Dt, Top, Pull, Lays, bMiddles, &Middles, &MiddleOf](int32 i)
	{
		if (IsGiven(i))
		{
			// (it goes on as it was sent, and falls for the part of the step that it is out; and what is set stays, whatever pulls at it)
			Going[i] += Pull * (InPipe(i) ? FMath::Max(Age[i] + Dt, 0.f) : 0.f);
			Was[i] = Evened[i] = Going[i];
			Lost[i] = LostTurns[i] = FVector3f::ZeroVector;
			Upheld[i] = 0.f;
			return;
		}
		FVector3f Speed = Going[i] + Pull * Dt;
		const FVector3f Falls = Speed.GetClampedToMaxSize(Top);
		// (what draws it to a place is a force from outside as its weight is, and goes with it)
		for (const FSomaFluidPull& Each : Pulls)
		{
			if (!Each.bToItsMiddle && Each.IsOn(Kind[i]))
			{
				Speed = Each.On(At[i], Speed, Pull, Dt, PullsFrom);
			}
		}
		if (const int32 m = bMiddles ? int32(MiddleOf[Kind[i]]) : int32(INDEX_NONE); m >= 0 && Pulls[Middles[m].Of].Reaches(At[i], PullsFrom))
		{
			// (by where it is at the step's end, as with the others, so that it doesn't swing up. All of it alike: only so do these add up to nothing.)
			const FMiddle& Is = Middles[m];
			Speed = Is.Goes + (Speed - Is.Goes - (At[i] - Is.At) * (Is.Stiff * Dt)) / (1.f + Is.Stiff * Dt * Dt);
		}
		if (const float Fast = Speed.SizeSquared(); Fast > Top * Top)
		{
			Speed *= Top / FMath::Sqrt(Fast);
		}
		Going[i] = Speed;
		Was[i] = Speed;
		// (What it pushes others with goes by the speed it has and its weight gives it, and not by what a pull does to it: a creature of liquid that holds
		// itself together beside somebody pushes nobody by that. But
		// whether a pull holds it up is kept: PushesBack.)
		Lost[i] = Falls;
		Upheld[i] = FMath::Min((Speed - Falls).Size() / FMath::Max(Pull.Size() * Dt, 1.e-6f), 1.f);
		// (what the evening out of speeds is begun from: see below)
		Evened[i] = Speed + Sheared[i].GetClampedToMaxSize(Lays);
	});
	// What holds the liquid together: its surface tension, put where it is, at the surface. (A pull between every
	// two particles in reach of each other, as between molecules, is mostly spent holding the body of the liquid
	// in on itself: every particle at the surface is drawn inward by all that lie under it, many times as hard as
	// surface tension ever moves anything, what parts the crowd has to hold against that, and with fine particles
	// and a step of a game's length the two throw the liquid about between them.)
	// It is worked out as a change of speed and laid on before the speeds are evened out (below), not as a move:
	// so in a liquid that is hard to shear it does what surface tension does there, and no more in a step than the
	// liquid lets it, however fine the particles and however long the step.
	// (What is still in the pipe it comes out of draws on what has left it, and is not drawn itself: the pipe
	// holds it.)
	// Two particles next to each other that both lie bare are joined by a strip of the liquid's surface, and it draws them together with the
	// surface tension times half the way round the liquid between them (their volume over how far apart they
	// are: so for a thread of single particles it is exactly what a thread of the liquid pulls with along itself,
	// surface tension times half its girth, and the harder the thicker the thread: a thread that has begun to thin
	// somewhere thins there, and parts). Particles with liquid all round them draw on nothing. A level surface
	// then pulls on nothing either; a curved one presses on what is under it as a stretched skin does; a hanging
	// mass is held in its skin, and the skin by what it hangs from: one that lies bare next to a solid the liquid
	// wets is drawn to the solid as to another bare one.
	// The pull is told as the liquid's Coheres: 1 is a surface tension over density of 109 cm3 a second squared
	// (honey's 0.55 is 60; real honey has about 50, water 72).
	// Two that both lie on a solid the liquid wets are not joined so: what the liquid gains by covering the solid is
	// what its surface would gain by drawing in, and a coat of it stays a coat.
	// A strip of a level surface is as wide as its two lie far apart by 0.577, so that such a
	// surface pulls as hard with its particles drawn close together as with them apart: a surface tension is the same
	// however much of the surface there is.
	const float Strip = 109.f * Dt * FMath::Sqrt(UE_PI);
	Tensed.SetNumUninitialized(Count, EAllowShrinking::No);
	ShearAcross.SetNumUninitialized(Count * MostNear, EAllowShrinking::No);
	ParallelFor(TEXT("SomaFluidTogether"), Count, 512, [this, Strip, Dt](int32 i)
	{
		FVector3f Sum = FVector3f::ZeroVector;
		float* Acrosses = &ShearAcross[i * MostNear];
		FMemory::Memzero(Acrosses, sizeof(float) * MostNear);
		if (IsGiven(i))
		{
			Tensed[i] = Sum;
			return;
		}
		const FVector3f P = Next[i];
		const float Holds = StuffOf(i).Coheres;
		const int32* Mine = &Near[i * MostNear];
		const float Bare = Bared[i];
		if (Bare > 0.f)
		{
			const float Own = Spacing, Mass = Volume();
			const bool bOn = Touches[i].Solid != INDEX_NONE && Touches[i].Distance < 0.95f * Own;
			for (int32 k = 0; k < NearNum[i]; ++k)
			{
				const int32 j = Mine[k];
				// (both at the surface; and the strip between them is that of the barer: a thread pulls on the
				// body of liquid it hangs from as hard as on itself)
				const float Joins = FMath::SmoothStep(0.f, 0.25f, FMath::Min(Bare, Bared[j]));
				if (Joins <= 0.f || (bOn && Touches[j].Solid != INDEX_NONE && Touches[j].Distance < 0.95f * Own))
				{
					continue;
				}
				const FVector3f Off = Next[j] - P;
				const float Squared = Off.SizeSquared();
				if (Squared >= FMath::Square(1.4f * Own) || Squared <= 1.e-10f)
				{
					continue;
				}
				// (to nothing between a little over a particle's width apart and the end of the strip's reach; and
				// two that have come close draw no harder than two half a width apart)
				const float Length = FMath::Sqrt(Squared), Eases = 1.f - FMath::SmoothStep(1.15f * Own, 1.4f * Own, Length);
				const float HalfRound = FMath::Sqrt(Mass / FMath::Max(Length, 0.5f * Own));
				const float Wide = Joins * (0.5f * (BaredFlat[i] + BaredFlat[j]) * Length + FMath::Max(Bare - BaredFlat[i], Bared[j] - BaredFlat[j]) * HalfRound);
				const float Draws = 0.5f * (Holds + StuffOf(j).Coheres) * Wide * Eases / Mass;
				Sum += Off * (Draws / Length);
				// (drawn together so, the two are as if on a string between them, that pulls the harder the longer it
				// is. In a step as long as this what they weigh is little against it: what it pulls with where they are
				// at the step's beginning would throw them past where they come to rest, a little further each step, and
				// a drop of water shook itself to bits. So how the pull changes as they move is worked out for the step's
				// end, together with how hard the liquid is to shear: Shears. Hysing, A New Implicit Surface Tension
				// Implementation for Interfacial Flows, 2006, has it so.)
				Acrosses[k] = Draws * Strip * Dt / FMath::Max(Length, 0.5f * Own);
			}
			const FWalls Walls = WallsOf(i);
			for (int32 w = 0; w < Walls.Num; ++w)
			{
				const FSomaFluidTouch& Touch = *Walls.Is[w];
				// (the solid, as a bare particle half a width under its surface)
				const float Length = FMath::Max(Touch.Distance, 0.f) + 0.5f * Own;
				if (Length < 1.4f * Own)
				{
					const float Eases = 1.f - FMath::SmoothStep(1.15f * Own, 1.4f * Own, Length);
					Sum -= Touch.Faces * (Holds * FMath::Min(2.f * StuffOf(i).Clings, 1.f) * Bare * Eases * FMath::Sqrt(Mass / FMath::Max(Length, 0.5f * Own)) / Mass);
				}
			}
		}
		Tensed[i] = Sum * Strip;
	});
	// Speeds are evened out between neighbours by how hard the liquid is to shear: worked out for the end of the
	// step (thick honey holds far harder than a step this long could take otherwise), in a few rounds. What lies
	// on a solid is held back by it in the same rounds, as hard as a layer of the liquid one particle thick is held
	// by what it lies on: so honey creeps on a wall and is slow to let go of it, and a coat of it several particles
	// deep is held through its own layers, each by the one under it, as a real coat is.
	// A few rounds even out what differs from one particle to the next, and leave nearly untouched what a whole
	// coat does together: and sliding is that. So the rounds (Shears) are not begun from the speeds as they stand, but from
	// those with what the rounds of the last step did to each particle laid on (Sheared): where the liquid creeps
	// steadily that is the answer already, and the rounds only mend what has changed since. (Begun from the speeds
	// as they stood, with the solid's hold laid on after the rounds, only the layer next to the solid was ever
	// held by it, and it has only so much speed to lose in a step: a coat of thick honey two particles deep ran at
	// 10 cm a second where honey of that depth runs at 2, three deep at 26 for 5, and hardly any slower however
	// thick the honey was made. Taken into rounds begun from the speeds as they stood, the hold of the skin came
	// out at a quarter of what it is.) What falls free loses nothing by it: nothing was done to it in the last
	// step, and nothing is laid on. And no more is laid on than a step's fall, which is all that liquid creeping
	// steadily has done to it in a step: a particle of a stream that comes down on liquid is stopped by the
	// rounds within the step, and with all of that laid on it again in the next (as fast again, the other
	// way) it handed that speed to whatever lay next to it with little else round it: honey poured on a heap
	// of honey threw particles five metres up.
	// How hard two particles hold each other's speed goes by how much of the liquid lies round each (the sum that
	// stands for the liquid's own spread there), not by how much would lie round it in the midst of the liquid:
	// one at the liquid's edge, or in a neck of it a particle wide, has few others to be held by, and counted as
	// if it had them all it was held a quarter as hard as a neck of honey holds, and dropped away from the liquid
	// over it at once. And no two hold each other harder than a thread of the liquid of one particle would, drawn
	// out between them (three times how hard it is to shear, over the square of how far apart they are).
	// The solid holds a film the harder the thinner the film is there, as the square of its thickness (FilmThick,
	// which is what the layer is drawn at: a particle with others all round it on the solid is a layer a particle
	// deep, one on its own is its volume spread over the bare patch round it, a millimetre): honey that has
	// thinned out as it spread hardly creeps, where a layer of it a particle deep runs a hand's breadth in ten
	// seconds. (Held alike however thin, a coat of honey went on over a face at the pace of its thickest part
	// until it had run off.)
	// What that comes to is one set of equations for all the speeds at once (each particle's speed at the end of
	// the step is its own as it stood and those of its neighbours and of the solid under it, each by its weight),
	// and it is solved as such, by conjugate gradients: until no particle's speed is out by more than a fiftieth
	// of what gravity adds in the step, or so many rounds are done. (Rounds that each only set every particle to
	// the weighted mean of what its neighbours had the round before carry the hold of a solid, or of the liquid
	// above, one particle further each: five of them and a lump of honey that hangs under something is stiff
	// within itself and falls freely as a whole, where honey lets itself down slowly from what it hangs by.)
	Spend(1);
	PressSets(Dt);
	StrandsGo(Dt);
	Presses(Dt, true);
	Spend(5);
	Shears(Dt);
	Spend(3);
	Presses(Dt, false);
	Spend(5);
	// Each is moved by its speed and by gravity, and stopped at the first solid in its way: a fast one is looked
	// for along its way every so far, so that it does not go through anything between two steps. Stopped, it goes
	// on along the solid with what is left of its way.
	// The liquid is in the way of a fast one as well, from where the two meet. Left to go its step's length it would
	// end deep among the others (a stream comes down three to eight particles' width in a step), and what parts them
	// again would throw them out as fast as it came. So from there it goes on with the one it met: no nearer to it, and
	// past it the less the harder the liquid is to shear over a step (as the evening out of speeds has it). That is
	// about where it is, not how fast it goes: its speed is left to the pressure of the next step, which hands its push on to
	// the others and turns the stream aside. (Stopped dead where they met, with its speed gone, it was in the way of the one
	// behind it in turn: the jam ran up the stream from where it landed, and a jet of motor oil was all lumps.)
	Bucketed(At);
	const uint32 Mask = uint32(BucketStart.Num() - 2);
	Moved.SetNumUninitialized(Count, EAllowShrinking::No);
	// (What lies on a solid is taken along by it a step at a time, and is where it is next to the rest of the liquid. To the solids, which
	// are where they are at the frame's end from the first step on, it is ahead of that by what is left of its way with them. Taken along the
	// whole frame's way before the steps, it was that far from the liquid next to it that is not taken along for as long as the steps took: at
	// 15 cm a second more than half a particle's width, and honey drawn up out of a pool was cut through there at the first pull.)
	const float LeftFrom = 1.f - float(Which) / float(Of), LeftTo = 1.f - float(Which + 1) / float(Of);
	ParallelFor(TEXT("SomaFluidMove"), Count, 256, [this, &Solids, Dt, Far, Over, Mask, LeftFrom, LeftTo](int32 i)
	{
		const FVector3f Speed = Going[i];
		if (InPipe(i))
		{
			// (straight on, with nothing in its way; and by as much as it falls once it is out)
			const float Out = FMath::Max(Age[i] + Dt, 0.f);
			Next[i] = At[i] + Speed * Dt - Gravity * (Out * (Dt - Out));
			Touches[i] = FSomaFluidTouch();
			LooksRound(i, Next[i], Solids);
			Moved[i] = Next[i];
			return;
		}
		if (IsSet(i))
		{
			// (it stays where it is, whatever comes at it. Only what is solid next to it is looked for: it is drawn by that)
			Next[i] = Moved[i] = At[i] + Speed * Dt;
			Touches[i] = FSomaFluidTouch();
			Solids.Nearest(Next[i], Next[i], Far, Touches[i]);
			LooksRound(i, Next[i], Solids);
			return;
		}
		// (one that lies on a solid is taken along with it, and moves on it by what it goes faster or slower than the solid)
		const FVector3f Ahead = CarriedOn[i] * LeftFrom, With = CarriedOn[i] * (LeftFrom - LeftTo);
		const FVector3f Start = At[i] + Ahead, Move = (Speed - Carried[i]) * Dt;
		const float Long = Move.Size();
		const float Own = Spacing;
		const float Stiff = 3.f * ThickNow[i] * Dt / (Own * Own);
		FSomaFluidTouch Touch;
		FVector3f Kept = FVector3f::ZeroVector;
		// The first of the others it meets on its way from a place it is at so far into the step (0 to 1), each taken to
		// go on as it goes: how far into the step the two are as far apart as particles lie that touch. Not one it is
		// next to already, nor one it only passes.
		// (all as it is itself: ahead of where it is, and without what it is taken along by)
		const auto Lies = [this, &Ahead](int32 j) { return At[j] + Ahead; };
		const auto GoesOn = [this, &With, Dt, LeftFrom, LeftTo](int32 j) { return (Going[j] - Carried[j]) * Dt + CarriedOn[j] * (LeftFrom - LeftTo) - With; };
		const auto Meets = [this, i, Over, Mask, Own, &Lies, &GoesOn, &Ahead](const FVector3f& From, const FVector3f& Way, float Since, const FVector3f& Ends, int32& OutMet)
		{
			float First = 2.f;
			const FVector3f About = Ends - Ahead;
			const int32 X = FMath::FloorToInt32(About.X * Over), Y = FMath::FloorToInt32(About.Y * Over), Z = FMath::FloorToInt32(About.Z * Over);
			uint32 Seen[27];
			int32 NumSeen = 0;
			for (int32 z = Z - 1; z <= Z + 1; ++z)
			{
				for (int32 y = Y - 1; y <= Y + 1; ++y)
				{
					for (int32 x = X - 1; x <= X + 1; ++x)
					{
						const uint32 Bucket = SomaFluidBucket(x, y, z) & Mask;
						bool bSeen = false;
						for (int32 s = 0; s < NumSeen; ++s)
						{
							bSeen |= Seen[s] == Bucket;
						}
						if (bSeen)
						{
							continue;
						}
						Seen[NumSeen++] = Bucket;
						for (int32 k = BucketStart[Bucket]; k < BucketStart[Bucket + 1]; ++k)
						{
							// (others whose cells share a bucket with these are not looked at: whether they do goes by how many there are)
							const int32 j = Sorted[k];
							if (j == i || FMath::Abs(FMath::FloorToInt32(At[j].X * Over) - X) > 1 || FMath::Abs(FMath::FloorToInt32(At[j].Y * Over) - Y) > 1 || FMath::Abs(FMath::FloorToInt32(At[j].Z * Over) - Z) > 1)
							{
								continue;
							}
							const FVector3f Theirs = GoesOn(j), Off = From - Lies(j) - Theirs * Since;
							const float Parted = Off.SizeSquared(), Touching = 0.85f * Own;
							if (Parted <= Touching * Touching)
							{
								continue;
							}
							const FVector3f Gains = Way - Theirs;
							const float Closes = -(Off | Gains), Fast = Gains.SizeSquared();
							if (Closes < 0.25f * Own * FMath::Sqrt(Parted) || Fast < 1.e-8f)
							{
								continue;
							}
							const float Root = Closes * Closes - Fast * (Parted - Touching * Touching);
							if (Root <= 0.f)
							{
								continue;
							}
							if (const float When = Since + (Closes - FMath::Sqrt(Root)) / Fast; When < First)
							{
								First = When;
								OutMet = j;
							}
						}
					}
				}
			}
			return First;
		};
		// Its way is gone in bits no longer than it is wide: out of what is solid as soon as it comes to it, and on along
		// that, up to the next. (Asked only where it had come to at the end, a stream went clean through a floor of a
		// centimetre, and what ran along the floor through the wall at the end of it.) A last hair of its way goes with the
		// bit before it. (Left out, it was missing from every step of whatever went a little more than a whole number of
		// widths in each: that was braked to just that number, 360 cm/s or twice or three times that with particles of 3 cm
		// at 120 steps a second, and a jet that flew nearly level swayed behind it from 10 m on.)
		constexpr float Hair = 0.01f;
		const float Stand = Stands();
		FVector3f Here = Start, Way = Move;
		float Since = 0.f;
		bool bMeets = Long > 0.5f * Own;
		for (int32 Hop = 0; Hop < MostHops && Since < 1.f; ++Hop)
		{
			const float Rests = Way.Size() * (1.f - Since);
			if (Hop > 0 && Rests < Hair * Own)
			{
				break;
			}
			float Until = Hop == MostHops - 1 || Rests <= (1.f + Hair) * Own ? 1.f : Since + (1.f - Since) * (Own / Rests);
			FVector3f To = Here + Way * (Until - Since);
			int32 Met = INDEX_NONE;
			if (const float First = bMeets ? Meets(Here, Way, Since, To, Met) : 2.f; First <= Until)
			{
				Until = FMath::Max(First, Since);
				To = Here + Way * (Until - Since);
			}
			else
			{
				Met = INDEX_NONE;
			}
			Touch = FSomaFluidTouch();
			if (Solids.Nearest(To, Here, Far, Touch) && Touch.Distance < Stand)
			{
				To += Touch.Faces * (Stand - Touch.Distance);
				Touch.Distance = Stand;
				Way -= Touch.Faces * FMath::Min((Way - (Touch.Going - Carried[i]) * Dt) | Touch.Faces, 0.f);
			}
			Here = To;
			Since = Until;
			if (Met != INDEX_NONE)
			{
				// (it goes on with the one it has met, no nearer to it, and past it as far as the liquid lets it: thick
				// liquid hardly. How fast it is is none of this: that it keeps.)
				const FVector3f Theirs = GoesOn(Met);
				const FVector3f Line = (Here - Lies(Met) - Theirs * Since).GetSafeNormal(1.e-12f, FVector3f::UpVector);
				FVector3f Past = Way - Theirs;
				Past = (Past - Line * FMath::Min(Past | Line, 0.f)) / (1.f + Stiff);
				Kept = (Way - Theirs - Past) * (1.f - Since);
				Way = Theirs + Past;
				bMeets = false;
			}
		}
		FVector3f Ends = Here;
		if (const FSomaFluidTouch& Had = Touches[i]; Had.Solid != INDEX_NONE && Had.Distance < Far && Touch.Solid != INDEX_NONE)
		{
			// What runs along a bent solid keeps to it. Going straight on for a step it would be off it, by more than its own
			// width where it is quick; but no air gets in under it, and the suction bends its way round with the solid. That
			// is so up to where the suction would draw the air in under the film's edge: twice its surface tension over how
			// thick it is. So a film goes round a limb to where it hangs lowest, and a thick fast jet shoots off. (How fast it
			// draws away from the solid of itself is not touched: that is the pressure's affair.)
			const float To = FMath::Max(Had.Distance + ((Speed - Had.Going) | Had.Faces) * Dt, Stands());
			if (Touch.Distance > To)
			{
				const float Thick = FMath::Max(FilmThick[i], 0.158f * Own);
				const float Bends = FMath::Min(Touch.Distance - To, 2.f * 109.f * StuffOf(i).Coheres * FMath::Square(Dt / Thick));
				Ends -= Touch.Faces * Bends;
				Touch.Distance -= Bends;
			}
		}
		Next[i] = Ends - CarriedOn[i] * LeftTo;
		Touches[i] = Touch;
		Moved[i] = Next[i] + Kept;
		LooksRound(i, Ends, Solids);
	});
	Spend(4);
	FindNeighbours();
	Spend(0);
	// The slope of a particle's count with the distance to another is 9.143 / reach times (1 - r / reach)^2, in
	// the units its count is in (the two kernels of the method, each with its own norm, set against each other).
	const float Steep = 9.143f * Per / RestCrowd;
	// (a little push apart between particles that have come very close, whatever the crowd: it keeps them from
	// gathering in clumps where the liquid is stretched)
	const float ApartAt = 1.f / SomaFluidCounts(0.09f);
	// What is crowded is parted: a particle with more round it than liquid at rest has moves those round it
	// apart, and is moved by them. What is solid counts as liquid at rest as far as it reaches into the
	// particle's reach. Nothing here draws particles together: that is the surface tension's, above.
	ParallelFor(TEXT("SomaFluidCrowd"), Count, 512, [this, Per, PerSquared, Steep](int32 i)
	{
		if (InPipe(i))
		{
			Crowded[i] = 1.f;
			Lambda[i] = 0.f;
			return;
		}
		const FVector3f P = Next[i];
		float Crowd = 1.f, Squares = 0.f;
		FVector3f Sum = FVector3f::ZeroVector;
		const int32* Mine = &Near[i * MostNear];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const FVector3f Off = P - Next[Mine[k]];
			const float Squared = Off.SizeSquared();
			Crowd += SomaFluidCounts(Squared * PerSquared);
			if (Squared > 1.e-10f)
			{
				const float Length = FMath::Sqrt(Squared), Slope = Steep * FMath::Square(FMath::Max(1.f - Length * Per, 0.f));
				Sum += Off * (Slope / Length);
				Squares += Slope * Slope;
			}
		}
		// (what is solid counts as liquid at rest as far as it reaches into the particle's reach: or the liquid
		// would pack itself against it)
		// (half of what lies round one in the midst of the liquid, without its own count, which is behind no wall: with it,
		// what lay still along a wall was taken for a tenth too many, and never came to rest.)
		const float Behind = 0.5f * (RestCrowd - 1.f);
		const FWalls Walls = WallsOf(i);
		for (int32 w = 0; w < Walls.Num; ++w)
		{
			Crowd += Behind * Walls.Counts[w] * FMath::Pow(1.f - FMath::Max(Walls.Is[w]->Distance, 0.f) * Per, 2.5f);
		}
		Crowded[i] = Crowd / RestCrowd;
		const float Too = Crowded[i] - 1.f;
		// (what is set doesn't give way, and says so by more than nothing: whoever is crowded against it makes room for both)
		Lambda[i] = IsSet(i) ? 1.f : Too > 0.f ? -Too / (Squares + Sum.SizeSquared() + 0.6f * Steep * Steep) : 0.f;
	});
	ParallelFor(TEXT("SomaFluidApart"), Count, 512, [this, ApartAt, Per, PerSquared, Steep](int32 i)
	{
		if (IsGiven(i))
		{
			Shift[i] = FVector3f::ZeroVector;
			return;
		}
		const FVector3f P = Next[i];
		const float Own = Spacing;
		FVector3f Moves = FVector3f::ZeroVector;
		const int32* Mine = &Near[i * MostNear];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const int32 j = Mine[k];
			const FVector3f Off = P - Next[j];
			const float Squared = Off.SizeSquared();
			if (Squared <= 1.e-10f)
			{
				continue;
			}
			const float Length = FMath::Sqrt(Squared), Slope = Steep * FMath::Square(FMath::Max(1.f - Length * Per, 0.f));
			const float Close = SomaFluidCounts(Squared * PerSquared) * ApartAt;
			Moves -= Off * (Slope / Length * (Lambda[i] + (Lambda[j] > 0.f ? Lambda[i] : Lambda[j]) - 0.05f / (Steep * Steep) * Close * Close * Close * Close));
		}
		// (No particle is moved further in a pass than half the way to the next: where a fast stream has ended
		// in the midst of others, what parts them is worked out for particles lying nearly on one another and
		// comes to many times that, and it threw them across the room and through the floor.)
		if (const float Went = Moves.SizeSquared(); Went > FMath::Square(0.5f * Own))
		{
			Moves *= 0.5f * Own / FMath::Sqrt(Went);
		}
		Shift[i] = Moves;
	});
	Unparted.SetNumUninitialized(Count, EAllowShrinking::No);
	// (its pressure is what keeps each to what it lies on)
	ParallelFor(TEXT("SomaFluidKeepOut"), Count, 2048, [this](int32 i)
	{
		Unparted[i] = Next[i];
		KeepsOut(i, Shift[i]);
	});
	Spreads(Dt);
	Spend(6);
	// How each moved is its speed. On something solid it is held back along it, by the edge of the patch it wets:
	// at a rate, and a drop on its own with a pull that it has to be pulled harder than to run at all. It leaves
	// the solid no faster than it came at it, but for a little spatter: and a liquid that wets what it strikes
	// (honey) not at all, it stays where it lands.
	const float OverDt = 1.f / Dt;
	ParallelFor(TEXT("SomaFluidSpeed"), Count, 2048, [this, Dt, OverDt, Top, LeftFrom, LeftTo](int32 i)
	{
		if (IsGiven(i))
		{
			return;
		}
		const float Rest = Spacing, Stand = 0.45f * Rest;
		// (none faster than the fastest there is to be, whatever moved it)
		const FVector3f From = At[i] + CarriedOn[i] * (LeftFrom - LeftTo);
		if (const float Went = FVector3f::DistSquared(Next[i], From); Went > FMath::Square(Top * Dt))
		{
			Next[i] = From + (Next[i] - From) * (Top * Dt / FMath::Sqrt(Went));
		}
		// (what parts a crowd puts right where the particles lie, and is no movement of the liquid's: the pressure is. Only for a particle that the
		// corrections pushed back do they change Moved as well: Spreads)
		FVector3f Speed = (Moved[i] - From) * OverDt + Carried[i];
		if (const FSomaFluidTouch& Touch = Touches[i]; Touch.Solid != INDEX_NONE && Touch.Distance <= Stand + 0.15f * Rest)
		{
			const FSomaFluidStuff& Stuff = StuffOf(i);
			const FVector3f Past = Speed - Touch.Going;
			float Away = Past | Touch.Faces;
			FVector3f Along = Past - Touch.Faces * Away;
			if (const float Pace = Along.Size(); Pace > 1.e-4f)
			{
				const float Lone = FMath::Clamp(1.f - float(int32(NearNum[i]) - 2) / 6.f, 0.f, 1.f);
				// (and by the solid itself the harder the faster it runs, as the square of its speed: a jet that
				// strikes something spreads a few centimetres as a thin fast film, is slowed there, thickens and
				// runs on down at a walking pace; it does not skim on across and off the far side.
				// The solid brakes the liquid where the two touch, and all the liquid over that place shares the
				// brake: a film far thinner than a particle is held hard, a layer a particle deep less: as the
				// square of how deep it is for the steady brake, and as how deep it is for the one that grows with
				// the speed. How deep goes by how many lie within reach of this one: one on its own stands for a
				// film a millimetre thick, six round it for a layer of seven. So water that has piled up runs out
				// from under itself and thins; braked alike however much of it there was, it crawled down a body in
				// lumps. The brake that grows with the speed does not fall below three tenths however deep the
				// liquid: a real film is far thinner than a layer of particles can be, and skin is rougher than
				// glass; with nothing held back, a jet on a chest skimmed across it and left it, and next to none
				// of it ran down.)
				const float Shallow = 1.f / (1.f + float(NearNum[i]));
				const float Kept = FMath::Max(Pace / (1.f + (Stuff.Drags * Shallow * Shallow + Rubs * (0.3f + 0.7f * Shallow) * Pace) * Dt) - Stuff.Pins * Lone * Dt, 0.f);
				// (and it is where that speed leaves it)
				Next[i] -= Along * ((1.f - Kept / Pace) * Dt);
				Along *= Kept / Pace;
			}
			const float Came = (Going[i] - Touch.Going) | Touch.Faces;
			Away = FMath::Clamp(Away, 0.f, FMath::Max(Came, 0.f) + (1.f - Stuff.Stays) * (0.25f * FMath::Max(-Came, 0.f) + 30.f));
			Speed = Touch.Going + Along + Touch.Faces * Away;
			// (nor into any of the others it lies on)
			const FWalls Walls = WallsOf(i);
			for (int32 w = 1; w < Walls.Num; ++w)
			{
				if (const FSomaFluidTouch& Other = *Walls.Is[w]; Other.Distance <= Stand + 0.15f * Rest)
				{
					Speed -= Other.Faces * FMath::Min((Speed - Other.Going) | Other.Faces, 0.f);
				}
			}
		}
		Going[i] = Speed;
		// (how it goes round a place changes only where its way is bent, wherever on its way that was: from where it was to where it is it goes
		// round it no faster and no slower as long as it goes straight on)
		const FVector3f Way = Next[i] - At[i];
		LostTurns[i] = (Next[i] ^ (Lost[i] - Speed)) - (Way ^ Lost[i]);
		Lost[i] -= Speed;
	});
	float Quickest = 0.f, Most = 0.f;
	for (int32 i = 0; i < Count; ++i)
	{
		const FSomaFluidTouch& Touch = Touches[i];
		const bool bLies = Touch.Solid != INDEX_NONE && Touch.Distance <= 0.95f * Spacing && (Going[i] - Touch.Going).SizeSquared() < 4.f;
		Lain[i] = bLies || IsSet(i) ? Lain[i] + Dt : 0.f;
		if (bKeepsStrands)
		{
			Ran[i] = (Next[i] - At[i]) * OverDt;
		}
		At[i] = Next[i];
		Age[i] += Dt;
		Neighbours[i] = NearNum[i];
		Quickest = FMath::Max(Quickest, Going[i].SizeSquared());
		Most = FMath::Max(Most, Crowded[i]);
	}
	if (PushOf.Num() > 0)
	{
		Leans(Solids);
		PushesBack(Dt);
	}
	StepWas = Dt;
	if (bAnyStrands)
	{
		StrandsSlide(Dt);
	}
	Fastest = FMath::Sqrt(Quickest);
	Densest = Most;
	Spend(7);
}

float FSomaFluidSolver::HowOften(float Dt, bool bCarried) const
{
	// (slow liquid: a step may be so much longer than it is given, for that saves most frames a whole one)
	const float Slowest = StepsASecond / (1.f + StepStretch);
	if (GoesAtMost <= 0.f)
	{
		return FMath::Max(Slowest, 1.f);
	}
	// (by the quickest that has others about it, or has only just come and may have: a grain on its own has no liquid
	// behind it to be crushed. Unless no more than a few, MayBeQuick, would go too far in as many steps as slow liquid is given
	// in this frame: then it is given those.)
	const int32 Num = At.Num(), Few = FMath::FloorToInt32(FMath::Clamp(MayBeQuick, 0.f, 1.f) * float(Num));
	const bool bBeside = Rides.Num() == Num && RideGoing.Num() == Num;
	// (how long such a step is in this frame: longer than an even share of it for each, where the frame takes more than MostSteps)
	const float Often = FMath::Max(Slowest, 1.f), Each = FMath::Max(WillGo(Dt, Often) / float(StepsFor(Dt, Often)), 1.e-6f);
	// (and not one may go further in it than by all the short hops there are: what is left of its way it goes at once, and through a hand or a sheet that is in it)
	const float TooFast = FMath::Square(GoesAtMost * Spacing / Each), TooFar = FMath::Square(float(MostHops) * Spacing / Each);
	float Quickest = 0.f;
	int32 TooQuick = 0;
	bool bTooFar = false;
	for (int32 i = 0; i < Num; ++i)
	{
		if (Neighbours[i] >= 8 || Age[i] == 0.f)
		{
			Quickest = FMath::Max(Quickest, Going[i].SizeSquared());
			if (Few > 0)
			{
				// (by what carries it now, where that is known: a coat on a limb that has just stopped goes on past it as the limb went)
				const float Past = (bCarried ? Going[i] - Carried[i] : bBeside ? Going[i] - RideGoing[i] * Rides[i] : Going[i]).SizeSquared();
				TooQuick += Past > TooFast ? 1 : 0;
				bTooFar |= Past > TooFar;
			}
		}
	}
	return Few > 0 && TooQuick <= Few && !bTooFar ? Often : FMath::Max3(Slowest, FMath::Sqrt(Quickest) / (GoesAtMost * Spacing), 1.f);
}

int32 FSomaFluidSolver::StepsFor(float Dt) const
{
	return StepsFor(Dt, HowOften(Dt));
}

int32 FSomaFluidSolver::StepsFor(float Dt, float Often) const
{
	// (a frame that is a little longer than the steps of slow liquid cover is long because there is much to do in it: rather than be worked out once more, that liquid falls behind by the little, WillGo)
	const float Lags = Often <= FMath::Max(StepsASecond / (1.f + StepStretch), 1.f) ? 1.f - MayLag : 1.f;
	return FMath::Clamp(FMath::CeilToInt32(Dt * Often * Lags), 1, FMath::Max(MostSteps, 1));
}

float FSomaFluidSolver::WillGo(float Dt) const
{
	return WillGo(Dt, HowOften(Dt));
}

float FSomaFluidSolver::WillGo(float Dt, float Often) const
{
	// (what quick liquid asks for goes no further than how long a step is given: in frames of more steps than MostSteps
	// it goes further in one than GoesAtMost. Slow liquid's longer step is for slow liquid only: at a landing in frames
	// of 67 ms, whose steps were made a fifth longer as well, a lump of 11 litres was crushed so hard that a quarter of
	// it flew off at metres a second.)
	return FMath::Min(Dt, float(StepsFor(Dt, Often)) / FMath::Min(Often, FMath::Max(StepsASecond, 1.f)));
}

void FSomaFluidSolver::Step(float Dt, const FSomaFluidSolids& Solids)
{
	LastDt = Dt;
	LastSteps = 0;
	LastRounds = 0;
	LastWent = 0.f;
	if (Num() == 0 || Dt <= 1.e-6f)
	{
		PushOf.Reset();
		return;
	}
	if (HasOnChip())
	{
		TakesFromChip();
	}
	// What lies on a solid goes with it. A solid is known where it is at the end of the frame, and how each place of
	// it got there (its speed over the frame): so each particle that lies on one goes the way that the place under it
	// has gone, an even share of it each step (CarriedOn, Substep), and besides that by what it goes faster or slower
	// than that place. (Moved only by its own speed, it would be behind a solid that has gone on, or inside one that
	// has come at it, for every step of the frame but the last, and whatever is quick, a leg at a walk, would shed all
	// that lies on it.)
	// Its speed is another matter: liquid on a limb that starts or stops has to be brought along by what holds it
	// there, and what is held too little is flung off. What holds it is how hard the liquid between it and the
	// solid is to shear, over how much of it there is: a coat of honey takes on nearly all of a change in the
	// solid's speed within the frame (and is told so here, before it moves: left to find out a step later, it would
	// have gone on for that step as it was going, off a foot that has come down); water takes on next to none of
	// it, and is held as far as it is by the edge of its patch.
	const int32 Count = Num();
	Carried.SetNumUninitialized(Count, EAllowShrinking::No);
	CarriedBy.SetNumUninitialized(Count, EAllowShrinking::No);
	const bool bRides = Rides.Num() == Count && RideOff.Num() == Count && RideGoing.Num() == Count;
	const bool bByPoint = RideSolid.Num() == Count && RideElement.Num() == Count;
	const float Far = Reach(), Rest = Spacing, Stand = Stands();
	CarriedFor.SetNumUninitialized(Count, EAllowShrinking::No);
	CarriedOn.SetNumUninitialized(Count, EAllowShrinking::No);
	std::atomic<int32> JumpedNow{ 0 };
	// What is under a particle is looked for below only to learn how fast that goes, and most of what liquid lies on goes
	// nowhere: a floor. So first the boxes of all that does move in this frame. A particle that lay on nothing that moved,
	// and whose place is in none of them, is carried by nothing, whatever is under it, and that need not be looked for.
	// (For seventy thousand on the floors of a level it took a third of the time of all the cores.)
	TArray<FBox3f, TInlineAllocator<32>> Movers;
	for (int32 Cloud = 0; Cloud < Solids.NumClouds; ++Cloud)
	{
		if (Solids.Clouds[Cloud].bSorted)
		{
			Movers.Add(Solids.Clouds[Cloud].Bounds);
		}
	}
	for (const auto& Surface : Solids.Surfaces)
	{
		if (Surface.IsValid() && Surface->bSorted && !(Surface->Going.IsZero() && Surface->Turning.IsZero()))
		{
			Movers.Add(Surface->Bounds);
		}
	}
	for (const FSomaFluidSolids::FShape& Shape : Solids.Shapes)
	{
		if (!(Shape.Going.IsZero() && Shape.Turning.IsZero()))
		{
			Movers.Add(Shape.Bounds);
		}
	}
	const auto MayGo = [&Movers](const FVector3f& Place)
	{
		for (const FBox3f& Each : Movers)
		{
			if (Each.IsInside(Place))
			{
				return true;
			}
		}
		return false;
	};
	// (A particle knows the skin it lies on by that one's place in the last frame's list. In this one's it may have another: a mesh
	// that the liquid has come near to since, or is no longer near, moves those after it along. So here is where each is now.)
	TArray<int32, TInlineAllocator<16>> NowIs;
	for (const FIntPoint& Rode : RodeClouds)
	{
		int32& Now = NowIs.Add_GetRef(INDEX_NONE);
		for (int32 Cloud = 0; Cloud < Solids.NumClouds && Now == INDEX_NONE && Rode.X != INDEX_NONE; ++Cloud)
		{
			Now = Solids.Clouds[Cloud].KnownBy() == Rode.X && Solids.Clouds[Cloud].Where.Num() == Rode.Y ? Cloud : INDEX_NONE;
		}
	}
	ParallelFor(TEXT("SomaFluidCarried"), Count, 1024, [this, &Solids, &JumpedNow, &MayGo, &NowIs, Dt, Far, Rest, Stand, bRides, bByPoint](int32 i)
	{
		Carried[i] = FVector3f::ZeroVector;
		CarriedBy[i] = 0;
		CarriedFor[i] = 0.f;
		if (IsSet(i))
		{
			return;
		}
		if (bRides && bByPoint && RideSolid[i] < INDEX_NONE)
		{
			// Just put on a place of a mesh (LiesOn): it begins where that place was at the beginning of the frame, and goes with it as fast as that goes in this
			// one. Where the particle was put says less: that was told by the mesh as it was a frame ago or as it is now, and a leg that is torn out of glue goes
			// 5 to 30 cm in a frame. (By that alone the solid was not found or another part of it was, and the coat of a foot flew up out of the glue without it at 7 to 9 m/s.)
			const int32 Tag = INDEX_NONE - 1 - RideSolid[i], Place = RideElement[i];
			RideSolid[i] = RideElement[i] = INDEX_NONE;
			for (int32 Cloud = 0; Cloud < Solids.NumClouds; ++Cloud)
			{
				const FSomaFluidSolids::FCloud& On = Solids.Clouds[Cloud];
				const int32 Point = On.Tag == Tag ? On.PointOf(Place) : INDEX_NONE;
				if (On.Going.IsValidIndex(Point))
				{
					const FVector3f Where = On.At[Point] - RideOff[i];
					Touches[i] = FSomaFluidTouch();
					Solids.Nearest(Where, Where, Far, Touches[i]);
					LooksRound(i, Where, Solids);
					Going[i] = RideGoing[i] = Carried[i] = On.Going[Point];
					CarriedFor[i] = On.Took > 0.f ? On.Took : Dt;
					CarriedBy[i] = 1;
					At[i] = Where - Carried[i] * CarriedFor[i];
					return;
				}
			}
		}
		if (Touches[i].Solid == INDEX_NONE && (Age[i] == 0.f || Touches[i].Element == FSomaFluidTouch::NotLookedFor))
		{
			// (only just put down or come back, and nothing has said yet what it lies on: without that it would fall freely for a
			// step, and what was put on the underside of something would have come away from it by then)
			Touches[i] = FSomaFluidTouch();
			Solids.Nearest(At[i], At[i], Far, Touches[i]);
			LooksRound(i, At[i], Solids);
		}
		if (!bRides || Rides[i] <= 0.01f)
		{
			return;
		}
		// What it lay on has been put somewhere else all of a piece since the last frame (a body that is carried
		// through the time its physics lost in a long frame, half a metre at a walk after a stall of a quarter of a
		// second): it is put there with it and turned with it, and goes on from there. That is no movement of the
		// solid's: it says nothing of how fast the solid goes, and the liquid is not sped up by it. (Taken for
		// movement, it was fifty metres a second for one frame: more than the liquid may go at, so that the liquid
		// fell behind the body by the rest; and past forty the solid was taken to have been put somewhere else and
		// the liquid not taken along at all.)
		float Took = Dt;
		const int32 Lay = bByPoint ? RideSolid[i] : INDEX_NONE, Lies = NowIs.IsValidIndex(Lay) ? NowIs[Lay] : INDEX_NONE;
		if (Lies != INDEX_NONE)
		{
			const FSomaFluidSolids::FCloud& LayOn = Solids.Clouds[Lies];
			if (LayOn.bJumped)
			{
				At[i] = FVector3f(LayOn.Jump.TransformPosition(At[i]));
				Going[i] = LayOn.JumpTurn.RotateVector(Going[i]);
				RideOff[i] = LayOn.JumpTurn.RotateVector(RideOff[i]);
				RideGoing[i] = LayOn.JumpTurn.RotateVector(RideGoing[i]);
				if (bKeepsStrands)
				{
					// (and what its strands are drawn out by is turned with it)
					Ran[i] = LayOn.JumpTurn.RotateVector(Ran[i]);
					Strands[i].Strayed = LayOn.JumpTurn.RotateVector(Strands[i].Strayed);
					SomaFluidDraws(Strands[i].Drawn, LayOn.JumpTurn.RotateVector(FVector3f(1.f, 0.f, 0.f)), LayOn.JumpTurn.RotateVector(FVector3f(0.f, 1.f, 0.f)), LayOn.JumpTurn.RotateVector(FVector3f(0.f, 0.f, 1.f)));
				}
				JumpedNow.fetch_add(1, std::memory_order_relaxed);
			}
			if (LayOn.Took > 0.f)
			{
				Took = LayOn.Took;
			}
		}
		// What it lies on is a point of a skinned mesh, and the mesh is still the one it was: it goes as that very
		// point has gone in the frame, however long the frame was. (Looked for where the solid would be had it gone
		// on as it was going, as below, the place is missed by as far as the solid has sped up or turned within the
		// frame: by millimetres at sixty frames a second, by centimetres at twenty, which is more than is looked
		// through: and a body that walked at twenty frames a second shed everything that lay on it.)
		FSomaFluidTouch Under;
		bool bUnder = false;
		// (which solid is under it: by this frame's list, and by the last one's, which is what its touch goes by)
		int32 UnderSolid = INDEX_NONE, UnderWas = INDEX_NONE;
		if (Lies != INDEX_NONE)
		{
			const FSomaFluidSolids::FCloud& On = Solids.Clouds[Lies];
			// (the point it lay on, by the place of the mesh it was: found again among this frame's points)
			if (RodeFrom.IsValidIndex(Lay) && RodeFrom[Lay].IsValidIndex(RideElement[i]))
			{
				const int32 Point = On.PointOf(RodeFrom[Lay][RideElement[i]]);
				// (what is drawn can be drawn otherwise from one frame to the next where nothing moves, a sheet's edge: the place is still the one under it if it is where that would be by now)
				if (On.Going.IsValidIndex(Point) && (On.Again == INDEX_NONE || FVector3f::DistSquared(On.At[Point], At[i] + RideOff[i] + On.Going[Point] * Took) < FMath::Square(On.Covers)))
				{
					Under.Going = On.Going[Point];
					bUnder = true;
					UnderSolid = Lies;
					UnderWas = Lay;
					CarriedBy[i] = 1;
				}
			}
		}
		if (!bUnder)
		{
			// (the place under it is looked for where it would be had the solid gone on as it was going)
			const FVector3f Foot = At[i] + RideOff[i] + RideGoing[i] * Took;
			if (RideGoing[i].IsZero() && (Touches[i].Solid == INDEX_NONE || Touches[i].Going.IsZero()) && !MayGo(Foot))
			{
				CarriedBy[i] = 2;
				return;
			}
			bUnder = Solids.Nearest(Foot, Foot, Far, Under);
			if (!bUnder && Age[i] == 0.f)
			{
				// (Just put down on it: that can have been where the solid is at the end of the frame. Then it goes there from where the solid was at its beginning.)
				const FVector3f OnIt = At[i] + RideOff[i];
				if (Solids.Nearest(OnIt, OnIt, Far, Under))
				{
					bUnder = true;
					At[i] -= Under.Going * Took;
				}
				else if (const float Most = SlipsAtMost(ThickOf(i)); Going[i].SizeSquared() > Most * Most)
				{
					// (What it was put on is neither here nor there. A thick liquid doesn't come off it as fast as that went: it is left behind, and falls.)
					Going[i] *= Most / Going[i].Size();
				}
			}
			UnderSolid = UnderWas = bUnder ? Under.Solid : INDEX_NONE;
			CarriedBy[i] = bUnder ? 2 : 3;
		}
		if (bUnder)
		{
			// What it touches goes as that solid goes now. (Its touch is as the last frame's last step left it, with
			// how the solid went then; and the first of this frame's steps evens the liquid's speed out against
			// what it touches before it looks again. Held to how the solid went a frame ago, the liquid fell behind
			// it by all it had sped up or turned since, for one step: at a body that spins round, by more than a
			// particle's width, and it came off; at half the frames a second, twice as far.)
			if (FSomaFluidTouch& Touch = Touches[i]; Touch.Solid != INDEX_NONE && Touch.Solid == UnderWas)
			{
				Touch.Going = Under.Going;
			}
			Carried[i] = Under.Going * Rides[i];
			// (taken along for as long as what it lies on took to go so: its speed is what the solid's is, and how far
			// it is taken is how far the solid went)
			CarriedFor[i] = UnderSolid >= 0 && UnderSolid < Solids.NumClouds && Solids.Clouds[UnderSolid].Took > 0.f ? Solids.Clouds[UnderSolid].Took : Dt;
			const float Deep = FMath::Max(RideOff[i].Size() + Rest - Stand, Rest);
			const float Thick = ThickOf(i), Holds = 3.f * Thick * Dt / (Deep * Deep), Slipped = (Going[i] - RideGoing[i]).SizeSquared();
			Going[i] += (Under.Going - RideGoing[i]) * (Rides[i] * Holds / (1.f + Holds));
			// (What it doesn't take on it goes against the solid from here on, and a thick liquid only so fast: SlipsAtMost. Without that, a
			// limb that was torn loose out of a pool of glue at 10 to 20 m/s, and stood still again two frames later, threw its whole coat up to
			// the ceiling. A particle that was faster than that along the solid before, one of a jet that has just struck it, isn't slowed down.
			// And it slips along the solid, not away from it, the thicker the less: half a centimetre away in a frame was enough for the coat of a
			// foot that swings forward to come off it.)
			const FVector3f Past = Going[i] - Under.Going;
			if (const float Most = FMath::Max(FMath::Square(SlipsAtMost(Thick)), Slipped); Past.SizeSquared() > Most)
			{
				const FVector3f Slips = Past * FMath::Sqrt(Most / Past.SizeSquared()), Out = -RideOff[i].GetSafeNormal();
				Going[i] = Under.Going + Slips - Out * (FMath::Max(FVector3f::DotProduct(Slips, Out), 0.f) * (1.f - SlipsAtMost(Thick) / SlipsAtMost(0.f)));
			}
		}
	});
	RodeLast[0] = RodeLast[1] = RodeLast[2] = RodeLast[3] = 0;
	float LastFastest = 0.f;
	for (int32 i = 0; i < Count; ++i)
	{
		CarriedOn[i] = Carried[i] * CarriedFor[i];
		++RodeBy[CarriedBy[i]];
		++RodeLast[CarriedBy[i]];
		RodeFastest = FMath::Max(RodeFastest, Carried[i].SizeSquared());
		LastFastest = FMath::Max(LastFastest, Carried[i].SizeSquared());
	}
	RodeLastFastest = FMath::Sqrt(LastFastest);
	JumpedLast = JumpedNow.load(std::memory_order_relaxed);
	const float Often = HowOften(Dt, true);
	const int32 Steps = StepsFor(Dt, Often);
	// A step is never longer than the liquid is made for. (A frame that is long, a game going at fewer frames a
	// second than MostSteps steps cover, used to be cut into MostSteps longer steps: and at steps twice as long a
	// coat of honey that stays on a body that walks is shed by it, at three times none of it stays. Now the liquid
	// goes on for less time than the frame took: it runs slow while the game does, and is the same liquid.)
	const float Each = WillGo(Dt, Often) / float(Steps);
	PullsFrom = Each * float(Steps);
	if (ChecksChipEvery > 0 && ++FramesToCheck >= ChecksChipEvery)
	{
		FramesToCheck = 0;
		ChecksChip(Each, Solids, Steps);
	}
	bShapedOnChip = false;
	bWasOnChip = bOnChip && SendsToChip(Each, Steps, Solids, Steps) && (bChipAhead || TakesFromChip());
	if (!bWasOnChip)
	{
		SortsByPlace();
		// (those of steps taken on the chip come with what it gives back)
		PushOf.Init(FPush(), Solids.MostPart > 0 ? Solids.MostPart + 1 : 0);
	}
	for (int32 s = bWasOnChip ? Steps : 0; s < Steps; ++s)
	{
		PullsFrom = Each * float(Steps - s);
		Substep(Each, Solids, s, Steps);
	}
	LastSteps = Steps;
	LastWent = Each * float(Steps);
	// (which meshes were solid to these steps: a particle rides on by a point of one only while it is still that mesh)
	RodeClouds.SetNumUninitialized(Solids.NumClouds, EAllowShrinking::No);
	RodeFrom.SetNum(FMath::Max(RodeFrom.Num(), Solids.NumClouds), EAllowShrinking::No);
	for (int32 Cloud = 0; Cloud < Solids.NumClouds; ++Cloud)
	{
		RodeClouds[Cloud] = FIntPoint(Solids.Clouds[Cloud].KnownBy(), Solids.Clouds[Cloud].Where.Num());
		RodeFrom[Cloud] = Solids.Clouds[Cloud].From;
	}
	WentFor += double(Each) * double(Steps);
	AskedFor += double(Dt);
	StepsDone += Steps;
}

/** The three axes a symmetric 3 by 3 matrix stretches along, and by how much (its eigenvectors, as the columns of Axes, and eigenvalues), by Jacobi's turns. */
static void SomaFluidAxes(float M[3][3], float Axes[3][3], float Lengths[3])
{
	for (int32 r = 0; r < 3; ++r)
	{
		for (int32 c = 0; c < 3; ++c)
		{
			Axes[r][c] = r == c ? 1.f : 0.f;
		}
	}
	for (int32 Sweep = 0; Sweep < 5; ++Sweep)
	{
		for (int32 p = 0; p < 2; ++p)
		{
			for (int32 q = p + 1; q < 3; ++q)
			{
				if (FMath::Abs(M[p][q]) < 1.e-12f)
				{
					continue;
				}
				const float Theta = (M[q][q] - M[p][p]) / (2.f * M[p][q]);
				const float T = (Theta >= 0.f ? 1.f : -1.f) / (FMath::Abs(Theta) + FMath::Sqrt(Theta * Theta + 1.f));
				const float C = 1.f / FMath::Sqrt(T * T + 1.f), S = T * C;
				for (int32 k = 0; k < 3; ++k)
				{
					const float Kp = M[k][p], Kq = M[k][q];
					M[k][p] = C * Kp - S * Kq;
					M[k][q] = S * Kp + C * Kq;
				}
				for (int32 k = 0; k < 3; ++k)
				{
					const float Pk = M[p][k], Qk = M[q][k];
					M[p][k] = C * Pk - S * Qk;
					M[q][k] = S * Pk + C * Qk;
				}
				for (int32 k = 0; k < 3; ++k)
				{
					const float Kp = Axes[k][p], Kq = Axes[k][q];
					Axes[k][p] = C * Kp - S * Kq;
					Axes[k][q] = S * Kp + C * Kq;
				}
			}
		}
	}
	for (int32 k = 0; k < 3; ++k)
	{
		Lengths[k] = M[k][k];
	}
}

void FSomaFluidSolver::Shape(bool bToBeDrawn, const FSomaFluidSolids* Solids)
{
	const int32 Count = Num();
	if (bShapedOnChip && Rides.Num() == Count)
	{
		// (done already, with the steps)
		bShapedOnChip = false;
		return;
	}
	Shaped.SetNumUninitialized(bToBeDrawn ? Count : 0, EAllowShrinking::No);
	Layered.SetNumUninitialized(bToBeDrawn ? Count : 0, EAllowShrinking::No);
	if (Count == 0)
	{
		return;
	}
	// (particles put in or taken away since the last step have no neighbours known: each is a drop on its own this once)
	const bool bKnown = NearNum.Num() == Count && Near.Num() >= Count * MostNear && Touches.Num() == Count;
	const float Far = Reach(), Over = 1.f / Far, OverSquared = Over * Over;
	// How far the liquid round a particle is spread along each of three axes says what it is drawn as (Yu and Turk
	// 2013): flat where it lies at the liquid's surface, long where it is in a string, round and small on its own.
	// In the midst of the liquid the spread each way is about a seventh of the reach squared.
	const float Full = 0.14f * Far * Far, Rest = Spacing, Stand = Stands(), Bulk = Spacing * Spacing * Spacing;
	// Which of it lies on something solid: what is within a particle or so of a solid's surface, wholly; and what
	// lies on that, as far as it is held up by it: on what faces up or sideways up to six particles deep (a puddle, a
	// heap, a thick coat on a wall); on what faces down only so far as a coat hangs there, for what hangs further down
	// is a string or a drop, and those are not layers.
	LieShare.SetNumUninitialized(Count, EAllowShrinking::No);
	LieOver.SetNumUninitialized(Count, EAllowShrinking::No);
	LieFaces.SetNumUninitialized(Count, EAllowShrinking::No);
	LieGoing.SetNumUninitialized(Count, EAllowShrinking::No);
	LieSolid.SetNumUninitialized(Count, EAllowShrinking::No);
	LieElement.SetNumUninitialized(Count, EAllowShrinking::No);
	LieBends.SetNumUninitialized(Count, EAllowShrinking::No);
	const float Lies0 = Stand + 0.55f * Rest, Lies1 = Stand + 1.1f * Rest;
	for (int32 i = 0; i < Count; ++i)
	{
		float Share = 0.f, Above = 0.f;
		FVector3f Way = FVector3f::UpVector, Goes = FVector3f::ZeroVector;
		if (bKnown && Touches[i].Solid != INDEX_NONE)
		{
			Above = Touches[i].Distance;
			Way = Touches[i].Faces;
			Goes = Touches[i].Going;
			Share = 1.f - FMath::SmoothStep(Lies0, Lies1, Above);
		}
		LieShare[i] = Share;
		LieOver[i] = Above;
		LieFaces[i] = Way;
		LieGoing[i] = Goes;
		LieSolid[i] = bKnown ? Touches[i].Solid : INDEX_NONE;
		LieElement[i] = bKnown && Touches[i].Solid != INDEX_NONE ? Touches[i].Element : INDEX_NONE;
		LieBends[i] = bKnown && Touches[i].Solid != INDEX_NONE ? Touches[i].Bends : 0;
	}
	if (bKnown)
	{
		const FVector3f Upward = (-Gravity).GetSafeNormal(1.e-6f, FVector3f::UpVector);
		const float Deep0 = 6.f * Rest, Deep1 = 7.f * Rest;
		// (and what hangs is a layer as far down as half a centimetre, or as two particles lie one over the other: all of a
		// coat on the underside of a thing, however small the particles; what hangs further down is a string or a drop)
		const float Hangs0 = FMath::Max(0.5f, 1.6f * Rest), Hangs1 = FMath::Max(0.9f, 2.2f * Rest);
		for (int32 Round = 0; Round < 6; ++Round)
		{
			LieShareNext = LieShare;
			LieOverNext = LieOver;
			LieFacesNext = LieFaces;
			LieGoingNext = LieGoing;
			LieSolidNext = LieSolid;
			LieElementNext = LieElement;
			LieBendsNext = LieBends;
			ParallelFor(TEXT("SomaFluidLies"), Count, 1024, [this, OverSquared, Rest, Upward, Deep0, Deep1, Hangs0, Hangs1, Lies0](int32 i)
			{
				// (nor does what is still in the pipe it comes out of lie on anything)
				if (LieShare[i] >= 0.999f || InPipe(i))
				{
					return;
				}
				const FVector3f P = At[i];
				FVector3f Ways = FVector3f::ZeroVector, Goings = FVector3f::ZeroVector;
				float Lifted = 0.f, Held = 0.f, MostBy = 0.f;
				int32 Most = INDEX_NONE;
				const int32* Mine = &Near[i * MostNear];
				for (int32 k = 0; k < NearNum[i]; ++k)
				{
					const int32 j = Mine[k];
					if (LieShare[j] <= 0.05f)
					{
						continue;
					}
					const FVector3f Off = P - At[j];
					const float Lift = Off | LieFaces[j];
					const float By = LieShare[j] * FMath::SmoothStep(0.05f * Rest, 0.2f * Rest, Lift) * SomaFluidCounts(FMath::Min(Off.SizeSquared() * OverSquared, 1.f));
					if (By > 0.f)
					{
						Ways += LieFaces[j] * By;
						Goings += LieGoing[j] * By;
						Lifted += (LieOver[j] + Lift) * By;
						Held += By;
						if (By > MostBy)
						{
							MostBy = By;
							Most = j;
						}
					}
				}
				if (Held <= 1.e-4f)
				{
					return;
				}
				// (their mean, however little they count for: the sum of a trace of them is too short to say a way, and
				// "up" in its place had the solid lie over what hangs from it, and left holes in the skin round there)
				const FVector3f Way = (Ways / Held).GetSafeNormal(1.e-6f, Upward);
				const float Above = Lifted / Held;
				const float May = FMath::Lerp(1.f - FMath::SmoothStep(Hangs0, Hangs1, Above), 1.f, FMath::SmoothStep(-0.5f, -0.15f, Way | Upward));
				// (anything of a layer under it holds it up: it is in the layer wholly, or the part of it that was not would
				// stand on the layer as a lump)
				const float Share = FMath::Min(Held / 0.03f, 1.f) * May * (1.f - FMath::SmoothStep(Deep0, Deep1, Above));
				if (Share > LieShare[i])
				{
					LieShareNext[i] = Share;
					// (where the solid's surface is under it: as what it lies on says, which is nearer the solid and knows
					// it better, unless it is itself next to the solid)
					if (Touches[i].Solid == INDEX_NONE || LieOver[i] > Lies0)
					{
						LieOverNext[i] = Above;
						LieFacesNext[i] = Way;
						LieGoingNext[i] = Goings / Held;
						// (and which point of the solid that is: as the one under it that holds it most says)
						LieSolidNext[i] = Most != INDEX_NONE ? LieSolid[Most] : INDEX_NONE;
						LieElementNext[i] = Most != INDEX_NONE ? LieElement[Most] : INDEX_NONE;
						LieBendsNext[i] = Most != INDEX_NONE ? LieBends[Most] : 0;
					}
				}
			});
			Swap(LieShare, LieShareNext);
			Swap(LieOver, LieOverNext);
			Swap(LieFaces, LieFacesNext);
			Swap(LieGoing, LieGoingNext);
			Swap(LieSolid, LieSolidNext);
			Swap(LieElement, LieElementNext);
			Swap(LieBends, LieBendsNext);
		}
	}
	// (what lies on a solid is taken along by it in the next step)
	Rides.SetNum(Count, EAllowShrinking::No);
	RideOff.SetNum(Count, EAllowShrinking::No);
	RideGoing.SetNum(Count, EAllowShrinking::No);
	RideSolid.SetNum(Count, EAllowShrinking::No);
	RideElement.SetNum(Count, EAllowShrinking::No);
	for (int32 i = 0; i < Count; ++i)
	{
		Rides[i] = LieShare[i];
		RideOff[i] = LieFaces[i] * -LieOver[i];
		RideGoing[i] = LieGoing[i];
		RideSolid[i] = LieSolid[i];
		RideElement[i] = LieElement[i];
	}
	// How far over the solid the liquid reaches round each: as far as the highest of those that lie about it, a few
	// particles' width round (a layer is worked out up to there).
	LieTop.SetNumUninitialized(Count, EAllowShrinking::No);
	for (int32 i = 0; i < Count; ++i)
	{
		LieTop[i] = LieShare[i] > 0.05f ? LieOver[i] : 0.f;
	}
	if (bKnown && bToBeDrawn)
	{
		for (int32 Round = 0; Round < 5; ++Round)
		{
			LieTopNext = LieTop;
			ParallelFor(TEXT("SomaFluidTops"), Count, 2048, [this](int32 i)
			{
				if (LieShare[i] <= 0.05f)
				{
					return;
				}
				float Most = LieTop[i];
				const int32* Mine = &Near[i * MostNear];
				for (int32 k = 0; k < NearNum[i]; ++k)
				{
					if (LieShare[Mine[k]] > 0.05f)
					{
						Most = FMath::Max(Most, LieTop[Mine[k]]);
					}
				}
				LieTopNext[i] = Most;
			});
			Swap(LieTop, LieTopNext);
		}
	}
	// How thick the layer is at each particle in it. Of those with nothing of the layer over them: the liquid over
	// the place under it, by how many lie how near round that place (those under it too, as far as a particle
	// knows its neighbours, which is two deep), and whole layers under that. That is uneven from one to the next
	// by how they happen to lie, which is not the liquid's doing, so it is then evened out between neighbours,
	// four times over (about two centimetres round). Those that lie under others take it from the ones over them.
	LieOpen.SetNumUninitialized(Count, EAllowShrinking::No);
	LieRough.SetNumUninitialized(Count, EAllowShrinking::No);
	LieDeep.SetNumUninitialized(Count, EAllowShrinking::No);
	for (int32 i = 0; i < Count; ++i)
	{
		LieOpen[i] = 0.f;
		LieRough[i] = LieDeep[i] = bKnown ? 0.f : Bulk / (Rest * Rest);
	}
	if (bKnown)
	{
		ParallelFor(TEXT("SomaFluidOpen"), Count, 1024, [this, Rest](int32 i)
		{
			if (LieShare[i] <= 0.05f)
			{
				return;
			}
			const FVector3f P = At[i], Way = LieFaces[i];
			float Covered = 0.f;
			const int32* Mine = &Near[i * MostNear];
			for (int32 k = 0; k < NearNum[i]; ++k)
			{
				const int32 j = Mine[k];
				if (LieShare[j] <= 0.05f)
				{
					continue;
				}
				const FVector3f Off = At[j] - P;
				const float Up = Off | Way;
				if (Up > 0.35f * Rest)
				{
					const float Aside = FMath::Sqrt(FMath::Max(Off.SizeSquared() - Up * Up, 0.f));
					Covered += LieShare[j] * FMath::SmoothStep(0.35f * Rest, 0.7f * Rest, Up) * (1.f - FMath::SmoothStep(0.6f * Rest, Rest, Aside));
				}
			}
			LieOpen[i] = 1.f - FMath::SmoothStep(0.5f, 1.5f, Covered);
		});
		ParallelFor(TEXT("SomaFluidDeep"), Count, 1024, [this, Rest, Stand, Bulk, Far, Over](int32 i)
		{
			if (LieShare[i] <= 0.05f)
			{
				return;
			}
			const FVector3f Way = LieFaces[i];
			const FVector3f Foot = At[i] - Way * LieOver[i];
			float Dense = LieShare[i];
			const int32* Mine = &Near[i * MostNear];
			for (int32 k = 0; k < NearNum[i]; ++k)
			{
				const int32 j = Mine[k];
				const float Theirs = LieShare[j];
				if (Theirs <= 0.05f)
				{
					continue;
				}
				const FVector3f Off = At[j] - LieFaces[j] * LieOver[j] - Foot;
				const float Up = Off | Way;
				Dense += Theirs * (1.f - FMath::SmoothStep(0.7f, 1.f, FMath::Sqrt(FMath::Max(Off.SizeSquared() - Up * Up, 0.f)) * Over));
			}
			// (how many lie within a particle's reach of the place under it, the outermost counting for less: as much
			// liquid as that, over a patch that wide. One counts all the way out to 0.7 of the reach and for nothing
			// at the reach, which over the whole patch comes to 0.727 of it. Counted so, one on its own is as thin
			// as its volume spread over all the bare patch round it, which is what a film of it there would be.)
			LieRough[i] = LieDeep[i] = FMath::Max(LieOver[i] - Stand - Rest, 0.f) + Bulk / (0.727f * UE_PI * Far * Far) * Dense;
		});
		LieSure = LieOpen;
		for (int32 Round = 0; Round < 4; ++Round)
		{
			LieDeepNext = LieDeep;
			LieSureNext = LieSure;
			ParallelFor(TEXT("SomaFluidEvens"), Count, 1024, [this, OverSquared](int32 i)
			{
				if (LieShare[i] <= 0.05f)
				{
					return;
				}
				const FVector3f P = At[i];
				float Sum = LieSure[i] * LieDeep[i], By = LieSure[i];
				const int32* Mine = &Near[i * MostNear];
				for (int32 k = 0; k < NearNum[i]; ++k)
				{
					const int32 j = Mine[k];
					if (LieShare[j] <= 0.05f || LieSure[j] <= 0.f)
					{
						continue;
					}
					const float With = LieSure[j] * LieShare[j] * SomaFluidCounts(FMath::Min(FVector3f::DistSquared(At[j], P) * OverSquared, 1.f));
					Sum += With * LieDeep[j];
					By += With;
				}
				if (By > 1.e-4f)
				{
					LieDeepNext[i] = Sum / By;
					LieSureNext[i] = FMath::Max(LieSure[i], FMath::Min(By, 1.f));
				}
			});
			Swap(LieDeep, LieDeepNext);
			Swap(LieSure, LieSureNext);
		}
	}
	// (how thick the liquid lies at each is how hard the solid under it holds it back in the next step)
	FilmThick.SetNum(Count, EAllowShrinking::No);
	for (int32 i = 0; i < Count; ++i)
	{
		FilmThick[i] = bKnown && LieShare[i] > 0.05f ? LieDeep[i] : Rest;
	}
	// (That is all that the steps go by. What comes now is only how it looks.)
	if (!bToBeDrawn)
	{
		return;
	}
	ParallelFor(TEXT("SomaFluidShape"), Count, 512, [this, bKnown, Solids](int32 i)
	{
		const FVector3f P = At[i];
		// (each by its own size; and one much smaller than it says little about how the liquid round it is spread)
		const float Rest = Spacing, Bulk = Volume(), Over = 0.6f / Rest, Full = 0.14f * FMath::Square(Rest / 0.6f);
		const int32 Has = bKnown ? int32(NearNum[i]) : 0;
		const int32* Mine = bKnown ? &Near[i * MostNear] : nullptr;
		FVector3f Mean = P;
		float Weight = 1.f;
		for (int32 k = 0; k < Has; ++k)
		{
			const FVector3f& Other = At[Mine[k]];
			const float Share = FMath::Max(1.f - FMath::Cube(FVector3f::Dist(P, Other) * Over), 0.f) * FMath::Min(Volume() / Bulk, 1.f);
			Mean += Other * Share;
			Weight += Share;
		}
		Mean /= Weight;
		FVector3f Middle = P, Ratio = FVector3f::ZeroVector;
		FQuat4f Turned = FQuat4f::Identity;
		// (as wide as a particle on its own: its own spacing, each way)
		float Free[6] = { 1.f / (Rest * Rest), 1.f / (Rest * Rest), 1.f / (Rest * Rest), 0.f, 0.f, 0.f };
		if (Has >= 3)
		{
			float Spread[3][3] = { { 0.f, 0.f, 0.f }, { 0.f, 0.f, 0.f }, { 0.f, 0.f, 0.f } };
			const auto Counted = [&Spread, &Mean](const FVector3f& Point, float Share)
			{
				const FVector3f Off = Point - Mean;
				Spread[0][0] += Share * Off.X * Off.X;
				Spread[0][1] += Share * Off.X * Off.Y;
				Spread[0][2] += Share * Off.X * Off.Z;
				Spread[1][1] += Share * Off.Y * Off.Y;
				Spread[1][2] += Share * Off.Y * Off.Z;
				Spread[2][2] += Share * Off.Z * Off.Z;
			};
			Counted(P, 1.f);
			for (int32 k = 0; k < Has; ++k)
			{
				const FVector3f& Other = At[Mine[k]];
				Counted(Other, FMath::Max(1.f - FMath::Cube(FVector3f::Dist(P, Other) * Over), 0.f) * FMath::Min(Volume() / Bulk, 1.f));
			}
			for (int32 r = 0; r < 3; ++r)
			{
				for (int32 c = r; c < 3; ++c)
				{
					Spread[r][c] /= Weight;
					Spread[c][r] = Spread[r][c];
				}
			}
			float Axes[3][3], Lengths[3];
			SomaFluidAxes(Spread, Axes, Lengths);
			FVector3f X(Axes[0][0], Axes[1][0], Axes[2][0]), Y(Axes[0][1], Axes[1][1], Axes[2][1]);
			X = X.GetSafeNormal(1.e-8f, FVector3f::ForwardVector);
			Y = (Y - X * (Y | X)).GetSafeNormal(1.e-8f, FVector3f::RightVector);
			// (the third at right angles to the other two, right-handed with them: it stands for the third axis either way round)
			const FVector3f Z = X ^ Y;
			Turned = FQuat4f(FMatrix44f(X, Y, Z, FVector3f::ZeroVector)).GetNormalized();
			Ratio = FVector3f(FMath::Sqrt(FMath::Max(Lengths[0], 0.f) / Full), FMath::Sqrt(FMath::Max(Lengths[1], 0.f) / Full), FMath::Sqrt(FMath::Max(Lengths[2], 0.f) / Full));
			// (drawn most of the way to the middle of those round it: a jet three particles thick is then one round
			// stream, and not the plait their places make of it)
			Middle = FMath::Lerp(P, Mean, 0.85f);
			// (it reaches twice the spacing along an axis the liquid is spread along as in its midst, half that along
			// one it is not spread along at all)
			const FVector3f Wide = FVector3f(FMath::Clamp(Ratio.X, 0.5f, 1.f), FMath::Clamp(Ratio.Y, 0.5f, 1.f), FMath::Clamp(Ratio.Z, 0.5f, 1.f)) * (2.f * Rest);
			const FVector3f Inv(1.f / (Wide.X * Wide.X), 1.f / (Wide.Y * Wide.Y), 1.f / (Wide.Z * Wide.Z));
			Free[0] = Inv.X * X.X * X.X + Inv.Y * Y.X * Y.X + Inv.Z * Z.X * Z.X;
			Free[1] = Inv.X * X.Y * X.Y + Inv.Y * Y.Y * Y.Y + Inv.Z * Z.Y * Z.Y;
			Free[2] = Inv.X * X.Z * X.Z + Inv.Y * Y.Z * Y.Z + Inv.Z * Z.Z * Z.Z;
			Free[3] = Inv.X * X.X * X.Y + Inv.Y * Y.X * Y.Y + Inv.Z * Z.X * Z.Y;
			Free[4] = Inv.X * X.X * X.Z + Inv.Y * Y.X * Y.Z + Inv.Z * Z.X * Z.Z;
			Free[5] = Inv.X * X.Y * X.Z + Inv.Y * Y.Y * Y.Z + Inv.Z * Z.Y * Z.Z;
		}
		DrawTurn[i] = Turned;
		DrawSpread[i] = Ratio;
		// What lies on something solid is part of the layer there: its volume is spread over the solid's surface round
		// the place under it. As wide as evens out how the particles happen to lie (the more of them lie round it, the
		// wider: one on its own is a small low dome); and no wider than the solid is round there, for the layer is
		// worked out as if the solid were flat that far. On what is rounder than that (a finger, an edge) it counts
		// as liquid in the air does.
		// That is for a film as thin as its particles or little more, which would not be whole and even without. What is
		// deeper than three of them is drawn by the particles themselves, as what is in the air is: that is as even, and
		// right where the solid bends or two solids meet, which a deep layer is not (a thick coat had a groove round it, and
		// pits, where the one went over into the other). Where they do, at three particles, each is drawn in full, and the
		// skin is the further out of the two: they are the same there to a tenth of a particle. What it lies on, and how
		// far over that it is, stays known for all of it.
		// (But for what wets nothing at all, such as liquid in a skin: a layer spreads its edge out over the solid, and a ball that stands on it had a brim.)
		float Lies = bKnown ? LieShare[i] * (1.f + FMath::Min(StuffOf(i).Wets, 0.f)) : 0.f;
		// (And what dries up counts for less and less in both, and lies the thinner: a film sinks into what it lies on, a drop grows small, and
		// where one is taken out in the end there was nothing of it to be seen.)
		const float Shown = FMath::Min(Shows[i], 1.f);
		const float Many = Lies > 0.f ? LieDeep[i] / Rest : 0.f;
		const float AsLayer = 1.f - FMath::SmoothStep(3.f, 3.5f, Many), AsFree = FMath::SmoothStep(2.5f, 3.f, Many);
		FSomaFluidLayer& Layer = Layered[i];
		Layer.On = P;
		Layer.Faces = FVector3f::UpVector;
		Layer.Reach = Rest;
		Layer.Share = 0.f;
		Layer.Volume = 0.f;
		Layer.Top = 0.f;
		Layer.Deep = 0.f;
		Layer.Film = 0.f;
		if (Lies > 0.01f)
		{
			const FVector3f Way = LieFaces[i];
			const FVector3f Foot = P - Way * LieOver[i];
			float Company = 0.f, Bent = 0.f, Apart = 0.f, Held = 0.f;
			for (int32 k = 0; k < Has; ++k)
			{
				const int32 j = Mine[k];
				const float Theirs = LieShare[j];
				if (Theirs <= 0.05f)
				{
					continue;
				}
				const FVector3f By = P - At[j];
				const float Lift = By | LieFaces[j];
				Held = FMath::Max(Held, Theirs * FMath::SmoothStep(0.3f * Rest, 0.7f * Rest, Lift) * (1.f - FMath::SmoothStep(0.5f * Rest, Rest, FMath::Sqrt(FMath::Max(By.SizeSquared() - Lift * Lift, 0.f)))));
				Company += Theirs;
				Bent += Theirs * FVector3f::DistSquared(LieFaces[j], Way);
				// (two that lie one over the other have the same place under them, near enough: what their two ways differ
				// by is then counted over half a spacing, not over nothing)
				Apart += Theirs * (FVector3f::DistSquared(At[j] - LieFaces[j] * LieOver[j], Foot) + 0.25f * Rest * Rest);
			}
			float Across = Rest * FMath::Lerp(1.25f, 2.2f, FMath::Clamp(Company / 4.f, 0.f, 1.f));
			float Film = FMath::SmoothStep(1.5f, 4.f, Company);
			const float Wet = StuffOf(i).Wets;
			if (Wet > 0.f)
			{
				// A liquid that wets what it lies on is a film there however few of its particles are left: each is
				// spread as wide as it takes to meet its neighbours (2.2 times as far as they lie apart, which is
				// what the layer's thickness there says; no wider than four spacings), so a thin film is whole and
				// not a scatter of spots.
				const float Least = Bulk / FMath::Square(4.f / 2.2f * Rest);
				const float Spaced = FMath::Sqrt(Bulk / FMath::Clamp(LieDeep[i], Least, Rest));
				Across = FMath::Lerp(Across, 2.2f * Spaced, Wet);
				Film = FMath::Lerp(Film, 1.f, Wet);
			}
			// (by how the ways differ that those round it have under them; and by how the solid itself bends there, for on a leg it can have none but those over and under it round it, whose ways are all alike.
			// Coarse liquid in patches on a shin was drawn as flat plates without that, which stood out on both sides of the leg and had square steps for edges)
			const bool bByThem = Apart > 1.e-5f && Bent > 1.e-8f * Apart;
			FSomaFluidTouch On;
			On.Bends = LieBends[i];
			if (const float Bends = On.Bent(); bByThem || Bends > 0.f)
			{
				// (half as far as the solid's surface takes to turn through one radian)
				const float Flat = FMath::Min(bByThem ? 0.5f * FMath::Sqrt(Apart / Bent) : 1.e9f, Bends > 0.f ? 0.24f * Rest / FMath::Sqrt(Bends) : 1.e9f), LiesFlat = FMath::SmoothStep(0.8f * Rest, 1.3f * Rest, Flat);
				Across = FMath::Min(Across, FMath::Max(Flat, Rest));
				const float Drop = Lies * (1.f - LiesFlat) * AsLayer;
				Lies *= LiesFlat;
				if (Drop > 0.01f)
				{
					// (What is no layer for that is a drop, and is drawn on the solid. A layer begins there wherever its particles are; a drop would be seen where its particle came to rest, and that is not on a thin limb: how far off a solid
					// is told as a mean of all that lies within reach of the particle, and most of a finger or a thin arm lies further back than what is next to it. Lumps hung in the air there, up to a particle's width beside a hand. So it goes to
					// the very point of the solid that is nearest, by as much as that is further off than was told, a little into it, and all the way if it stopped short of it with nothing under it. What is deep hangs nowhere.)
					const float Told = LieOver[i];
					FVector3f There;
					const FVector3f Goes = Solids && Solids->PointNearest(LieSolid[i], P, There) ? There - P : Way * -Told;
					const float Off = Goes.Size();
					const float Hangs = FMath::Clamp(Told - 0.45f * Rest, 0.f, 0.55f * Rest) * (1.f - FMath::SmoothStep(1.2f * Rest, 1.6f * Rest, Told)) * (1.f - Held);
					Middle += Goes * (Drop * (FMath::Max(Off - Told, 0.f) + 0.15f * Rest + Hangs) / FMath::Max(Off, 0.1f * Rest));
				}
			}
			if (Lies > 0.01f)
			{
				Layer.On = Foot;
				Layer.Faces = Way;
				Layer.Reach = Across;
				Layer.Share = Lies * Shown;
				Layer.Volume = Lies * Bulk * AsLayer * Shown;
				Layer.Top = LieTop[i] + 0.5f * Rest;
				Layer.Deep = LieDeep[i] * AsLayer * Shown;
				Layer.Film = Film;
			}
			else
			{
				Lies = 0.f;
			}
		}
		else
		{
			Lies = 0.f;
		}
		FSomaFluidBlob& Blob = Shaped[i];
		Blob.At = DrawAt[i] = Middle;
		Blob.Xx = Free[0];
		Blob.Yy = Free[1];
		Blob.Zz = Free[2];
		Blob.Xy = Free[3];
		Blob.Xz = Free[4];
		Blob.Yz = Free[5];
		// (so much at its middle that all it counts for, over all of space, is what of its volume is not in a layer:
		// the count falls off as (1 - q^2)^3, which over all of space comes to 64 pi / 315 of the three reaches
		// multiplied)
		const float Tight = Blob.Xx * (Blob.Yy * Blob.Zz - Blob.Yz * Blob.Yz) - Blob.Xy * (Blob.Xy * Blob.Zz - Blob.Yz * Blob.Xz) + Blob.Xz * (Blob.Xy * Blob.Yz - Blob.Yy * Blob.Xz);
		// (and what is still in the pipe it comes out of is not seen)
		// (What stands out of the layer as that is evened out, by up to a particle's width and more, as the root of a string
		// does where it leaves the coat it hangs from, is drawn as what is in the air is, as well: or the string would begin at
		// a flat end. And so is what lies next to any that is drawn so: the two skins then reach into one another, and a string
		// runs out of its coat, and a stream into the pool it falls on, where there was a gap a particle wide between them.)
		float Out = 0.f;
		if (Lies > 0.f)
		{
			const auto InAir = [this, Rest](int32 j)
			{
				return InPipe(j) ? 0.f : FMath::Max(1.f - LieShare[j], FMath::SmoothStep(0.3f, 0.9f, (LieOver[j] - LieDeep[j]) / Rest + 0.55f));
			};
			Out = InAir(i);
			for (int32 k = 0; k < Has; ++k)
			{
				const float Beside = 1.f - FMath::SmoothStep(Rest, 1.6f * Rest, FVector3f::Dist(At[Mine[k]], P));
				Out = Beside > Out ? FMath::Max(Out, Beside * InAir(Mine[k])) : Out;
			}
		}
		// (what is only partly in the layer counts here in full from half on: each of the two counting for a half would leave
		// a groove there)
		Blob.Counts = InPipe(i) ? 0.f : FMath::Max3(FMath::Min(2.f - 2.f * Lies, 1.f), AsFree, Out) * Bulk * 1.5667f * FMath::Sqrt(FMath::Max(Tight, 0.f)) * Shown;
	});
	SaidLayers = SaidNarrowed = 0;
	SaidReachLeast = 1.e9f;
	SaidReachMost = 0.f;
	double Sum = 0.0;
	for (int32 i = 0; i < Count; ++i)
	{
		const FSomaFluidLayer& Layer = Layered[i];
		if (Layer.Share > 0.5f)
		{
			++SaidLayers;
			SaidNarrowed += Layer.Reach < 1.9f * Rest ? 1 : 0;
			SaidReachLeast = FMath::Min(SaidReachLeast, Layer.Reach);
			SaidReachMost = FMath::Max(SaidReachMost, Layer.Reach);
			Sum += double(Layer.Reach);
		}
	}
	SaidReachMean = SaidLayers > 0 ? float(Sum / double(SaidLayers)) : 0.f;
	SaidReachLeast = SaidLayers > 0 ? SaidReachLeast : 0.f;
	double Thicks = 0.0, Roughs = 0.0;
	SaidOpen = 0;
	for (int32 i = 0; bKnown && i < Count; ++i)
	{
		if (Layered[i].Share > 0.5f && LieOpen[i] > 0.5f)
		{
			++SaidOpen;
			Thicks += double(LieDeep[i]);
			Roughs += double(FMath::Square(LieRough[i] - LieDeep[i]));
		}
	}
	SaidThick = SaidOpen > 0 ? float(Thicks / double(SaidOpen)) : 0.f;
	SaidThickRough = SaidOpen > 0 ? float(FMath::Sqrt(Roughs / double(SaidOpen))) : 0.f;
	double OffSquared[2] = { 0.0, 0.0 }, TurnSquared[2] = { 0.0, 0.0 };
	int32 Counted[2] = { 0, 0 };
	SaidDeep[0] = SaidDeep[1] = SaidDeep[2] = SaidDeep[3] = 0;
	for (int32 i = 0; bKnown && i < Count; ++i)
	{
		if (Layered[i].Share <= 0.5f)
		{
			continue;
		}
		++SaidDeep[FMath::Clamp(int32(LieOver[i] / Rest), 0, 3)];
		const FVector3f Foot = Layered[i].On, Way = Layered[i].Faces;
		FVector3f Ways = FVector3f::ZeroVector;
		float Off = 0.f, By = 0.f;
		const int32* Mine = &Near[i * MostNear];
		for (int32 k = 0; k < NearNum[i]; ++k)
		{
			const int32 j = Mine[k];
			if (Layered[j].Share > 0.5f)
			{
				Off += (Foot - Layered[j].On) | Layered[j].Faces;
				Ways += Layered[j].Faces;
				By += 1.f;
			}
		}
		if (By >= 3.f)
		{
			const int32 Which = LieOver[i] < Rest ? 0 : 1;
			OffSquared[Which] += double(FMath::Square(Off / By));
			TurnSquared[Which] += double(FMath::Square(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Ways.GetSafeNormal() | Way, -1.f, 1.f)))));
			++Counted[Which];
		}
	}
	for (int32 Which = 0; Which < 2; ++Which)
	{
		SaidFootOff[Which] = Counted[Which] > 0 ? float(FMath::Sqrt(OffSquared[Which] / double(Counted[Which]))) : 0.f;
		SaidTurnOff[Which] = Counted[Which] > 0 ? float(FMath::Sqrt(TurnSquared[Which] / double(Counted[Which]))) : 0.f;
	}
}
