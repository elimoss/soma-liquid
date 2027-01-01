#pragma once

#include "CoreMinimal.h"
#include "SomaFluidGpu.h"
#include "SomaFluidPull.h"

#include <atomic>

/**
 * How one liquid behaves, in the measures the solver goes by. Of(): worked out from one number, how thick the
 * liquid is (0: water; 1: thick honey).
 */
struct FSomaFluidStuff
{
	/** How hard it is to shear (cm2 a second): water 0.01, oil 2.5, thick honey 200. */
	float Viscosity = 0.01f;
	/** The pull of its surface: 1 is a surface tension of 109 cm3/s2 (over its density; real water 72, honey about 50). */
	float Coheres = 0.45f;
	/** How hard it is drawn to a solid it lies on (0 to 1): what lets it hang under one. */
	float Clings = 0.3f;
	/** The rate at which the edge of a wetted patch holds back liquid that runs along a solid (per second), over what its thickness costs it. */
	float Drags = 6.f;
	/** What a drop on its own has to be pulled with before it runs at all (cm/s2). */
	float Pins = 60.f;
	/**
	 * How far what lies thin on a solid is drawn as a film (0: each particle a drop of its own; 1: a film, however
	 * few particles are left of it, each spread as wide as it takes to meet the next). Water is nearly that on
	 * what it has wetted, honey wholly. Less than nothing, down to -1: it lies on nothing as a layer does either, and is drawn as what is in the air is.
	 */
	float Wets = 0.85f;
	/**
	 * How much of it stays where it comes down on a solid (0: it comes off again with a quarter of the speed it
	 * struck with and a little over, and spatters; 1: none of it does).
	 */
	float Stays = 0.f;
	/** g a cm3. */
	float Density = 1.f;
	/**
	 * How hard it springs back when it has been drawn out, bent or slid: how stiff it is over how dense it is (cm2/s2; a
	 * stiffness of 100 Pa in a liquid as heavy as water is 1000). What does that in a real liquid are long strands in it
	 * (cheese's protein, slime's polymer) that hold on to one another. Nothing: it has none, as water, oil and honey have none.
	 */
	float Springs = 0.f;
	/** For how long it remembers how it was drawn out (s): its strands let go of one another and take hold anew where they are then. */
	float Remembers = 1.f;
	/**
	 * To how many times their length its strands can be drawn out until they are taut: near that they pull ever harder, and let go the
	 * sooner. It is what makes a thread of it even, and long: where it has been drawn thin it is the harder to draw further, so more is
	 * drawn out of what it hangs from instead. Nothing: however far.
	 */
	float Stretches = 0.f;
	/** How far it can be drawn out before its strands break: to so many times its length. Nothing: they never do. */
	float Tears = 0.f;
	/** How long what has torn takes to hold together again (s). Nothing: it never does. */
	float Knits = 0.f;
	/** How much harder it hits than a liquid as heavy as that does: 1 is as hard as it really would. (Only what it pushes a body with goes by it, and by its Density: PushOf.) */
	float Hits = 1.f;
};

/** What a point of liquid has next to it of what is solid. */
struct FSomaFluidTouch
{
	/** How far from the solid's surface (cm; under 0: inside it), which way the surface faces there, and how it is moving. */
	float Distance = 1.e9f;
	FVector3f Faces = FVector3f::UpVector;
	FVector3f Going = FVector3f::ZeroVector;
	/** Which solid: under 0 none; else the clouds first (in the order they were added), then the surfaces, then the shapes. And which point of a cloud, or triangle of a surface. */
	int32 Solid = INDEX_NONE;
	int32 Element = INDEX_NONE;
	/** For Element where Solid is none: what is touched has still to be looked for (of a particle that has come back: FSomaFluidSolver::Gives). */
	static constexpr int32 NotLookedFor = -2;
	/**
	 * How much a surface that changes shape bends within reach (two spacings) of here, in 254ths: by how much the mean of the ways it faces there is shorter than one of them. 0: not at all, or nobody knows (a mesh that keeps
	 * its shape, a rigid thing). On a rod it goes by the square of the spacing over the rod's radius, and is some 0.2 of that: 30 on a shin at a spacing of 4.5 cm, 1 at one of 0.8.
	 * Where it faces so many ways that they say nothing together (a finger, both sides of a cloth) it is what those bend that are turned here: a cloth is flat then, and a finger isn't.
	 */
	uint8 Bends = 0;
	/** The same as a share of one. */
	float Bent() const { return float(Bends) / 254.f; }
	/** Whether there may be another solid here that faces another way: more than one lies within reach, or one whose surface faces more ways than one here. */
	bool bMore = false;
};

/**
 * What is solid to the liquid in a frame, in the solver's own space (cm).
 * - Clouds: surfaces that change shape (skin, what is worn, any skinned mesh), as points of them with the way the
 *   surface faces at each. No point of the surface is further from one of its points than Covers.
 * - Surfaces: triangle meshes that keep their shape (the level), solid from both sides.
 * - Shapes: rigid things (balls, boxes, rods with round ends, hulls).
 * Filled afresh each frame, then asked from many threads at once.
 */
class FSomaFluidSolids
{
public:
	struct FCloud
	{
		/** Its points now, which way it faces at each, and how each is moving (cm/s). */
		TArray<FVector3f> At;
		TArray<FVector3f> Faces;
		TArray<FVector3f> Going;
		/**
		 * For a mesh that gives only its points near the liquid, so that which point has which number changes from
		 * frame to frame: From, for each point, which place of the mesh it is (a number that stays the mesh's own:
		 * a vertex, or a place between vertices); Where, for each place of the mesh, which point here it is now
		 * (not among them: INDEX_NONE). Empty: its points keep their numbers, or nothing is said about them.
		 */
		TArray<int32> From;
		TArray<int32> Where;
		/** A game's own: the vertex of its mesh each point is, or is nearest to. (Nothing here goes by it.) */
		TArray<int32> Vertex;
		/** (fault finding, soma.FluidRoom 2) For each point, whether it would not have been here with 1. Nothing here goes by it. */
		TArray<uint8> Missed;
		/**
		 * Which part of a body each point is of, as a number that is the game's own, from 1: what the liquid pushes that part with is told by
		 * it (FSomaFluidSolver::PushOf). Nothing: a place that is told of no push. Empty: none of it is.
		 */
		TArray<int32> Part;
		/** How far a point of it speaks for the surface round it (cm). */
		float Covers = 1.2f;
		/** It is no skin, nor anything that gives as one does, but a thing that has stood just as it is for a while: a basin, a cloth that hangs still. Liquid may freeze onto it as onto a floor (IsSkin). */
		bool bStands = false;
		/**
		 * How long its points took to go as Going says (seconds): the time its movement over the frame covers, which
		 * is not always the time the liquid's frame covers (a body whose physics the engine steps through less than
		 * a long frame; a game's frame longer than the liquid goes through). Zero: as long as the liquid's frame.
		 */
		float Took = 0.f;
		/**
		 * It has been put somewhere else all of a piece since the last frame, besides moving (a body carried through
		 * time its physics lost): what was at P is at Jump * P, turned by JumpTurn, and Going is told without that.
		 * What lay on it is put there with it (Step).
		 */
		bool bJumped = false;
		FMatrix44f Jump = FMatrix44f::Identity;
		FQuat4f JumpTurn = FQuat4f::Identity;
		/** A game's own mark for it. */
		int32 Tag = INDEX_NONE;
		/**
		 * For one without a mark: a number from 0 that it has in the next frame again, if its places have numbers too (From, which goes up
		 * from point to point then; Where is not needed). What lies on it goes with the very place that it lay on, as on one with a mark.
		 * None: where that place has gone is looked for, for each particle in every frame.
		 */
		int32 Again = INDEX_NONE;
		/** What it is known by from one frame to the next. INDEX_NONE: nothing. */
		int32 KnownBy() const { return Tag != INDEX_NONE ? Tag : Again != INDEX_NONE ? INDEX_NONE - 1 - Again : INDEX_NONE; }
		/** Which point a place of its mesh is now. INDEX_NONE: it is not among them. */
		int32 PointOf(int32 Place) const;
		/** Somebody's skin may be of several meshes, as where a head is one of its own: those that are of one body have the same number. None: it is by itself. (Which places are wetted by what lies there goes by it, FSomaFluidMarks; nothing that is solid does.) */
		int32 Body = INDEX_NONE;
		FBox3f Bounds = FBox3f(ForceInit);
		/**
		 * Whether each point is one of those that speak for the surface (1). Where points lie much closer together than Covers, a few of them say as
		 * much as all: only those are asked where the surface is (Nearest, Another), here and on the graphics chip. Empty: all of them speak. Whoever
		 * wants the points near a place has all of them (EachNear).
		 */
		TArray<uint8> Speaks;
		/**
		 * Points by the cell they lie in, each Cell across. The cells are counted round: the one Cells further on along an
		 * axis has the same number again. So the lists are as many whatever the room the points take up (a person's skin in
		 * cells of its own took two million), no two cells near each other share one, and points of another cell in the same
		 * list are far off: whoever looks through it goes by how far off each is.
		 * How many cells there are goes by how many points there are (CellsFor). All of them are cleared, summed and handed to the
		 * graphics chip each frame, and most of what is worn is small: a glove or a ring with as many as a whole skin has
		 * took as long as the skin, and twelve such pieces twelve times as long.
		 */
		struct FCells
		{
			FIntVector Cells = FIntVector(LeastCells);
			TArray<int32> CellStart;
			/**
			 * By row of cells, a bit a cell: whether any of its points is in that cell or in one next to it. (A row with fewer
			 * than sixty-four has them again and again: the bit of cell X is that of X & 63 in every row.)
			 */
			TArray<uint64> CellNear;
			TArray<int32> CellPoints;
			TArray<int32> Cursor;
			int32 CellAt(int32 X, int32 Y, int32 Z) const
			{
				return ((Z & (Cells.Z - 1)) * Cells.Y + (Y & (Cells.Y - 1))) * Cells.X + (X & (Cells.X - 1));
			}
		};
		/** Along each axis: at the least (as far as anything looks from one place without coming round to where it began) and at the most. Powers of two. */
		static constexpr int32 LeastCells = 8, MostCells = 64;
		static FIntVector CellsFor(int32 NumPoints);
		float Cell = 1.f;
		/** Those that speak; and all of them, if those are not all. */
		FCells Speaking;
		FCells Every;
		const FCells& All() const { return Speaks.Num() > 0 ? Every : Speaking; }
		bool bSorted = false;
	};
	struct FSurface
	{
		TArray<FVector3f> At;
		TArray<uint32> Triangles;
		/** How it is moving, all of a piece: its middle (cm/s), its turning (radians a second) about Middle. */
		FVector3f Going = FVector3f::ZeroVector;
		FVector3f Turning = FVector3f::ZeroVector;
		FVector3f Middle = FVector3f::ZeroVector;
		int32 Tag = INDEX_NONE;
		/** As a cloud's points have it: which part of a body it is (nothing: none that is told of a push). */
		int32 Part = 0;
		FBox3f Bounds = FBox3f(ForceInit);
		FVector3f Low = FVector3f::ZeroVector;
		float Cell = 1.f;
		FIntVector Cells = FIntVector::ZeroValue;
		TArray<int32> CellStart;
		TArray<int32> CellTriangles;
		/** By triangle its three corners and the plane it lies in (which way it faces, w: how far along that; nothing: it has no area), four after each other: what is asked of it. */
		TArray<FVector4f> Corners;
		bool bSorted = false;

		/** Sorts its triangles into cells. Once, for a surface that keeps its shape and its place; bOften: again in a moment, for it moves (fewer cells, so quicker done and slower asked). What is found is the same whatever the cells. */
		void Sort(float Reach, bool bOften = false);
		/** How far a point is over the plane a triangle lies in: no nearer than that is any of it. */
		float Over(int32 Triangle, const FVector3f& Point) const
		{
			const FVector4f& Plane = Corners[4 * Triangle + 3];
			return Point.X * Plane.X + Point.Y * Plane.Y + Point.Z * Plane.Z - Plane.W;
		}
	};
	struct FShape
	{
		enum class EKind : uint8
		{
			Ball,
			Box,
			Rod,
			Hull
		};
		EKind Kind = EKind::Ball;
		/** Where it is: its middle and its turn. A box by its half sizes; a ball and a rod by Radius; a rod by half the length between its end balls' middles, along its own Z; a hull by planes (PlaneFirst, PlaneNum), each facing out, in its own space. */
		FVector3f Middle = FVector3f::ZeroVector;
		FQuat4f Turn = FQuat4f::Identity;
		FVector3f Half = FVector3f::ZeroVector;
		float Radius = 0.f;
		float HalfLength = 0.f;
		int32 PlaneFirst = 0;
		int32 PlaneNum = 0;
		/** How far its furthest point is from its middle (a hull's; the others' is worked out). */
		float Round = 0.f;
		/** How it is moving: its middle (cm/s), and its turning (radians a second, about its middle). */
		FVector3f Going = FVector3f::ZeroVector;
		FVector3f Turning = FVector3f::ZeroVector;
		FBox3f Bounds = FBox3f(ForceInit);
		int32 Tag = INDEX_NONE;
		/** As a cloud's points have it: which part of a body it is (nothing: none that is told of a push). */
		int32 Part = 0;
	};

	/** (the clouds keep their arrays from frame to frame: a body's skin is tens of thousands of points) */
	TArray<FCloud> Clouds;
	int32 NumClouds = 0;
	TArray<TSharedPtr<const FSurface, ESPMode::ThreadSafe>> Surfaces;
	TArray<FShape> Shapes;
	TArray<FVector4f> Planes;
	/**
	 * Which of the shapes may be near a place: the room where the liquid is in cells, and for each the numbers of the shapes that reach into
	 * it (their Bounds), the lowest first. A furnished room is hundreds of shapes; each particle asks which of them it is at, and one that flies fast asks
	 * it for each bit of its way that is as long as it is wide. (One that is outside of the room has the nearest cell: so nothing is ever missed.)
	 */
	struct FShapeCells
	{
		FVector3f Low = FVector3f::ZeroVector;
		/** How many cells there are to a cm. */
		float Per = 1.f;
		FIntVector Cells = FIntVector(1, 1, 1);
		/** For each cell where its shapes' numbers begin in here, then where the last one's end, and then those numbers. */
		TArray<uint32> At;

		FIntVector CellAt(const FVector3f& Place) const
		{
			const FVector3f In = (Place - Low) * Per;
			return FIntVector(int32(FMath::Clamp(FMath::FloorToFloat(In.X), 0.f, float(Cells.X - 1))), int32(FMath::Clamp(FMath::FloorToFloat(In.Y), 0.f, float(Cells.Y - 1))),
				int32(FMath::Clamp(FMath::FloorToFloat(In.Z), 0.f, float(Cells.Z - 1))));
		}
	};
	FShapeCells ShapeCells;
	/** The numbers of the shapes that may be near a place, the lowest first. (None before Sort.) */
	TConstArrayView<uint32> ShapesNear(const FVector3f& Place) const
	{
		if (ShapeCells.At.Num() < 2)
		{
			return TConstArrayView<uint32>();
		}
		const FIntVector In = ShapeCells.CellAt(Place);
		const uint32* const From = ShapeCells.At.GetData() + (In.Z * ShapeCells.Cells.Y + In.Y) * ShapeCells.Cells.X + In.X;
		return TConstArrayView<uint32>(ShapeCells.At.GetData() + From[0], int32(From[1] - From[0]));
	}
	/** The highest number of a part among them, as Sort() finds it. Nothing: nobody is to be told of a push, and none is worked out. */
	int32 MostPart = 0;
	/** (fault finding) Where it is counted how often a step on the processor finds a point within a drop's reach that FCloud::Missed says would not have been there. None: nobody wants to know. */
	std::atomic<int32>* Sought = nullptr;
	/** Which these are: another number each time they are begun afresh. */
	uint32 Made = 0;

	void Reset();
	/** The next cloud to fill: emptied, its arrays kept. */
	SOMALIQUID_API FCloud& AddCloud();
	/**
	 * Sorts every cloud's points into its cells, and the shapes into theirs: called once all are filled, before any is asked. Goes: how far
	 * a point can have come at once when it is asked for (Nearest: From). Liquid: where those that ask are, if that is known; what is
	 * asked for elsewhere is found as well, only more slowly.
	 */
	SOMALIQUID_API void Sort(float Reach, float Goes = 0.f, const FBox3f& Liquid = FBox3f(ForceInit));
	/**
	 * The solid nearest a point, if one is within Reach of it (or the point is in one). From: where the point was
	 * before: a point that has gone through a surface from there is told so (it is inside, by how far it is past).
	 */
	SOMALIQUID_API bool Nearest(const FVector3f& Point, const FVector3f& From, float Reach, FSomaFluidTouch& Out) const;
	/**
	 * And the solid nearest a point that faces another way than those it has been told of already, and stands up in front of
	 * them (Had: the first as Nearest has it for the same point): the wall, for one in the corner of a floor and a wall, and
	 * then the other wall; the side, for one in the slit between an arm and the side it hangs by. Not the other face of an
	 * edge that sticks out.
	 */
	bool Another(const FVector3f& Point, float Reach, const FSomaFluidTouch* const* Had, int32 NumHad, FSomaFluidTouch& Out) const;
	/** How far a place is from a shape's surface (cm; under 0: inside it), and which way the surface faces there. */
	SOMALIQUID_API float OffShape(const FShape& Shape, const FVector3f& Point, FVector3f& OutFaces) const;
	/** One that came to a point from another place and on its way went into a box or a hull, or clean through it: how far it is past the face it came in by (less than nothing), and which way that faces. Leaves both as they are where it did not. */
	void Enters(const FShape& Shape, const FVector3f& From, const FVector3f& Point, float& InOutDistance, FVector3f& InOutFaces) const;
	/** The point of a cloud nearest a place, of those that speak for it and are no further off than they speak for (FCloud::Covers). False: there is none, or it is no cloud. */
	bool PointNearest(int32 Index, const FVector3f& Place, FVector3f& Out) const;
	/** Calls Fn with each point of a cloud that lies within so far of a place, and how far off it is, squared. (bSpeaking: only with those that speak for it.) */
	template <typename FnType>
	void EachNear(int32 Index, const FVector3f& Point, float Radius, FnType&& Fn, bool bSpeaking = false) const
	{
		if (!Clouds.IsValidIndex(Index) || Index >= NumClouds || !Clouds[Index].bSorted)
		{
			return;
		}
		const FCloud& Cloud = Clouds[Index];
		const FCloud::FCells& By = bSpeaking ? Cloud.Speaking : Cloud.All();
		const FVector3f In = Point / Cloud.Cell;
		const float Span = Radius / Cloud.Cell, RadiusSquared = Radius * Radius;
		const auto From = [Span](float Lies) { return FMath::FloorToInt32(Lies - Span); };
		// (never round to where it began)
		const auto To = [Span, &From](float Lies, int32 Cells) { return FMath::Min(FMath::FloorToInt32(Lies + Span), From(Lies) + Cells - 1); };
		const int32 FirstX = From(In.X), LastX = To(In.X, By.Cells.X), LastY = To(In.Y, By.Cells.Y), LastZ = To(In.Z, By.Cells.Z);
		const int32* const Starts = By.CellStart.GetData();
		const int32* const Points = By.CellPoints.GetData();
		const FVector3f* const Places = Cloud.At.GetData();
		for (int32 z = From(In.Z); z <= LastZ; ++z)
		{
			for (int32 y = From(In.Y); y <= LastY; ++y)
			{
				// (The points of a row of cells lie one after the other, as the cells do: they are gone through in one run, or in two where the row comes round to its
				// beginning. Most cells are empty, and to look into each of them took longer than the points did.)
				const int32 Row = By.CellAt(0, y, z);
				for (int32 x = FirstX; x <= LastX;)
				{
					const int32 First = x & (By.Cells.X - 1), Cells = FMath::Min(LastX - x + 1, By.Cells.X - First);
					for (int32 k = Starts[Row + First], End = Starts[Row + First + Cells]; k < End; ++k)
					{
						const float OffSquared = FVector3f::DistSquared(Point, Places[Points[k]]);
						if (OffSquared < RadiusSquared)
						{
							Fn(Points[k], OffSquared);
						}
					}
					x += Cells;
				}
			}
		}
	}

	bool IsCloud(int32 Solid) const { return Solid >= 0 && Solid < NumClouds; }
	/** Whether it is somebody's skin, or something else that moves and gives as that does: any cloud but one that stands (FCloud::bStands). */
	bool IsSkin(int32 Solid) const { return IsCloud(Solid) && !Clouds[Solid].bStands; }
	bool IsSurface(int32 Solid) const { return Solid >= NumClouds && Solid < NumClouds + Surfaces.Num(); }
	bool IsShape(int32 Solid) const { return Solid >= NumClouds + Surfaces.Num() && Solid < NumClouds + Surfaces.Num() + Shapes.Num(); }
	/** What whoever put it there marked it with. */
	int32 TagOf(int32 Solid) const
	{
		return IsCloud(Solid) ? Clouds[Solid].Tag : IsSurface(Solid) ? Surfaces[Solid - NumClouds]->Tag : IsShape(Solid) ? Shapes[Solid - NumClouds - Surfaces.Num()].Tag : int32(INDEX_NONE);
	}
	/** Which part of a body what a point of liquid touches is of (nothing: none that is told of a push). */
	int32 PartOf(const FSomaFluidTouch& Touch) const;

private:
	static void SortCloud(FCloud& Cloud);
	/** (Speaking: only the points that do, and where any is near at all; otherwise every one) */
	static void SortPoints(const FCloud& Cloud, bool bSpeaking, FCloud::FCells& Into);
	void SortShapes(const FBox3f& Liquid);
};

/**
 * What a particle counts for where the liquid's skin is worked out (FSomaFluidSurface): most at a middle, less
 * the further off, and nothing beyond a reach that differs by the way. How far off a place at (dx, dy, dz) from the
 * middle is, as a share of the reach, squared: Xx dx dx + Yy dy dy + Zz dz dz + 2 (Xy dx dy + Xz dx dz + Yz dy dz).
 */
struct FSomaFluidBlob
{
	FVector3f At;
	float Xx, Yy, Zz, Xy, Xz, Yz;
	/** What it counts for at its middle. */
	float Counts;
};

/**
 * What a particle that lies on something solid counts for where the liquid's skin is worked out: its share of a
 * layer on the solid's surface. Its volume is spread over the surface round the place under it, as far as Reach,
 * and the layer is as thick at a place as the volumes spread there come to.
 */
struct FSomaFluidLayer
{
	/** The place under it on the solid's surface, and the way the surface faces there. */
	FVector3f On;
	FVector3f Faces;
	/** How far round that place its volume is spread (cm). */
	float Reach;
	/** How much of the particle lies so (0 to 1: the rest of it counts as liquid in the air does), and that much of its volume (cm3; nothing where the liquid is deep, and drawn as what is in the air is). Nothing: it is not in a layer. */
	float Share;
	float Volume;
	/** How far over the solid the liquid round it reaches at the most (cm). */
	float Top;
	/**
	 * How thick the layer is there (cm), evened out over the particles round it: what the layer's skin is drawn at.
	 * How the particles happen to lie (two close together here, a gap there) is then not seen in it.
	 */
	float Deep;
	/**
	 * How far it is part of a film (0 to 1), drawn at that evened thickness with a smooth outline; the rest of it is
	 * a drop on its own, drawn as its own volume heaped where it lies. A liquid that wets what it lies on is a film
	 * however few of its particles are about; one that does not is a film only where enough of them lie together.
	 */
	float Film;
};

/**
 * A liquid as particles of one size, each with its share of the liquid's volume, that go by the equations a liquid goes
 * by: its weight, its pressure, how hard it is to shear, and the pull of its surface.
 *
 * In each step the pressure is worked out that keeps the liquid's volume, for all of it at once (Presses): it is higher
 * where the liquid would be pressed together, and lower than the air's where it would be drawn apart, for no air can get
 * in: what sinks draws the rest after it. The speeds are evened out by how hard the liquid is to shear, a solid it lies
 * on holding it as liquid that goes as the solid does would, and its surface draws in, in the same set of equations
 * (Shears). Then every particle goes on by its speed, up to whatever solid is in its way and along that; and the
 * particles are kept evenly spread, which is no part of how the liquid goes (Spreads).
 *
 * Nothing in the step knows of drops, streams, sheets or strings: they are what the liquid does. Nor does
 * Shape(), which says how the liquid is to be drawn.
 */
class FSomaFluidSolver
{
public:
	/** How far apart its particles lie at rest (cm): each is that much liquid cubed. Set before the first particle. */
	float Spacing = 0.6f;
	/**
	 * How hard something solid holds back liquid that runs fast along it, for each cm/s of its speed (per cm): the
	 * friction of a thin fast film. At 0.1 a jet's water is down to a tenth of its speed a hand's breadth from
	 * where it struck, and water runs down a wall at some 70 cm a second.
	 */
	float Rubs = 0.1f;
	/**
	 * Of what springs back (FSomaFluidStuff::Springs): how hard the gaps in it are drawn shut where it lies loosely (1: by up to four
	 * times what its strands pull with; 0: not at all). It stands for the air, which presses on a string from all sides and lets nothing
	 * open up inside it as it gets thinner: what the liquid's own pressure does not do for particles that lie open.
	 */
	float StrandsShut = 1.f;
	int32 MostParticles = 24000;
	/** No particle goes faster than this (cm/s): faster than a jet from a wall or an orb that is thrown (1200). */
	float TopSpeed = 1500.f;
	FVector3f Gravity = FVector3f(0.f, 0.f, -980.f);
	TArray<FSomaFluidStuff> Stuffs;
	/** What draws some of it to a place besides its weight (none: nothing does). Where the rods are is told in the solver's own space, as the solids are, before each frame. */
	TArray<FSomaFluidPull> Pulls;
	/** How long before the end of the frame the step begins that is being taken (s). */
	float PullsFrom = 0.f;
	/** Which of them holds a particle, as the last steps left both (INDEX_NONE: it is loose). */
	int32 HeldBy(int32 Index) const;

	/**
	 * Per particle: where it is, how it moves, which liquid it is, how long it has been, and how long it has lain still
	 * on something. Less than nothing in Age: it is still in the pipe it comes out of, and so long from its mouth
	 * (InPipe).
	 */
	TArray<FVector3f> At;
	TArray<FVector3f> Going;
	TArray<uint8> Kind;
	TArray<float> Age;
	TArray<float> Lain;
	/** Per particle, a game's own: which of the orbs it has thrown the particle is of (USomaFluidComponent::Throw; 0: none). Kept with it, and nothing here goes by it. */
	TArray<uint8> Thrown;
	/** Per particle: where it was when they were last marked (Marks), or where it came in since. For whoever wants to know how the liquid has gone from then on; nothing here goes by it. */
	TArray<FVector3f> MarkedAt;
	/** Per particle, for drawing it: where it lies among the veins of a liquid that has some (SomaFluidVeins.h; 0: it has none). Kept with it as well, and nothing here goes by it. */
	TArray<uint16> Veins;
	/**
	 * Per particle, for drawing it: where it was in what it was cut out of, and a number of its own beside that (SomaFluidCut.h). For a liquid that something solid
	 * has melted into, which goes on looking at each place as that thing did there. Kept with it as well, and nothing here goes by it. Empty as long as none has any (SetCutFrom).
	 */
	TArray<FVector4f> CutFrom;
	void SetCutFrom(int32 Index, const FVector4f& Where);
	/**
	 * Per particle, for what dries up (FSomaFluidDrying): how much of it there is still to be seen, all of it from 1 on and nothing at 0; and by how much that
	 * grows less each second (0: it isn't drying up; less than nothing: it grows whole again). Only what it is drawn as goes by that (Shape). Until it is taken
	 * out it is liquid like any other, and runs, sticks and pushes in full.
	 */
	TArray<float> Shows;
	TArray<float> Dries;
	/**
	 * Per particle: how cold it is, from 0 (as it is by itself) to 1 (as hard to shear as liquid gets here: Coldest); and for how long it stays set (s; 0: it isn't). What is set is frozen solid: its speed is given, nothing
	 * moves it, and what is liquid next to it runs round it as round a wall. Whoever has the liquid says both, between the steps (FSomaFluidCold); here they are only gone by.
	 */
	TArray<float> Cold;
	TArray<float> Stays;
	/** How hard the coldest is to shear (cm2 a second). */
	static constexpr float Coldest = 1000.f;
	/**
	 * As long as any of the liquids springs back (FSomaFluidStuff::Springs; else nothing is kept here), per particle: how far the
	 * strands in it are drawn out, and which way (xx, yy, zz, xy, xz, yz: the mean of each strand's way times itself, against its
	 * length at rest, less what that is at rest: so at rest it is nothing); how much of them still holds (0 to 1); and how far it has
	 * strayed from where it would lie had it gone as those round it have (cm).
	 */
	struct FStrands
	{
		float Drawn[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
		float Hold = 1.f;
		FVector3f Strayed = FVector3f::ZeroVector;
		/** Nothing has drawn them out yet. */
		void LetsGo()
		{
			FMemory::Memzero(Drawn);
			Strayed = FVector3f::ZeroVector;
		}
	};
	TArray<FStrands> Strands;
	/** And how fast it really went in the last step, whatever moved it: what sets the particles straight as well (cm/s: how far it came over how long the step was, StepWas). */
	TArray<FVector3f> Ran;
	/** Per particle, from the last step: what it touches, the solid nearest it; in a corner or a slit up to two others too, two places a particle (FSomaFluidSolids::Another). And how many particles it has next to it. */
	TArray<FSomaFluidTouch> Touches;
	TArray<FSomaFluidTouch> AlsoTouches;
	/**
	 * How much each lies on something solid (0 to 1), itself or by way of the liquid under it, and where the solid's
	 * surface is under it, from where the particle is: as Shape() last found them. What lies on a solid is taken
	 * along by it (Step).
	 */
	TArray<float> Rides;
	TArray<FVector3f> RideOff;
	/** And how that place of the solid was going then. */
	TArray<FVector3f> RideGoing;
	/**
	 * And which solid that was, and which point of it (a touch's Solid and Element; none: INDEX_NONE): the
	 * particle's own touch, or that of the particle under it that holds it most. What lies on a skinned mesh goes
	 * with that very point of it (Step), while the mesh is still the one it was: RodeClouds, each mesh that was solid
	 * to the last frame's steps, by its tag and the number of its points. A particle that has just been put on a mesh
	 * (LiesOn) has INDEX_NONE - 1 - that mesh's tag, and the place of the mesh, until the next Step.
	 */
	TArray<int32> RideSolid;
	TArray<int32> RideElement;
	TArray<FIntPoint> RodeClouds;
	/** And of each of those meshes, which place of the mesh each of its points was (FCloud::From, as it was then). */
	TArray<TArray<int32>> RodeFrom;
	/** How each was taken along in the last frame (0 not lying on anything, 1 with the point of a mesh it lies on, 2 with what was found where its place would be, 3 nothing found there: left behind), and how many of each since whoever reads them last cleared them. */
	TArray<uint8> CarriedBy;
	int64 RodeBy[4] = { 0, 0, 0, 0 };
	/** And the fastest that anything was taken along since then (its speed squared, cm/s). */
	float RodeFastest = 0.f;
	/** The same for the last frame alone: how many were taken along each way, and the fastest (cm/s). */
	int32 RodeLast[4] = { 0, 0, 0, 0 };
	float RodeLastFastest = 0.f;
	/** How many were put somewhere else with what they lay on in the last frame. */
	int32 JumpedLast = 0;
	/**
	 * What the liquid did in the last frame to each part of a body that is to be told (FSomaFluidSolids::FCloud::Part; by its number, the
	 * first is nobody's). What a particle loses of its speed and its way in a step, but for what gravity gives it, something has taken
	 * from it: and that is what it pushes that with. (What one of the Pulls does to it is no part of that: a creature of liquid pushes nobody
	 * by holding itself together.) Within the liquid one takes what the other gives, so that what all of it has lost is what the solids have
	 * taken; and each particle's is put down to the solid that is nearest to it through the liquid (Leans).
	 */
	struct FPush
	{
		/** What it changes the part's momentum by, all steps of the frame together (g cm/s: a push for as long as it lasted); and its momentum in turning, about where the solver's space has its beginning (g cm2/s). About a place P it is Turns - P x Push. */
		double Push[3] = { 0.0, 0.0, 0.0 };
		double Turns[3] = { 0.0, 0.0, 0.0 };
		/** Each bit of the push times how fast the liquid went that gave it, along it (g cm2/s2). Over the push it is how fast the liquid came: no part goes off faster than that. */
		double Brings = 0.0;
	};
	TArray<FPush> PushOf;
	/** How much of the weight of what lies on a part, or is held there by a pull, is in its push (0: none, only what comes at it or is dragged along it; 1: all). */
	float CoatWeighs = 0.f;
	/** Per particle, kept from step to step: which part of a body what it leans on is of (nothing: none that is told), and how far off that is, going through the liquid from one to the next (cm; more than there is room for: it leans on nothing). */
	TArray<int32> LeansOn;
	TArray<float> LeansFar;
	TArray<uint8> Neighbours;
	/**
	 * Per particle, for drawing (Shape()): where it is drawn, the three axes the liquid round it lies along, and how
	 * far it is spread along each, as a share of how far it is spread in the midst of the liquid (about 1 there,
	 * next to nothing across a thin layer; all nothing for a particle on its own).
	 */
	TArray<FVector3f> DrawAt;
	TArray<FQuat4f> DrawTurn;
	TArray<FVector3f> DrawSpread;
	/**
	 * Per particle, for the liquid's skin (Shape()): what it counts for and where. A particle in the air, or deep in
	 * a body of liquid, counts round where it is, spread as the liquid round it lies (Shaped). One that lies on
	 * something solid, or on liquid that does, is part of a layer on the solid's surface (Layered): the skin over a
	 * layer stands as far off the solid as there is liquid on it there, evened out over a few particles' width, so
	 * that a coat, a puddle and a cap are each one smooth sheet however their particles happen to lie. A particle
	 * between the two is shared out between them.
	 */
	TArray<FSomaFluidBlob> Shaped;
	TArray<FSomaFluidLayer> Layered;
	/** How many steps a second are taken at the least, and (MostSteps) how many a frame at the most: a frame too long for those goes on for less time than it took. */
	float StepsASecond = 110.f;
	/**
	 * How much longer than that a step may be while none of the liquid goes further than GoesAtMost in it: slow liquid. (At particles
	 * of 5 mm it is 62.6 steps a second: a game at 60 frames a second took two a frame for the sake of a twenty-fifth of one, and
	 * twice the work.)
	 */
	float StepStretch = 0.2f;
	/** How exactly a step's equations are solved: until what flows out of a particle and into it is even to so much of what a step's fall would carry through the side of it that faces a solid; and until no particle's speed is out by more than so much of what gravity adds in the step. */
	float PressEnough = 0.03f, HoldEnough = 0.06f;
	/**
	 * What of that may be left in a patch of particles that is not worked on any more while the others still are (0: all are
	 * worked on until the last is done). Most of a liquid is done with after a few rounds, and only where something
	 * thick is hit or hit by something are there twenty: more than half of the work went into what was done with.
	 */
	float LetsRest = 0.25f;
	/**
	 * How little may come of the way that a round of the pressure's equations goes, for its length (what they make of it, times it, over it
	 * times itself, weighed by each particle's own share in them: at most 2), before they are taken to have no answer somewhere and the
	 * rest of the rounds go in steady steps (0: they never do; Evens). In pools up to 26 cm deep it was never under 0.003, and in one a
	 * metre deep never under this. Beside a lump that is shut in it is under it after five rounds, and goes on falling.
	 */
	float LeastDoes = 1.e-3f;
	int32 MostSteps = 4;
	/**
	 * More of them than that while the liquid is quick: so many that none of it goes further in one than
	 * so many times what a particle is wide (0: however far). What comes at a wall is only felt by it, and by what is
	 * ahead of it in the same liquid, once it is within a particle's reach: in longer strides a gob that is thrown at one
	 * is flat against it before anything has pushed back, and what drove it on, which ought to spread it, is lost. (A
	 * ball of 5 cm at 2.5 m/s spreads as wide as is measured of real ones, Roisman 2009, with strides of up to 4; with
	 * 6 it falls a tenth short of that, with 12 it does not spread at all.)
	 */
	float GoesAtMost = 4.f;
	/**
	 * While no more than so large a share of the particles would go further than that in a step, all of the liquid takes as many as slow liquid does: a few that
	 * drip, run off or are struck about beside thousands that lie still would double them. What lies on something that moves counts there by how
	 * it goes on that, not by how that goes: a coat on somebody who runs is slow liquid. If more are as quick, or a single one is so quick that it could
	 * pass through something thin in such a step (MostHops), the quickest decides for all. 0: it always does.
	 */
	float MayBeQuick = 0.f;
	/**
	 * By so large a share of a frame slow liquid may fall behind before it takes one step more in it (the second, or any other): it goes on for less time than the frame took, as it does where
	 * MostSteps are too few, and is the same liquid, a little slower. 0: it takes the step.
	 */
	float MayLag = 0.f;
	/** The steps are taken on the graphics chip (SomaFluidStep.usf, the same step), and the game waits for them (but for bChipAhead). Only from the game thread; anywhere else, and where there is no such chip, they are taken here. */
	bool bOnChip = false;
	/**
	 * With that: Step() sends the steps and does not wait for them. The chip does them before it draws the frame, and
	 * the liquid here is as it was when they were sent until TakesFromChip(), which is to be called before anything
	 * else is done with it, and before the next Step(): at the start of the next frame, when they are long done.
	 */
	bool bChipAhead = false;
	/** With bOnChip: the liquid is shaped there too, right after the steps, and Shape() has nothing left to do. */
	bool bShapesOnChip = false;
	/** And what each particle is drawn as is wanted back, for a skin that is made here. */
	bool bShapesBack = false;
	/** And the skins made there: of which liquid each is and where it goes, how wide the skin's grid is (cm), and whether films are evened out. */
	TArray<FSomaFluidGpuFrame::FSkin> ChipSkins;
	/** For a skin over every liquid: how much of each look there is in each (FSomaFluidSurface::KindLooks). */
	TArray<float> ChipLooks;
	float ChipCell = 0.45f;
	/**
	 * Where a skin is made for liquid that lies about further than its blocks can be counted: 2,048 of them along x and y, 1,023
	 * along z, each of eight cells (82 m and 41 m for 5 mm particles). The middle of what is drawn then, in the solver's own places:
	 * some way ahead of whoever looks. It plays no part as long as all of the liquid lies closer together than that.
	 */
	FVector3f ChipSeen = FVector3f::ZeroVector;
	bool bChipEvenLayers = true;
	/** Whether any of it is cold: then those skins say how cold it is at each of their corners. */
	bool bChipCold = false;
	/** What there was of each of those when it was made. */
	TArray<FSomaFluidGpuSkinSaid> ChipSkinsSaid;
	/** Whether the last frame's steps were taken there (or sent there, bChipAhead); and if they were to be and were not, why. */
	bool bWasOnChip = false;
	/** Since this was last cleared, of the steps taken there (s): handing the liquid over and taking it back, setting the work out (the drawing thread does), and standing still for it. */
	double ChipSpent[3] = { 0.0, 0.0, 0.0 };
	FString WhyNotOnChip;
	/** For looking at how true the two are to each other: every so many frames one step is taken both here and there from the same liquid, and how far apart they come out is written to the log. */
	int32 ChecksChipEvery = 0;
	/** Whether each part of a step on the chip is asked for by itself, for the engine's profiler. */
	bool bPartByPart = false;
	/**
	 * Whether it is watched when each frame's steps are sent to the chip, begun and done. Summed since this was last cleared
	 * (s), over so many frames: until the drawing thread took them up; until it had set them out; until the chip was done
	 * with what it had before (under 0: it stood still already); what it then took over them; from sending them until the
	 * game asked for them back; and from the chip being done until the game had them.
	 */
	bool bTimesChip = false;
	double ChipTimes[7] = {};
	int32 ChipTimed = 0;
	/** How long the liquid went on for in the last frame (s): less than the frame took, when that was too long for its steps. */
	float LastWent = 0.f;
	/** Since whoever reads them last cleared them: how long the liquid went on for, and how long the frames it was stepped for took (s). */
	double WentFor = 0.0;
	double AskedFor = 0.0;
	/** At most so many rounds of evening out speeds in a step (how hard the liquid is to shear: Substep). */
	int32 MostRounds = 40;
	/** How many of them the step of the last frame that took most took. */
	int32 LastRounds = 0;
	/** Seconds spent in each part of the steps since this was last cleared (see Substep), and the rounds of evening out, those of the pressure and the steps done in that time. */
	double Spent[8] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
	int32 RoundsDone = 0;
	int32 PressRounds = 0;
	/** How many times in that time the pressure's rounds had to go on in steady steps, because some of the liquid was shut in with no way out (LeastDoes). */
	int32 PressSteady = 0;
	/** At most so many rounds of working out the pressure in a step. */
	int32 MostPressRounds = 60;
	/** The most rounds the last steps on the chip took in one step, for the viscosity and for either of the pressures (below 0: none known). */
	int32 ChipRounds = INDEX_NONE, ChipPressRounds = INDEX_NONE;
	/** And how many there were asked for. */
	int32 ChipRoundsAsked = 0, ChipPressRoundsAsked = 0;
	/** The lowest and the highest pressure in it after the last step (over how dense the liquid is: cm2 a second squared; the air's is nothing). */
	void GetPressures(float& OutLowest, float& OutHighest) const;
	/** How long the step was that the pressures are from (s; 0: there was none yet). */
	float PressedFor = 0.f;
	/** How long the last step was (s; 0: there was none yet): what the strands were drawn out in. */
	float StepWas = 0.f;
	int32 StepsDone = 0;
	/** Of the last Shape(): how many particles are in layers, how wide they are spread (cm: least, mean, most), and how many were narrowed for the solid's curve. */
	int32 SaidLayers = 0;
	int32 SaidNarrowed = 0;
	float SaidReachLeast = 0.f;
	float SaidReachMean = 0.f;
	float SaidReachMost = 0.f;
	/** Also: how many of them lie within a spacing of the solid, within two, within three, and further off; and how far the place under each lies off where its neighbours say the solid's surface is (cm, root mean square) and how far its way is turned from theirs (degrees), for those next to the solid and for those further off. */
	int32 SaidDeep[4] = { 0, 0, 0, 0 };
	float SaidFootOff[2] = { 0.f, 0.f };
	/** Also: how thick the layers are (cm, mean over the particles with nothing over them), how far what each one's own neighbours make of it is off that evened out (root mean square), and how many particles have nothing of the layer over them. */
	float SaidThick = 0.f;
	float SaidThickRough = 0.f;
	int32 SaidOpen = 0;
	float SaidTurnOff[2] = { 0.f, 0.f };

	int32 Num() const { return At.Num(); }
	/** How far a particle feels others (cm). */
	float Reach() const { return Spacing / 0.6f; }
	/** How near its middle comes to what is solid (cm). */
	float Stands() const { return 0.45f * Spacing; }
	/**
	 * The solids next to a particle, as far as it feels them: none, one, or in a corner or a slit two or three (Touches,
	 * AlsoTouches); and how much each counts for, for what lies behind two of them is shared out between them.
	 */
	static constexpr int32 MostWalls = 3;
	struct FWalls
	{
		int32 Num = 0;
		const FSomaFluidTouch* Is[MostWalls] = { nullptr, nullptr, nullptr };
		float Counts[MostWalls] = { 1.f, 1.f, 1.f };
	};
	FWalls WallsOf(int32 Index) const;
	/** Looks for the others next to a particle, by the one nearest it. */
	void LooksRound(int32 Index, const FVector3f& Where, const FSomaFluidSolids& Solids);
	/** Moves a particle, but no nearer to the solids next to it than it can lie. */
	void KeepsOut(int32 Index, const FVector3f& By);
	/** The liquid in one particle (cm3). */
	float Volume() const { return Spacing * Spacing * Spacing; }
	/** The volume of all the particles there are (cm3). */
	float VolumeOfAll() const;
	/** How thick the liquid lies on the solid where a particle is (cm), as it was last drawn: a spacing for one that lies on nothing. */
	float ThickAt(int32 Index) const { return FilmThick.IsValidIndex(Index) ? FilmThick[Index] : Spacing; }
	/**
	 * For looking at what a step made of a particle: 2 if it lay bare nearly all round (an edge, one on its own),
	 * and in its upper four bits how much lay round it, in tenths of what lies round one in liquid at rest (15 at
	 * the most). (Its other bits meant things that have been taken out again, and are never set.)
	 */
	uint8 MarkOf(int32 Index) const
	{
		return uint8((Bared.IsValidIndex(Index) && Bared[Index] >= 0.9f ? 2 : 0)
			| (Crowded.IsValidIndex(Index) ? FMath::Clamp(FMath::RoundToInt32(Crowded[Index] * 10.f), 0, 15) << 4 : 0));
	}
	/** LeavesIn (s): how long it is still in a pipe for, on its way to the mouth, before it is on its own. */
	SOMALIQUID_API int32 Add(const FVector3f& Where, const FVector3f& Velocity, uint8 OfKind, float LeavesIn = 0.f);
	/**
	 * Still in the pipe it comes out of. The liquid in a pipe goes as the pipe lets it: straight on at the speed it was
	 * sent with, whatever pushes or pulls at it, and nothing outside is in its way. What is outside lies next to it as
	 * next to any liquid that goes so. It is not drawn.
	 */
	bool InPipe(int32 Index) const { return Age[Index] < 0.f; }
	/** Frozen solid (Stays). */
	bool IsSet(int32 Index) const { return Stays[Index] > 0.f; }
	/** Set for good, by the game's own word and not by cold (Sets, with MAX_flt): it stays until it is told otherwise. */
	bool IsSetForGood(int32 Index) const { return Stays[Index] == MAX_flt; }
	/** Its speed is given, for either reason: no step changes it. */
	bool IsGiven(int32 Index) const { return InPipe(Index) || IsSet(Index); }
	/** How cold a particle is as the steps have it, here and on the graphics chip: in 255ths. */
	uint8 ColdnessOf(int32 Index) const { return uint8(FMath::RoundToInt32(255.f * FMath::Clamp(Cold[Index], 0.f, 1.f))); }
	/** How hard a particle is to shear (cm2 a second): as its liquid is, and the colder the harder. */
	float ThickOf(int32 Index) const;
	/**
	 * How fast a liquid that lies on something solid goes against that at the most when the solid jerks (cm/s): water 15 m/s, oil 5.4 m/s, glue 0.3 m/s, honey 0.1 m/s.
	 * A thick liquid slips a little on what is torn away under it, and stays there: to come off it would have to let air in under itself, or be drawn out into threads.
	 */
	static float SlipsAtMost(float Viscosity) { return 1500.f / (1.f + Viscosity / 1.4f); }
	/**
	 * A particle that has just been put in lies on something solid, whose surface is so far from its middle that way (cm), and which goes as fast as the particle does. So the solid
	 * takes it along from its first step on, as it does what has lain there for a while (Rides). Tag and Place: which cloud that is (FSomaFluidSolids::FCloud::Tag), and which place of its
	 * mesh (FCloud::Where). The next Step puts the particle on that place, wherever it is by then. Without them the solid is looked for where the particle is.
	 */
	void LiesOn(int32 Index, const FVector3f& Off, int32 Tag = INDEX_NONE, int32 Place = INDEX_NONE)
	{
		Rides[Index] = 1.f;
		RideOff[Index] = Off;
		RideGoing[Index] = Going[Index];
		RideSolid[Index] = Tag != INDEX_NONE && Place != INDEX_NONE ? INDEX_NONE - 1 - Tag : INDEX_NONE;
		RideElement[Index] = Place;
	}
	/** How long the liquid will go on for when a frame this long is stepped (s): less than the frame, where that is too long for its steps. */
	float WillGo(float Dt) const;
	float WillGo(float Dt, float Often) const;
	/** How many steps such a frame is cut into. */
	int32 StepsFor(float Dt) const;
	/** How many steps a second it asks for as it is now, in a frame this long: as many as slow liquid is given, and more as it gets quicker. (bCarried: how fast what carries each goes in this very frame is known, Carried; before Step has found that, by the frame before.) */
	float HowOften(float Dt, bool bCarried = false) const;
	int32 StepsFor(float Dt, float Often) const;
	/** How many steps a second particles of this size need at the least: none longer than one takes to fall half its own width from rest. */
	float FewestSteps() const { return FMath::Clamp(FMath::Sqrt(FMath::Max(Gravity.Size(), 1.f) / FMath::Max(0.5f * Spacing, 0.01f)), 30.f, 110.f); }
	/** How far a particle can go at once in a step: a bit of its way as long as it is wide, or all that is left after so many of them (Move). (In the longest step there is, slow liquid's: a drop that flies on its own by it may be as quick as any, HowOften.) */
	float LongestHop() const { return FMath::Max(Spacing, TopSpeed * (1.f + StepStretch) / FMath::Clamp(StepsASecond, 1.f, FewestSteps()) - float(MostHops - 1) * Spacing); }
	static constexpr int32 MostHops = 24;
	/** Takes a particle away. The last particle takes its number. */
	void Remove(int32 Index);
	/**
	 * Gives some of its particles (their numbers, the lowest first) to another liquid with particles of the same size, put so much further on
	 * there, with all that is kept of a particle from one step to the next: so they go on there, and when they come back, as if they had
	 * never been away. The last particles take their numbers. Only what each touches is looked for afresh in the next step, for the
	 * solids may have other numbers by then. (bToStep off: there it takes no step, it is only shaped, by what each touched here.)
	 */
	void Gives(TConstArrayView<int32> Which, FSomaFluidSolver& To, const FVector3f& By, bool bToStep = true);
	void Empty();
	/** A frame, in as many steps as it takes (StepsFor). */
	SOMALIQUID_API void Step(float Dt, const FSomaFluidSolids& Solids);
	/** Whether steps are on the graphics chip that have not been taken back (bChipAhead). */
	bool HasOnChip() const { return ChipRun.IsValid(); }
	/** Takes back what the steps sent to the graphics chip have left, and waits for them if they are not done. False: there were none, or it did not do them, and the liquid is as it was. */
	bool TakesFromChip();
	/** From the game's thread: those steps have been sent off by now, and IsDoneOnChip may be asked. */
	bool IsSentToChip() const;
	/** On any thread: the chip has done them. TakesFromChip waits for nothing then, and may be called on that thread. */
	bool IsDoneOnChip() const;
	/** From the game's thread: waits until that is so. */
	void WaitsForChip() const;
	/** Packs what is solid as the graphics chip takes it, for the next Step() with these same solids: so that it need not be done then. (While the chip is still at the steps before.) */
	double PacksForChip(const FSomaFluidSolids& Solids);
	/** Sets a particle, as it is and where it is, for so long (s), or lets go of it (0): it stands still from here on, or from here on goes by what acts on it. */
	void Sets(int32 Index, float For);
	/**
	 * Works out how the liquid lies on what is solid, which the next step goes by (Rides, FilmThick), and from that, and from where its neighbours lie, what each particle is
	 * drawn as (Shaped, Layered, DrawAt). bToBeDrawn off: nobody is ever to see it, and only the first of the two is done: it goes on in just the same way.
	 * Solids: what the last step had. A drop on a thin limb is drawn on the point of it that is nearest; without them where its particle says that the limb is, which can be a particle's width beside it.
	 */
	SOMALIQUID_API void Shape(bool bToBeDrawn = true, const FSomaFluidSolids* Solids = nullptr);
	/** Shapes the liquid as it is and makes its skins on the graphics chip once more, without a step (for a skin that turned out larger than there was room for). */
	bool ShapesOnChipAgain();
	/**
	 * For some of a liquid that is not stepped any more (Gives, bToStep off): shapes it as it is, by what it touched when it was last stepped. On the graphics
	 * chip with its skins (ChipSkins), which are there before anything more is drawn, and it is not waited for (TakesFromChip); else here (Shaped, Layered).
	 * False: the chip did not take it. (bToBeDrawn: as with Shape(), where it is done here.)
	 */
	bool ShapesAtRest(bool bThere, bool bToBeDrawn = true);
	/** Takes over from another what is not of any particle: what its liquids are, what draws them down, and how its skins are made. */
	void AsIn(const FSomaFluidSolver& Other);
	/** Marks where each particle is now (MarkedAt). */
	void Marks() { MarkedAt = At; }
	/** Of the last frame: how many steps it took, its fastest particle (cm/s; what has come in since counts, if that goes faster), and how much more lay together than at rest where it was most (1: none). */
	int32 LastSteps = 0;
	/** How long the last frame was that it was stepped through (s). */
	float LastDt = 0.f;
	float Fastest = 0.f;
	float Densest = 0.f;
	/** The box round all of it. */
	FBox3f Bounds() const;

private:
	/** (Which of the frame's steps it is, and of how many: what lies on a solid is taken along by it a step at a time.) */
	void Substep(float Dt, const FSomaFluidSolids& Solids, int32 Which, int32 Of);
	/** Sees whether any of the liquids springs back (bKeepsStrands: Strands and Ran are kept), and whether any of it has strands that hold, or that may take hold again (bAnyStrands: a step sees to them). */
	void SeesStrands();
	/** How the way the liquid has gone in the last step has turned the strands in it and drawn them out; how many have let go, torn and knit since. */
	void StrandsGo(float Dt);
	/** And how they are drawn along what is solid, and from it, at a step's end. */
	void StrandsSlide(float Dt);
	bool bKeepsStrands = false, bAnyStrands = false;
	/**
	 * In a step, per particle: how much of its strands held before it; how stiff they are; how much of what they pull with is taken off
	 * every way alike (Free); the least they are drawn out by one way; how many times as hard as they pull the air shuts a gap beside it
	 * (Shuts); and half of how far what lies round it has turned in the last step (how far that takes a thing sideways, by how far off it lies).
	 */
	TArray<float> StrandHeld;
	TArray<float> StrandStiff;
	TArray<float> StrandFree;
	TArray<float> StrandLeast;
	TArray<float> StrandShuts;
	TArray<FVector3f> StrandTurns;
	/** In a step, per particle: how loosely the others lie round it, for how open it lies: how much of what would be there is wanting (PressSets). */
	TArray<float> StrandLoose;
	/**
	 * The liquid's pressure over a step, and what it does to the speeds. PressSets sets its equations, by how the
	 * particles lie; Presses solves them, first for what gravity has added (bWeight), then for the evened speeds.
	 */
	void PressSets(float Dt);
	void Presses(float Dt, bool bWeight);
	/** Counts the open directions of each particle (AirWays), and works out how far from the solids the liquid is taken to begin (PressWall). PressSets reads both, AirWays also of each particle's neighbours. */
	void FindAirWays();
	/** How hard the liquid is to shear, over a step, by how its particles draw apart along the lines between them; and what its surface pulls with as they do. */
	void Shears(float Dt);
	/** Moves the particles so that they lie evenly spread again where the liquid has been drawn out, and reduces the speed of those that pass their neighbours in a way that the liquid can't. */
	void Spreads(float Dt);
	/** What each particle leans on, as they lie at a step's end; and what each has lost in the step, to that part's push. */
	void Leans(const FSomaFluidSolids& Solids);
	void PushesBack(float Dt);
	/** Through how much liquid it tells (in spacings), and in how many rounds a step they ask one another. */
	static constexpr float LeansThrough = 60.f;
	static constexpr int32 LeanRounds = 4;
	/** In a step, per particle: how hard it is to shear (ThickOf). */
	TArray<float> ThickNow;
	/** In a step, per particle: its speed when it begins, with what gravity gives it, less that at its end; and the same of how it goes round where the solver's space has its beginning. And, in Leans: as the round before had it. */
	TArray<FVector3f> Lost;
	TArray<FVector3f> LostTurns;
	/** And whether one of the Pulls holds it up: what that does to it in the step, against what gravity does (0: none does, 1: as much or more). */
	TArray<float> Upheld;
	TArray<int32> LeantOn;
	TArray<float> LeantFar;
	/** The first of a frame's steps (Of so many) here and on the graphics chip, both from the liquid as it is, and how far apart they come out: to the log. The liquid is left as it was. */
	void ChecksChip(float Dt, const FSomaFluidSolids& Solids, int32 Of);
	/** Which particle is the how manieth when those near each other in space come one after the other (ByPlace): as they lie on the chip, and by which they are shared out to patches of PatchOf (Evens). */
	void SortsByPlace();
	TArray<int32> ByPlace;
	/** And the other way round: the how manieth a particle is then. */
	TArray<int32> PlaceOf;
	TArray<uint64> PlaceKeys;
	/**
	 * A set of equations solved by conjugate gradients, as it is on the chip too: Makes says of a particle what the equations
	 * make of what is left there, Goes takes it on by that. The particles go by patches of those next to each other,
	 * and a patch in which nowhere more than Rests is left to mend rests for the remaining rounds (LetsRest). How many rounds it took until
	 * nowhere more than Enough was left. Once less than Least comes of a round's way for its length (LeastDoes; 0: never), the rest of them go
	 * in steady steps, and bOutSteady says so.
	 */
	static constexpr int32 PatchOf = 128, RestsFrom = 2;
	template <typename MakesType, typename GoesType>
	int32 Evens(int32 Most, float Enough, float LetRest, float Least, bool& bOutSteady, const MakesType& Makes, const GoesType& Goes) const;
	/** Sends the steps of a frame (the first so many, Of all it has) to the graphics chip (bOnChip). False: they cannot be taken there, and nothing is changed. */
	bool SendsToChip(float Dt, int32 Steps, const FSomaFluidSolids& Solids, int32 Of);
	/** What was sent and has not been taken back yet, and how many steps that is. */
	TSharedPtr<FSomaFluidGpuRun, ESPMode::ThreadSafe> ChipRun;
	/** What PacksForChip has packed, and which solids those are (FSomaFluidSolids::Made; 0: none). When the last steps were taken back (for soma.FluidGpuTimes). */
	TSharedPtr<FSomaFluidGpuSolids, ESPMode::ThreadSafe> ChipSolids;
	uint32 ChipSolidsMade = 0;
	double ChipCameAt = 0.0;
	int32 ChipSteps = 0;
	float ChipDt = 0.f;
	/** The ways out from a particle along which PressSets looks for others, as the chip is handed them (FSomaFluidGpuFrame::Ways). */
	static void WaysForChip(FVector4f (&Out)[24]);
	/** Whether the liquid was shaped there after the last step: Shape() then leaves it. */
	bool bShapedOnChip = false;
	/** How much lies round a particle of the liquid at rest, for particles as far apart as these. */
	void Rests();
	void FindNeighbours();
	/** Sorts the particles into the buckets of the grid by where each is in Where. */
	void Bucketed(const TArray<FVector3f>& Where);
	const FSomaFluidStuff& StuffOf(int32 Index) const { return Stuffs.IsValidIndex(Kind[Index]) ? Stuffs[Kind[Index]] : Fallback; }

	static constexpr int32 MostNear = 40;
	FSomaFluidStuff Fallback;
	TArray<FVector3f> Next;
	TArray<FVector3f> Shift;
	TArray<FVector3f> Was;
	/** In a step: how what each lies on is going, by how much it lies on it. Zero for one that lies on nothing. */
	TArray<FVector3f> Carried;
	/** For how long each is taken along at that speed this frame (seconds): as long as what it lies on took to go so. */
	TArray<float> CarriedFor;
	/** And how far it is taken along so in the whole frame (cm): the solids are where they are at the frame's end from its first step on, so to them it is where it would be with what is left of that. */
	TArray<FVector3f> CarriedOn;
	TArray<FVector3f> Evened;
	/**
	 * Per particle, kept from step to step: what the evening out of speeds (how hard the liquid is to shear, and
	 * the hold of what it lies on) did to its speed in the last step. The next step's rounds are begun from it.
	 */
	TArray<FVector3f> Sheared;
	/**
	 * Per particle, kept from step to step: how thick the liquid lies on the solid there (cm), as Shape() last drew
	 * the layer it is part of (a spacing for one that is in no layer). The solid holds a thin film harder than a
	 * thick one (Substep).
	 */
	TArray<float> FilmThick;
	/** Per particle, as of the last step: how bare it lies, with a solid counted as a layer of the liquid under its surface (0 in the midst of the liquid, 1 on its own or in a thread). */
	TArray<float> Bared;
	/** And how much of that is of a level surface's kind, open to one side; the rest is open all round, as a thread is. */
	TArray<float> BaredFlat;
	/** In a step, per particle: what its neighbours' share in the evening out is measured by (over how much of the liquid lies round it). */
	TArray<float> Shearing;
	/** In a step, per particle: the change of speed the liquid's surface tension makes in it, before the speeds are evened out. */
	TArray<FVector3f> Tensed;
	/**
	 * In a step, the evening out of speeds as one set of equations: per particle and neighbour, how hard the two are to shear
	 * along the line between them, as that line, as long as the root of it, and (W) how much the neighbour's speed counts for
	 * whichever way it goes; per particle, how much its own does, what is asked of it, what is left to
	 * mend, which way it is being mended, and what that way comes to.
	 */
	TArray<FVector4f> ShearWith;
	TArray<float> ShearOwn;
	TArray<FVector3f> ShearAsked;
	TArray<FVector3f> ShearLeft;
	TArray<FVector3f> ShearWay;
	TArray<FVector3f> ShearDone;
	/** (what is left, each turned round for itself; and what the way comes to: Shears) */
	TArray<FVector3f> ShearMends;
	TArray<FVector3f> ShearWayDoes;
	/** And (Shears): per particle and neighbour, how hard the surface tension holds the two; and, six to a particle, what its own speed does to what is asked of it, turned round. */
	TArray<float> ShearAcross;
	TArray<float> ShearBlock;
	/**
	 * Per particle, kept from step to step: the liquid's pressure there over a step (the pressure over how dense the
	 * liquid is, times how long the step is: cm2 a second). Less than nothing: the liquid is drawn on there.
	 */
	TArray<float> Pressed;
	/** Per particle, kept from step to step: how hard the pressure drove it in the last step (cm/s2). */
	TArray<FVector3f> PressGoes;
	/** And the same of the first of the two times a step, when the weight of the liquid is borne (Presses). */
	TArray<float> PressedFirst;
	TArray<FVector3f> PressGoesFirst;
	/** Per particle, kept from step to step: what each of the two has been of late. It goes after the pressure by a third of what lies between them a step, and how far behind it is says where the pressure is going (PressSets). */
	TArray<float> PressedLately;
	TArray<float> PressedFirstLately;
	/** In a step, per particle: how fast the last one left it going out by its open side (cm/s; less than nothing: inward). */
	TArray<float> Rises;
	/** In a step, its equations: as for the evening out of speeds; and how open each lies to the air (0 to 1). */
	TArray<float> PressWith;
	TArray<float> PressOwn;
	TArray<float> PressLeft;
	TArray<float> PressWay;
	TArray<float> PressWayDoes;
	TArray<float> PressDone;
	TArray<float> PressOpen;
	/**
	 * In a step, per particle (FindAirWays). X: how many of the FSomaFluidWays::Num directions lead out of the liquid. Y: whether the particle lies at the liquid's surface
	 * (0 to 1), by the share of X in the directions that the solids leave free.
	 */
	TArray<FVector2f> AirWays;
	/**
	 * And (PressSets): which way more lies round each, less the more open it is; what its own pressure does to it through its
	 * open sides; what is wanting of its volume, as what is to flow in; and, six to a particle, what turns what is done to
	 * it through its sides into its change of speed.
	 */
	TArray<FVector3f> PressRound;
	TArray<FVector3f> PressAir;
	TArray<float> PressMends;
	TArray<float> PressBack;
	/** And how far from the solid it touches each is taken to lie there, as a share of how far it feels, and how fast the gap between them is drawn shut (cm/s) (Presses). */
	TArray<float> PressWall;
	TArray<float> PressShuts;
	/** In a step: where each has moved to, before what is crowded is parted. */
	TArray<FVector3f> Moved;
	/** In a step: where each particle lies before crowded particles are parted, and its speed less the mean speed of its neighbours (cm/s). Spreads computes from both how much of that speed the particle loses. */
	TArray<FVector3f> Unparted;
	TArray<FVector3f> PastNear;
	TArray<float> Lambda;
	TArray<float> Crowded;
	/** Per particle: how far it is from what is solid, going through the liquid from particle to particle, and which way that solid faces there. */
	TArray<int32> Near;
	TArray<uint8> NearNum;
	/** Per particle: below which lot (SomaFluidLot) its pairs are kept, where more lay round it than there is room for; all lots where not. */
	TArray<float> NearReach;
	/** Per particle with more round it than there is room for: which of the ways out of it (FSomaFluidWays) one of them stands in, a bit for each; 0 for the others. */
	TArray<uint32> NearWays;
	TArray<int32> BucketStart;
	TArray<int32> Sorted;
	/** The particles in the order their buckets have them: where each is and its cell (FindNeighbours). */
	TArray<FVector3f> NearAt;
	TArray<uint64> NearCell;
	TArray<int32> BucketOf;
	TArray<int32> Cursor;
	float RestCrowd = 0.f;
	float RestFor = 0.f;
	int32 FramesToCheck = 0;
	/** For Shape(): how much of each particle lies on something solid, how far over it, and which way it faces there; and the same again to work the next round out in. */
	TArray<float> LieShare;
	TArray<float> LieOver;
	TArray<FVector3f> LieFaces;
	TArray<float> LieShareNext;
	TArray<float> LieOverNext;
	TArray<FVector3f> LieFacesNext;
	/** In Shape(): how the solid under each is going. */
	TArray<FVector3f> LieGoing;
	TArray<FVector3f> LieGoingNext;
	/** In Shape(): which solid is under each, and which point of it. */
	TArray<int32> LieSolid;
	TArray<int32> LieElement;
	TArray<uint8> LieBends;
	TArray<int32> LieSolidNext;
	TArray<int32> LieElementNext;
	TArray<uint8> LieBendsNext;
	/** And how far over the solid the liquid round each reaches. */
	TArray<float> LieTop;
	TArray<float> LieTopNext;
	/** Of each that lies in a layer: how far nothing of the layer lies over it (0 to 1), how thick the layer is there as its own neighbours have it and evened out, and how far that is known. */
	TArray<float> LieOpen;
	TArray<float> LieRough;
	TArray<float> LieDeep;
	TArray<float> LieDeepNext;
	TArray<float> LieSure;
	TArray<float> LieSureNext;
};
