#include "SomaFluidSkins.h"

#include "Async/ParallelFor.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Misc/App.h"
#include "SomaFluidPointGrid.h"
#include "SomaFluidRoom.h"

static TAutoConsoleVariable<int32> CVarSomaFluidBetween(TEXT("soma.FluidBetween"), 1,
	TEXT("Which places between a skin's vertices, or a garment's, the loose liquid knows of where those lie far apart. 1: only those that speak for the surface (soma.FluidSpeaks). 0: all of them, as until 2026-12-26 (for comparing: nothing goes by where the others are but the marks that liquid leaves, and each is looked at in every tick). Read as a liquid first comes to it."));
static TAutoConsoleVariable<int32> CVarSomaFluidHangs(TEXT("soma.FluidHangs"), 1,
	TEXT("How the loose liquid knows which parts of a cloth that swings far from its bones it may come to. 1: by where each of them hung when it was last looked at. 0: all of it is reckoned with as far off its bones on every side as any of it has been, as until 2026-12-26 (for comparing)."));

/**
 * Which numbers have been had, each found by what it is or stands for. A mesh asks for tens of thousands of them one after another, and a TMap or a TSet takes
 * a tenth of a microsecond for each and gets its room bit by bit: this is one list, as long as it will be from the start, and looks where a number would be.
 */
class FSomaFluidHad
{
public:
	/** Room for so many. */
	explicit FSomaFluidHad(int32 Most) : Mask(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Most, 16))) - 1) { Slots.SetNumZeroed(int32(Mask) + 1); }
	/** The number (over 0) that is there already and is the same as this one; or this one, which is then there. */
	template <typename SameType>
	uint64 FindOrAdd(uint64 Hash, uint64 Number, const SameType& IsSame)
	{
		Hash *= 0x9E3779B97F4A7C15ull;
		for (uint32 At = uint32(Hash >> 32) & Mask;; At = (At + 1) & Mask)
		{
			uint64& Slot = Slots[int32(At)];
			if (Slot == 0)
			{
				Slot = Number;
				return Number;
			}
			if (IsSame(Slot))
			{
				return Slot;
			}
		}
	}

private:
	uint32 Mask;
	TArray<uint64> Slots;
};

void SomaFluidMakeSamples(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Apart, TArray<FSomaFluidSample>& Out)
{
	Out.Reset();
	const uint32 Num = uint32(At.Num());
	// (into how many parts each side of a triangle goes: by the longest of them, for all three)
	TArray<uint8> PartsOf;
	PartsOf.SetNumUninitialized(Triangles.Num() / 3);
	int32 Large = 0;
	for (int32 t = 0; t < PartsOf.Num(); ++t)
	{
		const uint32 A = Triangles[3 * t], B = Triangles[3 * t + 1], C = Triangles[3 * t + 2];
		PartsOf[t] = 0;
		if (A < Num && B < Num && C < Num)
		{
			const float Longest = FMath::Sqrt(FMath::Max3(FVector3f::DistSquared(At[A], At[B]), FVector3f::DistSquared(At[B], At[C]), FVector3f::DistSquared(At[C], At[A])));
			PartsOf[t] = uint8(FMath::Min(FMath::CeilToInt32(Longest / Apart), 8));
			Large += PartsOf[t] > 1 ? 1 : 0;
		}
	}
	// (the places along an edge are both its triangles': they are put there once. Where a mesh has two vertices in one place,
	// along a seam of its texture, either is taken for the first.)
	FSomaFluidHad First(FMath::Min(3 * Large, At.Num())), Edges(3 * Large);
	TArray<uint32> SameAs;
	SameAs.SetNumZeroed(At.Num());
	const auto Same = [&First, &SameAs, &At](uint32 v)
	{
		if (SameAs[v] == 0)
		{
			const FUintVector& Bits = reinterpret_cast<const FUintVector&>(At[v]);
			SameAs[v] = uint32(First.FindOrAdd(Bits.X * 73856093ull ^ Bits.Y * 19349663ull ^ Bits.Z * 83492791ull, uint64(v) + 1, [&At, v](uint64 Other) { return At[int32(Other - 1)] == At[v]; }));
		}
		return uint64(SameAs[v]);
	};
	for (int32 t = 0; t < PartsOf.Num(); ++t)
	{
		const int32 Parts = PartsOf[t];
		if (Parts < 2)
		{
			continue;
		}
		const uint32 A = Triangles[3 * t], B = Triangles[3 * t + 1], C = Triangles[3 * t + 2];
		// (of its three sides, whether another triangle has put the places along that there, in as many parts)
		const auto Had = [&Edges, &Same, Parts](uint32 v, uint32 w)
		{
			const uint64 From = Same(v), To = Same(w), Edge = (FMath::Min(From, To) << 36) | (FMath::Max(From, To) << 4) | uint64(Parts - 1);
			bool bHad = false;
			Edges.FindOrAdd(Edge ^ (Edge >> 32), Edge, [Edge, &bHad](uint64 Other) { return bHad = Other == Edge; });
			return bHad;
		};
		const bool bHadBC = Had(B, C), bHadAC = Had(A, C), bHadAB = Had(A, B);
		for (int32 i = 0; i <= Parts; ++i)
		{
			for (int32 j = 0; i + j <= Parts; ++j)
			{
				const int32 k = Parts - i - j;
				if (i == Parts || j == Parts || k == Parts || (i == 0 && bHadBC) || (j == 0 && bHadAC) || (k == 0 && bHadAB))
				{
					continue;
				}
				FSomaFluidSample New;
				New.A = int32(A);
				New.B = int32(B);
				New.C = int32(C);
				New.ShareA = float(i) / float(Parts);
				New.ShareB = float(j) / float(Parts);
				New.ShareC = float(k) / float(Parts);
				Out.Add(New);
			}
		}
	}
}

void SomaFluidSpeakers(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, TConstArrayView<FSomaFluidSample> Samples, float Apart, TArray<uint8>& Out)
{
	Out.Reset();
	const int32 NumVerts = At.Num(), Num = NumVerts + Samples.Num();
	if (Num == 0 || Apart <= 0.f)
	{
		return;
	}
	// (a vertex that no triangle has faces no way, and so speaks for itself)
	TArray<FVector3f> Places(At), Faces;
	Faces.SetNumZeroed(Num);
	for (int32 t = 0; t + 2 < Triangles.Num(); t += 3)
	{
		const uint32 A = Triangles[t], B = Triangles[t + 1], C = Triangles[t + 2];
		if (A < uint32(NumVerts) && B < uint32(NumVerts) && C < uint32(NumVerts))
		{
			const FVector3f Across = (At[B] - At[A]) ^ (At[C] - At[A]);
			Faces[A] += Across;
			Faces[B] += Across;
			Faces[C] += Across;
		}
	}
	for (int32 v = 0; v < NumVerts; ++v)
	{
		Faces[v] = Faces[v].GetSafeNormal(1.e-12f);
	}
	Places.Reserve(Num);
	for (int32 s = 0; s < Samples.Num(); ++s)
	{
		const FSomaFluidSample& Is = Samples[s];
		Places.Add(At[Is.A] * Is.ShareA + At[Is.B] * Is.ShareB + At[Is.C] * Is.ShareC);
		Faces[NumVerts + s] = (Faces[Is.A] * Is.ShareA + Faces[Is.B] * Is.ShareB + Faces[Is.C] * Is.ShareC).GetSafeNormal(1.e-12f);
	}
	TArray<int32> All;
	All.SetNumUninitialized(Num);
	for (int32 p = 0; p < Num; ++p)
	{
		All[p] = p;
	}
	FSomaFluidPointGrid Grid;
	Grid.Build(Apart, All, Places);
	constexpr uint8 Unsaid = 2;
	Out.Init(Unsaid, Num);
	int32 Speaking = 0;
	const float ApartSquared = Apart * Apart;
	for (int32 p = 0; p < Num; ++p)
	{
		if (Out[p] != Unsaid)
		{
			continue;
		}
		Out[p] = 1;
		++Speaking;
		Grid.ForEachNear(Places[p], Apart, [&Out, &Faces, At = Places[p], Faced = Faces[p], ApartSquared](const FSomaFluidPointGrid::FPoint& Other)
		{
			if (Out[Other.Index] == Unsaid && FVector3f::DistSquared(Other.At, At) < ApartSquared && (Faces[Other.Index] | Faced) > 0.5f)
			{
				Out[Other.Index] = 0;
			}
		});
	}
	if (Speaking == Num)
	{
		Out.Reset();
	}
}

void FSomaFluidDrawnShape::Reads(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidDrawnShape);
	const uint32 Num = uint32(At.Num());
	SomaFluidMakeSamples(At, Triangles, 1.25f * Covers, Samples);
	Between = Samples.Num();
	TArray<uint8> Those;
	SomaFluidSpeakers(At, Triangles, Samples, Speaks * Covers, Those);
	AllSpeak(At.Num());
	if (Those.Num() > 0)
	{
		Speaking.RemoveAll([&Those](int32 v) { return !Those[v]; });
		uint32 Nth = Num;
		Samples.RemoveAll([&Those, &Nth](const FSomaFluidSample&) { return !Those[Nth++]; });
	}
	Sides.Reset();
	float LongestSquared = 0.f;
	const int32 NumTriangles = Triangles.Num() / 3, Every = FMath::Max(NumTriangles / 1024, 1);
	for (int32 t = 0; t < NumTriangles; ++t)
	{
		const uint32 Of[3] = { Triangles[3 * t], Triangles[3 * t + 1], Triangles[3 * t + 2] };
		if (Of[0] >= Num || Of[1] >= Num || Of[2] >= Num)
		{
			continue;
		}
		FSide Side = { 0, 0, -1.f };
		for (int32 k = 0; k < 3; ++k)
		{
			const uint32 A = Of[k], B = Of[(k + 1) % 3];
			if (const float Squared = FVector3f::DistSquared(At[A], At[B]); Squared > Side.LongSquared)
			{
				Side = { int32(A), int32(B), Squared };
			}
		}
		LongestSquared = FMath::Max(LongestSquared, Side.LongSquared);
		if (t % Every == 0)
		{
			Sides.Add(Side);
		}
	}
	Longest = FMath::Sqrt(LongestSquared);
}

void FSomaFluidDrawnShape::AllSpeak(int32 Corners)
{
	Speaking.SetNumUninitialized(Corners);
	for (int32 v = 0; v < Corners; ++v)
	{
		Speaking[v] = v;
	}
}

void FSomaFluidDrawnShape::HasChanged(TConstArrayView<FVector3f> At, float Covers, bool& bApart, bool& bTogether) const
{
	// (half as long again, or two thirds as long; and what is much shorter than a point reaches makes no difference)
	const float Little = FMath::Square(0.05f * Covers);
	int32 Apart = 0, Together = 0;
	for (const FSide& Side : Sides)
	{
		const float Squared = FVector3f::DistSquared(At[Side.A], At[Side.B]);
		Apart += Squared > 2.25f * Side.LongSquared + Little ? 1 : 0;
		Together += 2.25f * Squared + Little < Side.LongSquared ? 1 : 0;
	}
	bApart = 50 * Apart > Sides.Num();
	bTogether = 5 * Together > Sides.Num();
}

void FSomaFluidDrawnReader::Begins(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks, uint32 Tick, bool bAside)
{
	ReadIn = Tick;
	bHasChanged = false;
	Coming = MakeShared<FComing, ESPMode::ThreadSafe>();
	if (!bAside)
	{
		Coming->Shape.Reads(At, Triangles, Covers, Speaks);
		TakenIn = Tick;
		return;
	}
	Coming->At = At;
	Coming->Triangles = Triangles;
	Coming->Task = UE::Tasks::Launch(TEXT("SomaFluidDrawnShape"), [Its = Coming, Covers, Speaks]() { Its->Shape.Reads(Its->At, Its->Triangles, Covers, Speaks); });
	TakenIn = Tick + Takes;
}

void FSomaFluidDrawnReader::Comes(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks, uint32 Tick)
{
	if (IsKnown() || At.Num() < Large)
	{
		return;
	}
	Begins(At, Triangles, Covers, Speaks, Tick, true);
	// (and is taken up as soon as it is asked for)
	TakenIn = 0;
	Corners = At.Num();
	Indices = Triangles.Num();
	SpeaksWas = Speaks;
	Is.AllSpeak(Corners);
}

bool FSomaFluidDrawnReader::Keeps(TConstArrayView<FVector3f> At, const TArray<uint32>& Triangles, float Covers, float Speaks, uint32 Tick, bool& bRead)
{
	const bool bLarge = At.Num() >= Large, bOther = At.Num() != Corners || Triangles.Num() != Indices || Speaks != SpeaksWas;
	bRead = false;
	if (bOther)
	{
		// Nothing is known of it: until something is, its corners alone are solid. (One that is another in every frame would never be known that way: that is read at once.)
		Is = FSomaFluidDrawnShape();
		Is.AllSpeak(At.Num());
		Begins(At, Triangles, Covers, Speaks, Tick, bLarge && (Corners == 0 || Tick - OtherIn > uint32(3 * Again)));
		Corners = At.Num();
		Indices = Triangles.Num();
		SpeaksWas = Speaks;
		OtherIn = Tick;
	}
	if (Coming.IsValid() && Tick >= TakenIn)
	{
		Coming->Task.Wait();
		Is = MoveTemp(Coming->Shape);
		Coming.Reset();
		bRead = ++Reads == 1;
	}
	bool bApart = false, bTogether = false;
	Is.HasChanged(At, Covers, bApart, bTogether);
	if (bApart)
	{
		// (what has drawn apart has gaps between those that spoke for it: all do, until it has been read again)
		Is.AllSpeak(Corners);
		Is.Sides.Reset();
	}
	bHasChanged |= bApart || bTogether;
	if (bHasChanged && !Coming.IsValid() && Tick - ReadIn >= uint32(Again))
	{
		Begins(At, Triangles, Covers, Speaks, Tick, bLarge);
	}
	return bOther;
}

/**
 * Reads where the places of a skin are in one of its poses: its vertices, and after them the places between those. A vertex is worked out here and now
 * (Vertex); a place is read off those that have been laid out in the pose, which those of the runs that are looked at have to be (FSomaFluidSkin::Lays).
 */
class FSomaFluidPlaces
{
public:
	/** Num: how many vertices it has, for one that hasn't been learnt yet. */
	FSomaFluidPlaces(const FSomaFluidSkin& InSkin, const FSomaFluidPose* InPose, const FSomaFluidSkinRest& InMade, int32 Num = 0)
		: Skin(InSkin), Pose(InPose), Made(InMade)
	{
		const int32 NumVerts = Skin.NumVerts > 0 ? Skin.NumVerts : Num;
		const FSomaFluidSkinFrame* Frame = Pose && !Skin.bOwn && Pose->Skin.IsValid() ? &Pose->Skin : nullptr;
		if (Frame && Frame->Positions.Num() == NumVerts)
		{
			At = Frame->Positions.GetData();
			Tangents = Frame->Tangents.GetData();
		}
		const int32 Shares = NumVerts * Made.NumInfluences;
		bMoved = Pose && Pose->Moves.Num() > 0 && Shares > 0 && Made.At.Num() == NumVerts && Made.Movers.Num() >= Shares && Made.Weights.Num() >= Shares;
		if (At && Pose->Takes.Num() > 0)
		{
			bTaken = bMoved && Pose->Takes.Num() == Pose->Moves.Num();
			At = bTaken ? At : nullptr;
		}
	}
	/** Whether that can be told: its vertices were asked for in that pose, or it is posed here. */
	bool IsKnown() const { return At || (Skin.bOwn && bMoved); }
	/** Whether about where they are can be: where what moves them alone would have them. */
	bool IsMoved() const { return bMoved; }

	/** A vertex as what moves it has it, in the space the mesh has them in. */
	FORCEINLINE FVector3f MovedLocal(int32 v) const
	{
		FVector3f P = FVector3f::ZeroVector;
		for (int32 q = v * Made.NumInfluences; q < (v + 1) * Made.NumInfluences; ++q)
		{
			const float W = Made.Weights[q];
			const int32 Mover = Made.Movers[q];
			if (W > 0.f && Mover < Pose->Moves.Num())
			{
				P += FVector3f(Pose->Moves[Mover].TransformPosition(Made.At[v])) * W;
			}
		}
		return P;
	}
	/** A vertex in the solver's space; and which way the surface faces there. */
	FORCEINLINE FVector3f Vertex(int32 v) const
	{
		FVector3f Unused;
		return FVector3f(Pose->Space.TransformPosition(bTaken ? Taken(v, Unused) : At ? At[v] : MovedLocal(v)));
	}
	FORCEINLINE void Vertex(int32 v, FVector3f& OutAt, FVector3f& OutFaces) const
	{
		FVector3f Own = FVector3f::ZeroVector;
		if (bTaken)
		{
			OutAt = FVector3f(Pose->Space.TransformPosition(Taken(v, Own)));
		}
		else
		{
			OutAt = Vertex(v);
			Own = Tangents ? Faced(v) : MovedFaces(v);
		}
		OutFaces = FVector3f(Pose->Space.TransformVector(Own)).GetSafeNormal(1.e-8f, FVector3f::UpVector);
	}
	/** A place in the solver's space, by the vertices that are laid out there. */
	FORCEINLINE FVector3f Place(int32 Nth) const
	{
		return Lies(Nth, [Laid = Pose->At.GetData()](int32 v) { return Laid[v]; });
	}
	/** Which way its surface faces there. */
	FORCEINLINE FVector3f Faces(int32 Nth) const
	{
		const FVector3f* const Laid = Pose->Faces.GetData();
		if (Nth < Skin.NumVerts)
		{
			return Laid[Nth];
		}
		const FSomaFluidSample& Is = Skin.Samples[Nth - Skin.NumVerts];
		return (Laid[Is.A] * Is.ShareA + Laid[Is.B] * Is.ShareB + Laid[Is.C] * Is.ShareC).GetSafeNormal(1.e-8f, Laid[Is.A]);
	}
	/** A place as what moves it alone would have it. */
	FVector3f Moved(int32 Nth) const
	{
		return Lies(Nth, [this](int32 v) { return FVector3f(Pose->Space.TransformPosition(MovedLocal(v))); });
	}

private:
	const FSomaFluidSkin& Skin;
	const FSomaFluidPose* Pose;
	const FSomaFluidSkinRest Made;
	const FVector3f* At = nullptr;
	const FSomaFluidSkinFrame::FPacked* Tangents = nullptr;
	bool bMoved = false;
	/** (its vertices are of an earlier frame) */
	bool bTaken = false;

	/** Which way the surface faces at a vertex, as its frame has it; and as what moves it has it, where it is posed here. */
	FORCEINLINE FVector3f Faced(int32 v) const
	{
		const FSomaFluidSkinFrame::FPacked& Packed = Tangents[2 * v + 1];
		return FVector3f(float(Packed.X), float(Packed.Y), float(Packed.Z)) * (1.f / 32767.f);
	}
	FVector3f MovedFaces(int32 v) const
	{
		FVector3f Own = FVector3f::ZeroVector;
		for (int32 q = 0; q < 4; ++q)
		{
			const float W = Skin.Weights[4 * v + q];
			const int32 Bone = Skin.Bones[4 * v + q];
			if (W > 0.f && Bone < Pose->Moves.Num())
			{
				Own += FVector3f(Pose->Moves[Bone].TransformVector(Skin.RefFaces[v])) * W;
			}
		}
		return Own.GetSafeNormal(1.e-8f, FVector3f::UpVector);
	}

	/**
	 * A vertex of an earlier frame, taken along to this pose, and which way the surface faces there: what had been done to it besides what its movers do
	 * (flesh that had swung, a garment held off the skin) is added to where they have it now, turned as they have turned since, by their shares. (To undo
	 * what they all did to it together, and to do that anew, comes to the same, but not where a joint is bent or twisted so far that they all but cancel
	 * each other out.)
	 */
	FORCEINLINE FVector3f Taken(int32 v, FVector3f& OutFaces) const
	{
		const FVector3f& Rest = Made.At[v];
		const VectorRegister4Float RestX = VectorSetFloat1(Rest.X), RestY = VectorSetFloat1(Rest.Y), RestZ = VectorSetFloat1(Rest.Z);
		const auto By = [](const FMatrix44f& M, const VectorRegister4Float& X, const VectorRegister4Float& Y, const VectorRegister4Float& Z)
		{
			return VectorMultiplyAdd(X, VectorLoadAligned(M.M[0]), VectorMultiplyAdd(Y, VectorLoadAligned(M.M[1]), VectorMultiplyAdd(Z, VectorLoadAligned(M.M[2]), VectorLoadAligned(M.M[3]))));
		};
		VectorRegister4Float Was = VectorZeroFloat(), Is = Was, TurnX = Was, TurnY = Was, TurnZ = Was;
		bool bAny = false;
		for (int32 q = v * Made.NumInfluences; q < (v + 1) * Made.NumInfluences; ++q)
		{
			const float W = Made.Weights[q];
			const int32 Mover = Made.Movers[q];
			if (W > 0.f && Mover < Pose->Takes.Num())
			{
				const FSomaFluidPose::FTakes& Its = Pose->Takes[Mover];
				const VectorRegister4Float Share = VectorSetFloat1(W);
				Was = VectorMultiplyAdd(By(Its.Was, RestX, RestY, RestZ), Share, Was);
				Is = VectorMultiplyAdd(By(Its.Is, RestX, RestY, RestZ), Share, Is);
				TurnX = VectorMultiplyAdd(VectorLoadAligned(Its.Turned.M[0]), Share, TurnX);
				TurnY = VectorMultiplyAdd(VectorLoadAligned(Its.Turned.M[1]), Share, TurnY);
				TurnZ = VectorMultiplyAdd(VectorLoadAligned(Its.Turned.M[2]), Share, TurnZ);
				bAny = true;
			}
		}
		if (!bAny)
		{
			OutFaces = Faced(v);
			return At[v];
		}
		const auto Turned = [&TurnX, &TurnY, &TurnZ](const FVector3f& Way)
		{
			return VectorMultiplyAdd(VectorSetFloat1(Way.X), TurnX, VectorMultiplyAdd(VectorSetFloat1(Way.Y), TurnY, VectorMultiply(VectorSetFloat1(Way.Z), TurnZ)));
		};
		FVector3f There, Lay;
		VectorStoreFloat3(Was, &Lay);
		VectorStoreFloat3(VectorAdd(Is, Turned(At[v] - Lay)), &There);
		VectorStoreFloat3(Turned(Faced(v)), &OutFaces);
		return There;
	}

	template <typename OfType>
	FORCEINLINE FVector3f Lies(int32 Nth, const OfType& Of) const
	{
		if (Nth < Skin.NumVerts)
		{
			return Of(Nth);
		}
		const FSomaFluidSample& Is = Skin.Samples[Nth - Skin.NumVerts];
		return Of(Is.A) * Is.ShareA + Of(Is.B) * Is.ShareB + Of(Is.C) * Is.ShareC;
	}
};

void FSomaFluidSkin::Of(USkinnedMeshComponent& From)
{
	Mesh = &From;
	Drew = From.GetSkinnedAsset();
}

bool FSomaFluidSkin::HasChanged() const
{
	const USkinnedMeshComponent* Its = Mesh.Get();
	return Its && Drew != TObjectKey<USkinnedAsset>(Its->GetSkinnedAsset());
}

TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> FSomaFluidSkin::Source() const
{
	return !bOwn && Owner.IsValid() ? Owner->Source() : nullptr;
}

const USkinnedMeshComponent* FSomaFluidSkinOwner::LeadOf(const USkinnedMeshComponent& Mesh) const
{
	return Mesh.LeaderPoseComponent.Get();
}

FSomaFluidSkinRest FSomaFluidSkin::Made() const
{
	FSomaFluidSkinRest Out;
	if (bOwn)
	{
		Out.At = RefAt;
		Out.NumInfluences = 4;
		Out.Movers = Bones;
		Out.Weights = Weights;
	}
	else if (const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source(); !Works.IsValid() || !Works->GetRest(Out))
	{
		Out = FSomaFluidSkinRest();
	}
	return Out;
}

FSomaFluidPose* FSomaFluidSkin::PoseIn(uint32 Tick)
{
	for (FSomaFluidPose& Each : Poses)
	{
		if (Tick != 0 && Each.Tick == Tick)
		{
			return &Each;
		}
	}
	return nullptr;
}

/** What took the liquid that lay on a skin two ticks ago to where it is known to be: nothing, or what the skin was carried by in the tick between. */
static const FMatrix44f* SomaFluidThenBy(const FSomaFluidPose* Before)
{
	return Before && Before->bJumped ? &Before->Jump : nullptr;
}

/** Where its bones have its runs, in a pose. */
static void SomaFluidRooms(const FSomaSkinRuns& Runs, FSomaFluidPose& Is)
{
	Runs.Where(Is.Moves, Is.Space, Is.Rooms);
	Is.Round = FBox3f(ForceInit);
	for (const FBox3f& Each : Is.Rooms)
	{
		Is.Round += Each;
	}
}

FSomaFluidPose& FSomaFluidSkin::Notes(uint32 Tick, const FVector& Origin)
{
	Latest = (Latest + 1) % UE_ARRAY_COUNT(Poses);
	FSomaFluidPose& Is = Now();
	Is.Tick = Tick;
	Is.Frame = GFrameCounter;
	Is.bCarried = Is.bJumped = false;
	Is.Skin.Reset();
	Is.Takes.Reset();
	Is.Laid.Reset();
	if (!bOwn && NumVerts > 0 && Source() != LearntFrom.Pin())
	{
		// (the body has been set up again, or this has been put on anew: nothing says that its vertices are the same ones)
		NumVerts = 0;
		Samples.Reset();
		Runs = FSomaSkinRuns();
		Near.Reset();
	}
	if (bOwn)
	{
		PosesBones(Is.Moves);
	}
	Stands(Origin, Is);
	SomaFluidRooms(Runs, Is);
	Is.Strays = Strays;
	Is.bHangs = false;
	const bool bLoose = Strays > Loose && Is.Rooms.Num() == Runs.Num() && CVarSomaFluidHangs.GetValueOnAnyThread() != 0;
	ByBones.Reset();
	if (bLoose)
	{
		ByBones = Is.Rooms;
	}
	if (const uint32 Ago = Tick - HungIn; bLoose && HungBy.Num() == Runs.Num() && Ago >= 1 && Ago <= HangsFor)
	{
		Is.bHangs = true;
		Is.Strays = FMath::Min(StraysHung, Strays);
		Is.Round = FBox3f(ForceInit);
		for (int32 Run = 0; Run < Runs.Num(); ++Run)
		{
			if (FBox3f& Box = Is.Rooms[Run]; Box.IsValid && HungBy[Run].IsValid)
			{
				// (it goes on swinging as it did, and somewhat otherwise)
				const float More = FMath::Min((2.f + 1.5f * HungOn[Run]) * float(Ago), Strays);
				Box = FBox3f(Box.Min + HungBy[Run].Min - FVector3f(More), Box.Max + HungBy[Run].Max + FVector3f(More));
			}
			Is.Round += Is.Rooms[Run];
		}
	}
	return Is;
}

void FSomaFluidSkin::Hangs(float Strayed)
{
	FSomaFluidPose& Is = Now();
	if (Is.bHangs)
	{
		StraysHung = FMath::Max3(0.98f * StraysHung, FMath::Min(1.5f * Strayed + 2.f, Strays), 2.f);
	}
	const FSomaFluidPlaces Its(*this, &Is, Made());
	if (ByBones.Num() != Runs.Num() || CornersFrom.Num() != Runs.Num() + 1 || !Its.IsKnown())
	{
		return;
	}
	const bool bFollows = HungBy.Num() == Runs.Num() && Is.Tick - HungIn <= HangsFor;
	if (bFollows && Is.bHangs && 8 * Near.Num() >= 7 * Runs.Num() && Is.Tick - HungIn < 4)
	{
		// (liquid is nearly all over it: there is little to be left out, and so it is seldom looked at anew)
		return;
	}
	const float OverAgo = bFollows ? 1.f / float(FMath::Max(Is.Tick - HungIn, 1u)) : 0.f;
	HungBy.SetNum(Runs.Num());
	HungOn.SetNum(Runs.Num());
	const bool bLaid = Is.Laid.Num() == NumVerts;
	ParallelFor(TEXT("SomaFluidHangs"), Runs.Num(), 32, [&](int32 Run)
	{
		FBox3f Box(ForceInit);
		// (one in three of the vertices that it goes by: what is further out by a little is in Strays)
		for (int32 n = CornersFrom[Run]; n < CornersFrom[Run + 1]; n += 3)
		{
			const int32 v = Corners[n];
			Box += bLaid && Is.Laid[v] == FSomaFluidPose::IsLaid ? Is.At[v] : Its.Vertex(v);
		}
		const FBox3f& Bones = ByBones[Run];
		if (!Box.IsValid || !Bones.IsValid)
		{
			HungBy[Run] = FBox3f(ForceInit);
			HungOn[Run] = 0.f;
			return;
		}
		// (from the one to the other: no box itself, for its least may be over its most)
		FBox3f By;
		By.Min = Box.Min - Bones.Min;
		By.Max = Box.Max - Bones.Max;
		By.IsValid = 1;
		HungOn[Run] = bFollows && HungBy[Run].IsValid ? OverAgo * FMath::Max((By.Min - HungBy[Run].Min).GetAbsMax(), (By.Max - HungBy[Run].Max).GetAbsMax()) : 0.5f * Loose;
		HungBy[Run] = By;
		// (and that is where it was in this pose, for the ticks to come)
		Is.Rooms[Run] = Box;
	});
	Is.Round = FBox3f(ForceInit);
	for (const FBox3f& Each : Is.Rooms)
	{
		Is.Round += Each;
	}
	Is.bHangs = true;
	Is.Strays = FMath::Min(StraysHung, Strays);
	HungIn = Is.Tick;
}

void FSomaFluidSkin::Stands(const FVector& Origin, FSomaFluidPose& Is) const
{
	FTransform Space = SpaceOf->GetComponentTransform();
	Space.AddToTranslation(-Origin);
	Is.Space = FMatrix44f(Space.ToMatrixWithScale());
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source();
	if (!bOwn && (!Works.IsValid() || !Works->GetMoves(*Mesh, Is.Moves)))
	{
		Is.Moves.Reset();
	}
}

FBox3f FSomaFluidSkin::Within(const FSomaFluidPose* Before, const FSomaFluidPose* Then) const
{
	if (Now().Rooms.Num() == 0 || !Now().Round.IsValid)
	{
		return FBox3f(ForceInit);
	}
	// (and somewhat more than it is reckoned to stray)
	FBox3f Box = Now().Round.ExpandBy(Now().Strays + 3.f);
	if (Before && Before->Round.IsValid)
	{
		Box += Before->Round.ExpandBy(Before->Strays + 3.f);
	}
	if (Then && Then->Round.IsValid)
	{
		const FMatrix44f* const By = SomaFluidThenBy(Before);
		Box += (By ? Then->Round.TransformBy(*By) : Then->Round).ExpandBy(Then->Strays + 3.f);
	}
	return Box;
}

void FSomaFluidSkin::PosesBones(TArray<FMatrix44f>& Out)
{
	// Where each of its bones is: its own, or (a mesh that follows another's pose) the bone of the same name of
	// the mesh it follows, and a bone that mesh has not as its parent has it, by how it lies at rest.
	// (A head that has been set to pose itself, so that it can shut its eyes, goes by the body's mesh here as
	// it did while it followed that mesh's pose: its surface is in the same place the frame before and the
	// frame after it is set to, and it is not a frame behind the body from then on. Liquid lying on a head
	// that jumped would be thrown off it.)
	const USkinnedMeshComponent* Its = Mesh.Get();
	const USkinnedAsset* Asset = Its->GetSkinnedAsset();
	const FReferenceSkeleton& Rest = Asset->GetRefSkeleton();
	const USkinnedMeshComponent* Leads = Owner.IsValid() ? Owner->LeadOf(*Its) : Its->LeaderPoseComponent.Get();
	const bool bFollows = Leads && Its->LeaderPoseComponent.Get() == Leads;
	if (Leads && !bFollows && (LedBy.Get() != Leads || LedMap.Num() != Rest.GetNum()))
	{
		LedBy = Leads;
		LedMap.SetNumUninitialized(Rest.GetNum());
		for (int32 b = 0; b < Rest.GetNum(); ++b)
		{
			LedMap[b] = Leads->GetBoneIndex(Rest.GetBoneName(b));
		}
	}
	const TArray<FTransform>& Theirs = Leads ? Leads->GetComponentSpaceTransforms() : Its->GetComponentSpaceTransforms();
	const TArray<int32>& Follows = bFollows ? Its->GetLeaderBoneMap() : LedMap;
	const TArray<FMatrix44f>& Inverse = Asset->GetRefBasesInvMatrix();
	const int32 Num = FMath::Min(Rest.GetNum(), Inverse.Num());
	Posed.SetNum(Num, EAllowShrinking::No);
	Out.SetNumUninitialized(Num, EAllowShrinking::No);
	for (int32 b = 0; b < Num; ++b)
	{
		const int32 From = !Leads ? b : Follows.IsValidIndex(b) ? Follows[b] : INDEX_NONE;
		if (Theirs.IsValidIndex(From))
		{
			Posed[b] = Theirs[From];
		}
		else
		{
			const int32 Above = Rest.GetParentIndex(b);
			Posed[b] = Posed.IsValidIndex(Above) && Above < b ? Rest.GetRefBonePose()[b] * Posed[Above] : Rest.GetRefBonePose()[b];
		}
		Out[b] = Inverse[b] * FMatrix44f(Posed[b].ToMatrixWithScale());
	}
}

/** The box that a run of it is reckoned to be in, in one of its poses (not valid: that is not known). By: it was taken from there by this since. */
static FBox3f SomaFluidRunBox(const FSomaFluidSkin& Skin, const FSomaFluidPose* Pose, int32 Run, const FMatrix44f* By = nullptr)
{
	if (!Pose || Pose->Rooms.Num() != Skin.Runs.Num() || !Pose->Rooms[Run].IsValid)
	{
		return FBox3f(ForceInit);
	}
	const FBox3f Box = Pose->Rooms[Run].ExpandBy(Pose->Strays);
	return By ? Box.TransformBy(*By) : Box;
}

void FSomaFluidSkin::Picks(const FSomaFluidRoom& Room, const FSomaFluidPose* Before, const FSomaFluidPose* Then)
{
	if (Now().Rooms.Num() != Runs.Num())
	{
		PicksAll();
		return;
	}
	Near.Reset();
	for (int32 Run = 0; Run < Runs.Num(); ++Run)
	{
		// (all three in one box first: most are nowhere near)
		const FBox3f Is = SomaFluidRunBox(*this, &Now(), Run), Was = SomaFluidRunBox(*this, Before, Run), WasThen = SomaFluidRunBox(*this, Then, Run, SomaFluidThenBy(Before));
		if (Room.Meets(Is + Was + WasThen) && (Room.Meets(Is) || Room.Meets(Was) || Room.Meets(WasThen)))
		{
			Near.Add(Run);
		}
	}
}

void FSomaFluidSkin::PicksAll()
{
	Near.SetNumUninitialized(Runs.Num(), EAllowShrinking::No);
	for (int32 Run = 0; Run < Near.Num(); ++Run)
	{
		Near[Run] = Run;
	}
}

void FSomaFluidSkin::Begins() const
{
	if (const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source())
	{
		Works->Begins(*Mesh);
	}
}

bool FSomaFluidSkin::Asks(bool bWaits)
{
	if (bOwn)
	{
		return RefAt.Num() > 0 && Now().Moves.Num() > 0;
	}
	if (!bWaits && TakesLast(Now()))
	{
		return true;
	}
	// (a body works its skin out once a frame, for whoever asks first: asked here, that work is done here and not later in the frame)
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source();
	FSomaFluidSkinFrame Frame;
	const int32 Num = Works.IsValid() && Works->Build(*Mesh, Frame) ? Frame.Positions.Num() : 0;
	if (Num == 0 || Frame.Tangents.Num() < 2 * Num)
	{
		return false;
	}
	Now().Skin = Frame;
	return true;
}

/** How a mover has turned (and stretched, if it does) what it moves between two poses, by what it did to it in each. */
static FMatrix44f SomaFluidTurn(const FMatrix44f& Was, const FMatrix44f& Is)
{
	const auto Row = [](const FMatrix44f& Of, int32 r) { return FVector3f(Of.M[r][0], Of.M[r][1], Of.M[r][2]); };
	const FVector3f X = Row(Was, 0), Y = Row(Was, 1), Z = Row(Was, 2), AcrossX = Y ^ Z;
	const float Size = X | AcrossX;
	FMatrix44f Turn = FMatrix44f::Identity;
	if (FMath::Abs(Size) > 1.e-6f)
	{
		const FVector3f UndoX = AcrossX / Size, UndoY = (Z ^ X) / Size, UndoZ = (X ^ Y) / Size;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const FVector3f To = Row(Is, 0) * UndoX[Axis] + Row(Is, 1) * UndoY[Axis] + Row(Is, 2) * UndoZ[Axis];
			Turn.M[Axis][0] = To.X;
			Turn.M[Axis][1] = To.Y;
			Turn.M[Axis][2] = To.Z;
		}
	}
	return Turn;
}

bool FSomaFluidSkin::TakesLast(FSomaFluidPose& Is) const
{
	TArray<FMatrix44f> Then;
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source();
	FSomaFluidSkinFrame Last;
	const int32 Num = Works.IsValid() && Is.Moves.Num() > 0 && Works->GetLastMoved(Last, Then) ? Last.Positions.Num() : 0;
	if (Num == 0 || (NumVerts > 0 && Num != NumVerts) || Last.Tangents.Num() < 2 * Num || Made().At.Num() != Num || Then.Num() != Is.Moves.Num())
	{
		return false;
	}
	Is.Skin = Last;
	Is.Takes.SetNumUninitialized(Is.Moves.Num(), EAllowShrinking::No);
	for (int32 m = 0; m < Is.Moves.Num(); ++m)
	{
		Is.Takes[m] = { Then[m], Is.Moves[m], SomaFluidTurn(Then[m], Is.Moves[m]) };
	}
	return true;
}

void FSomaFluidSkin::AsksFor(FSomaFluidPose& Before) const
{
	if (bOwn || Before.Skin.IsValid() || Before.Frame + 1 != GFrameCounter)
	{
		return;
	}
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source();
	FSomaFluidSkinFrame Frame;
	if (Works.IsValid() && Works->GetBefore(Frame) && Frame.Positions.Num() == NumVerts && Frame.Tangents.Num() >= 2 * NumVerts)
	{
		Before.Skin = Frame;
	}
}

bool FSomaFluidSkin::IsLearnt() const
{
	return NumVerts > 0 && NumVerts == (bOwn ? RefAt.Num() : Now().Skin.IsValid() ? Now().Skin.Positions.Num() : NumVerts);
}

void FSomaFluidLearnt::Reads(const FSomaFluidSkinRest& Rest, TConstArrayView<FMatrix44f> Moves, const TArray<uint32>& Triangles, float Apart, float Close)
{
	// (skin that an arm or a leg draws out has its vertices further apart than it was made with, and wants places between them there: so that goes by how it is held just now, as its bones have it)
	TArray<FVector3f> Held;
	const int32 Shares = Rest.NumInfluences;
	if (Moves.Num() > 0 && Shares > 0 && FMath::Min(Rest.Movers.Num(), Rest.Weights.Num()) >= Shares * Rest.At.Num())
	{
		Held.SetNumUninitialized(Rest.At.Num());
		for (int32 v = 0; v < Held.Num(); ++v)
		{
			FVector3f P = FVector3f::ZeroVector;
			float All = 0.f;
			for (int32 q = Shares * v; q < Shares * (v + 1); ++q)
			{
				if (const float W = Rest.Weights[q]; W > 0.f && int32(Rest.Movers[q]) < Moves.Num())
				{
					P += FVector3f(Moves[Rest.Movers[q]].TransformPosition(Rest.At[v])) * W;
					All += W;
				}
			}
			Held[v] = All > 0.5f ? P / All : Rest.At[v];
		}
	}
	SomaFluidMakeSamples(Held.Num() > 0 ? TConstArrayView<FVector3f>(Held) : Rest.At, Triangles, Apart, Samples);
	// (as it was made no part of it lies against another)
	SomaFluidSpeakers(Rest.At, Triangles, Samples, Close, Speaks);
	// (Of the places between, those that speak for nothing are left out: each would be looked at in every tick, and a piece of cloth with large triangles on both of its sides has several times as
	// many of them as vertices. The vertices all stay, for what is wet is told by those.)
	if (Speaks.Num() > 0 && CVarSomaFluidBetween.GetValueOnAnyThread() != 0)
	{
		const int32 NumRest = Rest.At.Num();
		int32 Kept = 0;
		for (int32 s = 0; s < Samples.Num(); ++s)
		{
			if (Speaks[NumRest + s])
			{
				Samples[Kept] = Samples[s];
				Speaks[NumRest + Kept++] = 1;
			}
		}
		Samples.SetNum(Kept);
		Speaks.SetNum(NumRest + Kept);
	}
	TArray<FIntVector> Between;
	Between.Reserve(Samples.Num());
	for (const FSomaFluidSample& Each : Samples)
	{
		Between.Add(FIntVector(Each.A, Each.B, Each.C));
	}
	Runs.Make(Rest, Between);
	// (which vertices each run goes by)
	const int32 NumVerts = Rest.At.Num();
	TArray<int32> LastIn;
	LastIn.Init(INDEX_NONE, NumVerts);
	Corners.Reset(NumVerts);
	CornersFrom.Reset(Runs.Num() + 1);
	for (int32 Run = 0; Run < Runs.Num(); ++Run)
	{
		CornersFrom.Add(Corners.Num());
		const auto GoesBy = [this, &LastIn, Run](int32 v)
		{
			if (LastIn[v] != Run)
			{
				LastIn[v] = Run;
				Corners.Add(v);
			}
		};
		for (const int32 Place : Runs.Of(Run))
		{
			if (Place < NumVerts)
			{
				GoesBy(Place);
				continue;
			}
			const FSomaFluidSample& Lies = Samples[Place - NumVerts];
			GoesBy(Lies.A);
			GoesBy(Lies.B);
			GoesBy(Lies.C);
		}
	}
	CornersFrom.Add(Corners.Num());
}

bool FSomaFluidSkin::FAhead::IsOf(const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe>& Works, int32 Num, float WithApart, float WithClose) const
{
	// (its size is told by where it is, and may be off by a hair from one time to the next)
	return From.Pin() == Works && NumVerts == Num && FMath::IsNearlyEqual(Apart, WithApart, 1.e-3f * Apart) && FMath::IsNearlyEqual(Close, WithClose, 1.e-3f * Close);
}

bool FSomaFluidSkin::LearnsAhead(float Apart, float Close, bool bEarly)
{
	if (NumVerts > 0 || !SpaceOf.IsValid())
	{
		return false;
	}
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = bOwn ? nullptr : Source();
	const FSomaFluidSkinRest Rest = Made();
	const float OverSize = 1.f / FMath::Max(FMatrix44f(SpaceOf->GetComponentTransform().ToMatrixWithScale()).GetMaximumAxisScale(), 1.e-3f);
	const auto Has = [&](const TSharedPtr<FAhead, ESPMode::ThreadSafe>& One) { return One.IsValid() && One->IsOf(Works, Rest.At.Num(), Apart * OverSize, Close * OverSize); };
	bTried |= bEarly;
	if (Rest.At.Num() == 0 || Has(Ahead) || (bEarly && Has(Early)))
	{
		return false;
	}
	const TSharedRef<FAhead, ESPMode::ThreadSafe> Begun = MakeShared<FAhead, ESPMode::ThreadSafe>();
	Begun->From = Works;
	Begun->NumVerts = Rest.At.Num();
	Begun->Apart = Apart * OverSize;
	Begun->Close = Close * OverSize;
	// (its triangles, and all of a mesh that is posed here, are this one's own, which may be gone or somewhere else by then; a source's rest is there for as long as the source is held)
	FSomaOwnMesh Of;
	Of.Triangles = Triangles;
	if (bOwn)
	{
		Of.RefAt = RefAt;
		Of.Bones = Bones;
		Of.Weights = Weights;
	}
	// (how its bones hold it: it need not have been noted for any of the liquid's ticks yet)
	TArray<FMatrix44f> Moves;
	if (bOwn)
	{
		PosesBones(Moves);
	}
	else if (!Works.IsValid() || !Mesh.IsValid() || !Works->GetMoves(*Mesh, Moves))
	{
		Moves.Reset();
	}
	Begun->Task = UE::Tasks::Launch(TEXT("SomaFluidLearnsAhead"), [Begun, Works, Rest, Moves = MoveTemp(Moves), Of = MoveTemp(Of)]
	{
		FSomaFluidSkinRest Its = Rest;
		if (!Works.IsValid())
		{
			Its.At = Of.RefAt;
			Its.Movers = Of.Bones;
			Its.Weights = Of.Weights;
		}
		Begun->Is.Reads(Its, Moves, Of.Triangles, Begun->Apart, Begun->Close);
	}, LowLevelTasks::ETaskPriority::BackgroundHigh);
	(bEarly ? Early : Ahead) = Begun;
	return true;
}

void FSomaFluidSkin::Learns(float Apart, float Close)
{
	NumVerts = bOwn ? RefAt.Num() : Now().Skin.Positions.Num();
	// (its vertices are told in its own measure, and it may be drawn larger or smaller than that)
	const float OverSize = 1.f / FMath::Max(Now().Space.GetMaximumAxisScale(), 1.e-3f);
	// (what was begun as the liquid came near goes before what was read long ago; but in play nobody waits for it, if that is there)
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = bOwn ? nullptr : Source();
	const auto Has = [&](const TSharedPtr<FAhead, ESPMode::ThreadSafe>& One) { return One.IsValid() && One->IsOf(Works, NumVerts, Apart * OverSize, Close * OverSize); };
	const bool bEarly = Has(Early) && !(Has(Ahead) && (Ahead->Task.IsCompleted() || FApp::UseFixedTimeStep()));
	const TSharedPtr<FAhead, ESPMode::ThreadSafe> Begun = bEarly ? Early : Has(Ahead) ? Ahead : nullptr;
	Ahead.Reset();
	Early.Reset();
	FSomaFluidLearnt Is;
	if (Begun.IsValid())
	{
		Begun->Task.Wait();
		Is = MoveTemp(Begun->Is);
	}
	else
	{
		FSomaFluidSkinRest Rest = Made();
		if (Rest.At.Num() != NumVerts)
		{
			// (nothing tells how it was made: its runs are made of it as it is, and where they are is not known by its bones)
			Rest = FSomaFluidSkinRest();
			Rest.At = Now().Skin.Positions;
		}
		Is.Reads(Rest, Now().Moves, Triangles, Apart * OverSize, Close * OverSize);
	}
	Samples = MoveTemp(Is.Samples);
	Speaks = MoveTemp(Is.Speaks);
	Runs = MoveTemp(Is.Runs);
	Corners = MoveTemp(Is.Corners);
	CornersFrom = MoveTemp(Is.CornersFrom);
	LearntFrom = Source();
	Strays = 0.f;
	HungBy.Reset();
	StraysHung = 2.f;
	for (FSomaFluidPose& Each : Poses)
	{
		// (what was noted before is of other runs, or of none)
		Each.Tick = &Each == &Now() ? Each.Tick : 0;
	}
	SomaFluidRooms(Runs, Now());
	Now().Strays = 0.f;
	Now().bHangs = false;
}

bool FSomaFluidSkin::Vertices(const FSomaFluidPose& In, TArray<FVector3f>& Out, const TArray<int32>* Which) const
{
	Out.Reset();
	const FSomaFluidSkinRest Rest = bOwn || In.Takes.Num() > 0 ? Made() : FSomaFluidSkinRest();
	// (One that no drop has come near isn't learnt yet, and has as many as it is made with: TakesLast has looked.)
	const int32 Num = NumVerts > 0 ? NumVerts : Rest.At.Num();
	const FSomaFluidPlaces Its(*this, &In, Rest, Num);
	if (!Its.IsKnown())
	{
		return false;
	}
	Out.SetNumUninitialized(Num);
	if (Which)
	{
		// (only those: the rest of Out says nothing)
		ParallelFor(TEXT("SomaFluidVertices"), Which->Num(), 2048, [&Its, &Out, Which](int32 n) { Out[(*Which)[n]] = Its.Vertex((*Which)[n]); });
		return true;
	}
	ParallelFor(TEXT("SomaFluidVertices"), Num, 2048, [&Its, &Out](int32 v) { Out[v] = Its.Vertex(v); });
	return true;
}

UE::Tasks::TTask<TArray<FVector3f>> FSomaFluidSkin::VerticesBeside(const FSomaFluidPose& In) const
{
	// (All that FSomaFluidPlaces::Vertex goes by: of the skin only how many it has, and of the pose where it stands, what its movers do and the frame that has worked it out.)
	struct FOf
	{
		FSomaFluidSkin Skin;
		FSomaFluidPose Pose;
		FSomaFluidSkinRest Rest;
	};
	const TSharedRef<FOf, ESPMode::ThreadSafe> Of = MakeShared<FOf, ESPMode::ThreadSafe>();
	const bool bTakes = In.Takes.Num() > 0;
	if (bTakes)
	{
		Of->Rest = Made();
	}
	if (bOwn || NumVerts <= 0 || (bTakes && !Of->Rest.Keeps.IsValid()) || !FSomaFluidPlaces(*this, &In, Of->Rest).IsKnown())
	{
		return {};
	}
	Of->Skin.NumVerts = NumVerts;
	Of->Pose.Space = In.Space;
	Of->Pose.Moves = In.Moves;
	Of->Pose.Takes = In.Takes;
	Of->Pose.Skin = In.Skin;
	return UE::Tasks::Launch(TEXT("SomaFluidVerticesBeside"), [Of]()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SomaFluidVerticesBeside);
		const FSomaFluidPlaces Its(Of->Skin, &Of->Pose, Of->Rest);
		TArray<FVector3f> Out;
		Out.SetNumUninitialized(Of->Skin.NumVerts);
		ParallelFor(TEXT("SomaFluidVertices"), Out.Num(), 2048, [&Its, &Out](int32 v) { Out[v] = Its.Vertex(v); });
		return Out;
	}, UE::Tasks::ETaskPriority::BackgroundHigh);
}

bool FSomaFluidSkin::Wants(FSomaFluidPose& In) const
{
	if (!FSomaFluidPlaces(*this, &In, Made()).IsKnown() || CornersFrom.Num() != Runs.Num() + 1)
	{
		return false;
	}
	if (In.Laid.Num() != NumVerts)
	{
		In.Laid.Reset();
		In.Laid.SetNumZeroed(NumVerts, EAllowShrinking::No);
		In.At.SetNumUninitialized(NumVerts, EAllowShrinking::No);
		In.Faces.SetNumUninitialized(NumVerts, EAllowShrinking::No);
	}
	bool bAny = false;
	for (const int32 Run : Near)
	{
		for (int32 n = CornersFrom[Run]; n < CornersFrom[Run + 1]; ++n)
		{
			if (uint8& Is = In.Laid[Corners[n]]; Is == FSomaFluidPose::NotLaid)
			{
				Is = FSomaFluidPose::IsWanted;
				bAny = true;
			}
		}
	}
	return bAny;
}

void FSomaFluidSkin::Lays(FSomaFluidPose& In, const FSomaFluidSkinRest& By, int32 First, int32 End) const
{
	const FSomaFluidPlaces Its(*this, &In, By);
	for (int32 v = First; v < End; ++v)
	{
		if (In.Laid[v] == FSomaFluidPose::IsWanted)
		{
			Its.Vertex(v, In.At[v], In.Faces[v]);
			In.Laid[v] = FSomaFluidPose::IsLaid;
		}
	}
}

bool FSomaFluidSkin::VerticesNow(const FVector& Origin, TArray<FVector3f>& Out, bool bWaits)
{
	Out.Reset();
	MovedBy.Reset();
	if (!Mesh.IsValid() || !SpaceOf.IsValid() || (bOwn && RefAt.Num() == 0))
	{
		return false;
	}
	FTransform Space = SpaceOf->GetComponentTransform();
	Space.AddToTranslation(-Origin);
	MovedTo = FMatrix44f(Space.ToMatrixWithScale());
	// (it may never have been learnt: how many there are is told by what works them out)
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source();
	if (FSomaFluidPose Is; !bWaits && !bOwn && Works.IsValid() && Works->GetMoves(*Mesh, Is.Moves))
	{
		Is.Space = MovedTo;
		if (TakesLast(Is) && Vertices(Is, Out))
		{
			return true;
		}
	}
	FSomaFluidSkinFrame Frame;
	const bool bBuilt = !bOwn && Works.IsValid() && Works->Build(*Mesh, Frame);
	if (bOwn)
	{
		PosesBones(MovedBy);
	}
	const int32 Num = bOwn ? RefAt.Num() : bBuilt ? Frame.Positions.Num() : 0;
	Out.SetNumUninitialized(Num);
	ParallelFor(TEXT("SomaFluidVerticesNow"), Num, 1024, [this, &Frame, &Out](int32 v)
	{
		FVector3f P = bOwn ? FVector3f::ZeroVector : Frame.Positions[v];
		for (int32 q = 4 * v; bOwn && q < 4 * v + 4; ++q)
		{
			if (Weights[q] > 0.f && MovedBy.IsValidIndex(Bones[q]))
			{
				P += FVector3f(MovedBy[Bones[q]].TransformPosition(RefAt[v])) * Weights[q];
			}
		}
		Out[v] = FVector3f(MovedTo.TransformPosition(P));
	});
	return Num > 0;
}

FVector3f FSomaFluidSkin::FacesAt(int32 Vertex) const
{
	FVector3f N = FVector3f::ZeroVector;
	for (int32 q = 4 * Vertex; RefFaces.IsValidIndex(Vertex) && q < 4 * Vertex + 4; ++q)
	{
		if (Weights[q] > 0.f && MovedBy.IsValidIndex(Bones[q]))
		{
			N += FVector3f(MovedBy[Bones[q]].TransformVector(RefFaces[Vertex])) * Weights[q];
		}
	}
	return FVector3f(MovedTo.TransformVector(N)).GetSafeNormal();
}

float FSomaFluidSkin::LowestNow(const FVector& Origin)
{
	if (!bOwn || !Mesh.IsValid() || !SpaceOf.IsValid() || RefAt.Num() == 0)
	{
		return -UE_MAX_FLT;
	}
	if (HeldBy.Num() == 0)
	{
		HeldBy.Init(FBox3f(ForceInit), int32(FMath::Max(Bones)) + 1);
		for (int32 q = 0; q < Bones.Num(); ++q)
		{
			if (Weights[q] > 0.f)
			{
				HeldBy[Bones[q]] += RefAt[q / 4];
			}
		}
	}
	TArray<FMatrix44f> Moves;
	PosesBones(Moves);
	FTransform Space = SpaceOf->GetComponentTransform();
	Space.AddToTranslation(-Origin);
	const FMatrix44f To(Space.ToMatrixWithScale());
	float Lowest = UE_MAX_FLT;
	for (int32 b = 0; b < FMath::Min(HeldBy.Num(), Moves.Num()); ++b)
	{
		if (HeldBy[b].IsValid)
		{
			// (a vertex that several bones hold is between the places where each alone would have it)
			Lowest = FMath::Min(Lowest, float(HeldBy[b].TransformBy(Moves[b] * To).Min.Z));
		}
	}
	return Lowest;
}

bool FSomaFluidSkin::VerticesTaken(const FVector& Origin, TArray<FVector3f>& Out, const TArray<int32>* Which, int32 WhichOf) const
{
	FSomaFluidPose Is;
	if (bOwn || !Mesh.IsValid() || !SpaceOf.IsValid())
	{
		return false;
	}
	Begins();
	Stands(Origin, Is);
	return TakesLast(Is) && Vertices(Is, Out, Is.Skin.Positions.Num() == WhichOf ? Which : nullptr);
}

void FSomaFluidSkin::Forgets()
{
	for (FSomaFluidPose& Each : Poses)
	{
		Each.Tick = 0;
		Each.Skin.Reset();
		Each.Laid.Empty();
		Each.At.Empty();
		Each.Faces.Empty();
	}
	Near.Reset();
}

void FSomaFluidSkin::Compares(const FSomaFluidPose& Then, const FSomaFluidPose* Before, const FSomaFluidSolids::FCloud& Was, FSomaFluidOff& Out) const
{
	const TSharedPtr<ISomaFluidSkinSource, ESPMode::ThreadSafe> Works = Source();
	if (Then.Takes.Num() == 0 || Was.From.Num() != Was.At.Num())
	{
		return;
	}
	// (all of its vertices, wherever the liquid is by now)
	const FSomaFluidSkinRest Rest = Made();
	const auto LaysAll = [this, &Rest](FSomaFluidPose& In)
	{
		if (FSomaFluidPlaces(*this, &In, Rest).IsKnown())
		{
			In.Laid.Init(FSomaFluidPose::IsWanted, NumVerts);
			In.At.SetNumUninitialized(NumVerts);
			In.Faces.SetNumUninitialized(NumVerts);
			Lays(In, Rest, 0, NumVerts);
		}
	};
	FSomaFluidPose Is = Then;
	Is.Takes.Reset();
	Is.Skin.Reset();
	if (Works.IsValid())
	{
		Works->GetBefore(Is.Skin);
	}
	LaysAll(Is);
	const FSomaFluidPlaces Its(*this, &Is, Rest);
	if (!Its.IsKnown())
	{
		return;
	}
	// (how far off it was a tick before: what the liquid was given then, against the frame that it has been taken along from since)
	const bool bKnown = Before && Before->Skin.IsValid() && Before->Takes.Num() > 0;
	FSomaFluidPose WasBefore, HadBefore;
	if (bKnown)
	{
		WasBefore = HadBefore = *Before;
		WasBefore.Takes.Reset();
		WasBefore.Skin = Then.Skin;
		LaysAll(WasBefore);
		LaysAll(HadBefore);
	}
	const FSomaFluidPlaces ItsBefore(*this, bKnown ? &WasBefore : nullptr, Rest), GivenBefore(*this, bKnown ? &HadBefore : nullptr, Rest);
	for (int32 Point = 0; Point < Was.From.Num(); ++Point)
	{
		if (Was.From[Point] >= NumPlaces())
		{
			return;
		}
		const FVector3f Off = Its.Place(Was.From[Point]) - Was.At[Point];
		const float Far = Off.Size(), FarOut = FMath::Abs(Off | Its.Faces(Was.From[Point]));
		++Out.Num;
		Out.Sum += double(Far);
		Out.SumOut += double(FarOut);
		Out.NumOut += FarOut > 0.1f ? 1 : 0;
		Out.NumFar += FarOut > 0.5f ? 1 : 0;
		Out.Most = FMath::Max(Out.Most, Far);
		if (bKnown && ItsBefore.IsKnown() && GivenBefore.IsKnown())
		{
			const float FarOn = (Off - (ItsBefore.Place(Was.From[Point]) - GivenBefore.Place(Was.From[Point]))).Size();
			++Out.NumOn;
			Out.SumOf += double(Far);
			Out.SumOn += double(FarOn);
			Out.MostOf = FMath::Max(Out.MostOf, Far);
			Out.MostOn = FMath::Max(Out.MostOn, FarOn);
		}
		if (FarOut > Out.MostOut)
		{
			Out.MostOut = FarOut;
			Out.Whose = Mesh.IsValid() && Mesh->GetSkinnedAsset() ? Mesh->GetSkinnedAsset()->GetFName() : NAME_None;
			Out.Went = Was.Going[Point].Size();
			Out.Lay = (Its.Place(Was.From[Point]) - Its.Moved(Was.From[Point])).Size();
			Out.LayBefore = bKnown && ItsBefore.IsKnown() ? (ItsBefore.Place(Was.From[Point]) - ItsBefore.Moved(Was.From[Point])).Size() : -1.f;
		}
	}
}

void FSomaFluidSkin::LeavesUnder()
{
	if (Under.Num() != NumVerts)
	{
		Under.Reset();
	}
	if (Under.Num() > 0)
	{
		Near.RemoveAll([this](int32 Run)
		{
			for (const int32 Place : Runs.Of(Run))
			{
				if (!IsUnder(Place))
				{
					return false;
				}
			}
			return true;
		});
	}
}

void SomaFluidLooks(TArrayView<FSomaFluidLook> Looks)
{
	struct FReads
	{
		FSomaFluidPlaces Now, Before, Then;
	};
	struct FPart
	{
		/** (or which of Laid) */
		int32 Look, First, End;
		float Strayed = 0.f, Missed = -1.f;
	};
	// Where the vertices are that those places go by, in each of the poses that they are looked at in: once for all of them, and for the ticks to come. (On a
	// skin of wide triangles most places lie between its vertices: a dozen of them go by each, and each is looked at more than once below.)
	struct FLaid
	{
		const FSomaFluidSkin* Skin;
		FSomaFluidPose* Pose;
		FSomaFluidSkinRest Made;
		bool bAny = false;
	};
	TArray<FLaid, TInlineAllocator<48>> Laid;
	for (const FSomaFluidLook& Look : Looks)
	{
		for (FSomaFluidPose* Pose : { &Look.Skin->Now(), Look.Before, Look.Then })
		{
			if (Pose)
			{
				Laid.Add({ Look.Skin, Pose, Look.Skin->Made() });
			}
		}
	}
	ParallelFor(TEXT("SomaFluidWants"), Laid.Num(), 1, [&Laid](int32 n) { Laid[n].bAny = Laid[n].Skin->Wants(*Laid[n].Pose); });
	TArray<FPart, TInlineAllocator<128>> Parts;
	for (int32 n = 0; n < Laid.Num(); ++n)
	{
		constexpr int32 InPart = 1024;
		for (int32 First = 0; Laid[n].bAny && First < Laid[n].Skin->NumVerts; First += InPart)
		{
			Parts.Add({ n, First, FMath::Min(First + InPart, Laid[n].Skin->NumVerts) });
		}
	}
	ParallelFor(TEXT("SomaFluidLays"), Parts.Num(), 1, [&Laid, &Parts](int32 p)
	{
		const FLaid& Its = Laid[Parts[p].Look];
		Its.Skin->Lays(*Its.Pose, Its.Made, Parts[p].First, Parts[p].End);
	});
	Parts.Reset();
	TArray<FReads, TInlineAllocator<16>> Reads;
	for (int32 l = 0; l < Looks.Num(); ++l)
	{
		const FSomaFluidLook& Look = Looks[l];
		const FSomaFluidSkin& Skin = *Look.Skin;
		const FSomaFluidSkinRest Made = Skin.Made();
		Reads.Add({ FSomaFluidPlaces(Skin, &Skin.Now(), Made), FSomaFluidPlaces(Skin, Look.Before, Made), FSomaFluidPlaces(Skin, Look.Then, Made) });
		TArray<int32>& Where = Look.Cloud->Where;
		Where.SetNumUninitialized(Skin.NumPlaces(), EAllowShrinking::No);
		static_assert(INDEX_NONE == -1);
		FMemory::Memset(Where.GetData(), 0xFF, sizeof(int32) * Where.Num());
		constexpr int32 InPart = 8;
		for (int32 First = 0; First < Skin.Near.Num(); First += InPart)
		{
			Parts.Add({ l, First, FMath::Min(First + InPart, Skin.Near.Num()) });
		}
	}
	// Which are near. (Those that were a tick ago count wherever they are now. The liquid has not moved since, so what was near it then
	// is what it lies on; and the room round it is drawn by how fast it was going, which says nothing of a frame much longer than the one
	// before. A game that stalls for a quarter of a second while its character walks has taken that skin half a metre: left out,
	// the liquid had nothing under it for that frame, and the whole of a coat was left hanging in the air where the body had
	// been. And if its last steps are still being worked out, it is known only as it lay two ticks ago.)
	ParallelFor(TEXT("SomaFluidNear"), Parts.Num(), 1, [&Looks, &Reads, &Parts](int32 p)
	{
		FPart& Part = Parts[p];
		const FSomaFluidLook& Look = Looks[Part.Look];
		const FSomaFluidRoom& Room = *Look.Room;
		const FSomaFluidRoom* const Checks = Look.Checks;
		const FSomaFluidSkin& Skin = *Look.Skin;
		const FReads& Its = Reads[Part.Look];
		const FMatrix44f* const By = SomaFluidThenBy(Look.Before);
		TArray<int32>& Where = Look.Cloud->Where;
		for (int32 n = Part.First; n < Part.End; ++n)
		{
			const int32 Run = Skin.Near[n];
			// (where its places were is not known, but where the run was is: then all of it counts)
			const auto AllOf = [&Look, &Skin, &Its, By, Run](const FSomaFluidRoom& In)
			{
				return !In.IsWhole() && ((!Its.Before.IsKnown() && In.Meets(SomaFluidRunBox(Skin, Look.Before, Run))) || (!Its.Then.IsKnown() && In.Meets(SomaFluidRunBox(Skin, Look.Then, Run, By))));
			};
			const auto Comes = [&Look, &Its, By](const FSomaFluidRoom& In, int32 Place, const FVector3f& Here)
			{
				if (In.Has(Here) || (Its.Before.IsKnown() && (Look.bFollows || !In.IsWhole()) && In.Has(Its.Before.Place(Place))))
				{
					return true;
				}
				return Its.Then.IsKnown() && !In.IsWhole() && In.Has(By ? FVector3f(By->TransformPosition(Its.Then.Place(Place))) : Its.Then.Place(Place));
			};
			const bool bAll = AllOf(Room), bAllChecked = Checks && AllOf(*Checks), bPicked = !Checks || !Skin.Picked.IsValidIndex(Run) || Skin.Picked[Run];
			const TArray<FBox3f>& Rooms = Skin.Now().Rooms;
			const FBox3f Box = Rooms.IsValidIndex(Run) ? Rooms[Run] : FBox3f(ForceInit);
			for (const int32 Place : Skin.Runs.Of(Run))
			{
				const FVector3f Here = Its.Now.Place(Place);
				const float Out = Box.IsValid ? FMath::Max(FVector3f::Max(Box.Min - Here, Here - Box.Max).GetMax(), 0.f) : 0.f;
				// (with 2 only by what 1 would have looked at: it is to know as little)
				Part.Strayed = bPicked ? FMath::Max(Part.Strayed, Out) : Part.Strayed;
				if ((!bAll && !Comes(Room, Place, Here)) || Skin.IsUnder(Place))
				{
					continue;
				}
				Where[Place] = 0;
				if (Checks)
				{
					// (1: soma.FluidRoom 1 would have left it out)
					const bool bNear = bAllChecked || Comes(*Checks, Place, Here);
					Where[Place] = bPicked && bNear ? 0 : 1;
					Part.Missed = bNear && !bPicked ? FMath::Max(Part.Missed, Out) : Part.Missed;
				}
			}
		}
	});
	for (const FPart& Part : Parts)
	{
		FSomaFluidLook& Look = Looks[Part.Look];
		Look.Strayed = FMath::Max(Look.Strayed, Part.Strayed);
		Look.Missed = FMath::Max(Look.Missed, Part.Missed);
	}
	// Their numbers, in the order of the places.
	ParallelFor(TEXT("SomaFluidNumbers"), Looks.Num(), 1, [&Looks](int32 l)
	{
		FSomaFluidSolids::FCloud& Cloud = *Looks[l].Cloud;
		Cloud.From.Reset();
		Cloud.Missed.Reset();
		for (int32 Place = 0; Place < Cloud.Where.Num(); ++Place)
		{
			if (Cloud.Where[Place] != INDEX_NONE)
			{
				if (Looks[l].Checks)
				{
					Cloud.Missed.Add(uint8(Cloud.Where[Place]));
				}
				Cloud.Where[Place] = Cloud.From.Add(Place);
			}
		}
		const int32 Points = Cloud.From.Num();
		Cloud.At.SetNumUninitialized(Points, EAllowShrinking::No);
		Cloud.Faces.SetNumUninitialized(Points, EAllowShrinking::No);
		Cloud.Going.SetNumUninitialized(Points, EAllowShrinking::No);
		Cloud.Vertex.SetNumUninitialized(Points, EAllowShrinking::No);
		Cloud.Speaks.SetNumUninitialized(Looks[l].Skin->Speaks.Num() == Cloud.Where.Num() ? Points : 0, EAllowShrinking::No);
	});
	// And what the liquid is to know of each.
	Parts.Reset();
	for (int32 l = 0; l < Looks.Num(); ++l)
	{
		constexpr int32 InPart = 512;
		const int32 Points = Looks[l].Cloud->From.Num();
		for (int32 First = 0; First < Points; First += InPart)
		{
			Parts.Add({ l, First, FMath::Min(First + InPart, Points) });
		}
	}
	ParallelFor(TEXT("SomaFluidPoints"), Parts.Num(), 1, [&Looks, &Reads, &Parts](int32 p)
	{
		const FPart& Part = Parts[p];
		const FSomaFluidLook& Look = Looks[Part.Look];
		const FSomaFluidSkin& Skin = *Look.Skin;
		const FReads& Its = Reads[Part.Look];
		FSomaFluidSolids::FCloud& Cloud = *Look.Cloud;
		const FSomaFluidPose& Now = Skin.Now();
		// (nobody asked for its skin a tick ago, for nothing was near it then: what moves it says how it goes)
		const bool bByMovers = !Look.bFollows && Its.Before.IsMoved() && Its.Now.IsMoved() && !Now.IsAnew();
		// (a point that would have moved faster than anything of a body does has been put somewhere else: it is not moving)
		const float Fastest = 4000.f * 4000.f;
		for (int32 Point = Part.First; Point < Part.End; ++Point)
		{
			const int32 Place = Cloud.From[Point];
			const FVector3f P = Its.Now.Place(Place);
			FVector3f Going = FVector3f::ZeroVector;
			if (Look.bFollows || bByMovers)
			{
				const FVector3f Was = bByMovers ? Its.Before.Moved(Place) : Its.Before.Place(Place);
				Going = ((bByMovers ? Its.Now.Moved(Place) : P) - (Now.bCarried ? FVector3f(Now.Jump.TransformPosition(Was)) : Was)) * Look.OverTook;
				if (Going.SizeSquared() > Fastest)
				{
					Going = FVector3f::ZeroVector;
				}
			}
			Cloud.At[Point] = P;
			Cloud.Going[Point] = Going;
			Cloud.Faces[Point] = Its.Now.Faces(Place);
			Cloud.Vertex[Point] = Place;
			if (Cloud.Speaks.Num() > 0)
			{
				Cloud.Speaks[Point] = Skin.Speaks[Place];
			}
			if (Place >= Skin.NumVerts)
			{
				const FSomaFluidSample& Lies = Skin.Samples[Place - Skin.NumVerts];
				Cloud.Vertex[Point] = Lies.ShareA >= Lies.ShareB && Lies.ShareA >= Lies.ShareC ? Lies.A : Lies.ShareB >= Lies.ShareC ? Lies.B : Lies.C;
			}
		}
	});
}

FSomaFluidGoes::FSomaFluidGoes(const FSomaFluidSolver& InSim, float InAhead, float InDraws, float Round, TArray<TPair<FVector3f, FVector3f>> InPoured, TConstArrayView<FMatrix44f> InJumps)
	: Sim(InSim), Poured(MoveTemp(InPoured)), Jumps(InJumps), Ahead(InAhead)
{
	// (what is solid is looked for as far off as a particle reaches; and the place under one that lies on a skin is up to a spacing from it)
	Still = FMath::Max(Sim.Reach() + 1.5f, Sim.Spacing + Round + 0.5f) + (490.f + 0.5f * InDraws) * Ahead * Ahead;
	// (a limb turns by up to some twenty radians a second: half of that is by how much of its way the way bends off a straight one)
	Bends = FMath::Min(0.15f + 10.f * Ahead, 1.f);
}

float FSomaFluidGoes::Turns(int32 i, FVector3f& OutGoes) const
{
	const float Fast = FMath::Min(Sim.Going[i].Size(), Sim.TopSpeed);
	const FSomaFluidTouch& Touch = Sim.Touches[i];
	if (Touch.Solid != INDEX_NONE)
	{
		// One that is taken along by what it lies on goes on with that, along a line that bends as a limb turns.
		if (const float Past = (Sim.Going[i] - Touch.Going).Size(); Past < 0.5f * Fast)
		{
			OutGoes = Sim.Going[i].GetClampedToMaxSize(Sim.TopSpeed);
			return Otherwise + Past + Bends * Fast;
		}
	}
	// Any other may be turned aside: by what it runs into, by the rest of the liquid.
	OutGoes = FVector3f::ZeroVector;
	return Otherwise + Fast;
}

template <typename EachType>
void FSomaFluidGoes::Ways(int32 i, const FVector3f& Goes, EachType&& Each) const
{
	const FVector3f Way = Goes * Ahead, &At = Sim.At[i];
	// (on top of others: what lies under all of them takes it along)
	const bool bRides = Sim.Rides.Num() == Sim.Num() && Sim.RideOff.Num() == Sim.Num() && Sim.Rides[i] > 0.01f, bOnTop = bRides && Sim.RideOff[i].SizeSquared() > FMath::Square(Sim.Spacing);
	Each(At, At + Way);
	if (bOnTop)
	{
		Each(At + Sim.RideOff[i], At + Sim.RideOff[i] + Way);
	}
	if (bRides || Sim.Touches[i].Solid != INDEX_NONE)
	{
		for (const FMatrix44f& By : Jumps)
		{
			const FVector3f There(By.TransformPosition(At));
			Each(There, There + Way);
			if (bOnTop)
			{
				const FVector3f Foot(By.TransformPosition(At + Sim.RideOff[i]));
				Each(Foot, Foot + Way);
			}
		}
	}
}

bool FSomaFluidGoes::ComesTo(const FBox3f& Box, TArray<int32>& Out) const
{
	Out.Reset();
	const auto Near = [&Box](const FVector3f& From, const FVector3f& To, float Reach)
	{
		const FVector3f Least = FVector3f::Min(From, To) - Box.Max, Most = FVector3f::Max(From, To) - Box.Min;
		return Least.X < Reach && Least.Y < Reach && Least.Z < Reach && Most.X > -Reach && Most.Y > -Reach && Most.Z > -Reach;
	};
	const int32 Count = Sim.Num();
	constexpr int32 InBatch = 2048;
	TArray<TArray<int32>, TInlineAllocator<64>> Found;
	Found.SetNum(FMath::DivideAndRoundUp(Count, InBatch));
	ParallelFor(TEXT("SomaFluidComes"), Found.Num(), 1, [this, &Found, &Near, Count](int32 b)
	{
		for (int32 i = b * InBatch; i < FMath::Min((b + 1) * InBatch, Count); ++i)
		{
			FVector3f Goes;
			const float Reach = Still + Turns(i, Goes) * Ahead;
			bool bNear = false;
			Ways(i, Goes, [&bNear, &Near, Reach](const FVector3f& From, const FVector3f& To) { bNear = bNear || Near(From, To, Reach); });
			if (bNear)
			{
				Found[b].Add(i);
			}
		}
	});
	for (const TArray<int32>& Those : Found)
	{
		Out.Append(Those);
	}
	return Out.Num() > 0 || Poured.ContainsByPredicate([this, &Near](const TPair<FVector3f, FVector3f>& One) { return Near(One.Key, One.Value, PouredReach(One)); });
}

float FSomaFluidGoes::PouredReach(const TPair<FVector3f, FVector3f>& One) const
{
	return Still + Otherwise * Ahead + (One.Value - One.Key).Size();
}

void FSomaFluidGoes::Fills(FSomaFluidRoom& Room, const FBox3f& Within, TConstArrayView<int32> Those, TConstArrayView<float> Struck) const
{
	const auto Reaches = [this, Those, Struck](int32 k, FVector3f& OutGoes)
	{
		const float Off = Turns(Those[k], OutGoes);
		return Still + (Struck.Num() > 0 ? FMath::Max(Off, Otherwise + FMath::Min(Struck[k], Sim.TopSpeed)) : Off) * Ahead;
	};
	// (each is put in row by row of blocks: where many go fast, and so reach far, the blocks are as much larger as brings all of them
	// together to no more than some tens of thousands of rows)
	float Rows = 0.f;
	for (int32 k = 0; k < Those.Num(); ++k)
	{
		FVector3f Goes;
		const float Reach = Reaches(k, Goes);
		Rows += Reach * (Reach + 2.f * Goes.Size() * Ahead);
	}
	for (const TPair<FVector3f, FVector3f>& One : Poured)
	{
		const float Reach = PouredReach(One);
		Rows += Reach * (Reach + 2.f * (One.Value - One.Key).Size());
	}
	Room.Begins(Within, Those.Num(), FMath::Sqrt(UE_PI * Rows / MostRows(Those.Num() + Poured.Num())));
	for (int32 k = 0; k < Those.Num(); ++k)
	{
		FVector3f Goes;
		const float Reach = Reaches(k, Goes);
		Ways(Those[k], Goes, [&Room, Reach](const FVector3f& From, const FVector3f& To) { Room.Add(From, To, Reach); });
	}
	for (const TPair<FVector3f, FVector3f>& One : Poured)
	{
		Room.Add(One.Key, One.Value, PouredReach(One));
	}
}

void FSomaFluidGoes::FillsMore(FSomaFluidRoom& Room, const FBox3f& Within, TConstArrayView<int32> Those, TConstArrayView<float> Struck) const
{
	// (what is in it already is right for all the others. Its blocks are as wide as was right for those: with many that reach far now it is begun anew, in wider ones)
	TArray<TTuple<int32, float, FVector3f>> More;
	float Rows = 0.f;
	for (int32 k = 0; k < Those.Num(); ++k)
	{
		FVector3f Goes;
		const float Off = Turns(Those[k], Goes), Hit = Otherwise + FMath::Min(Struck[k], Sim.TopSpeed);
		if (Hit > Off)
		{
			const float Reach = Still + Hit * Ahead;
			Rows += Reach * (Reach + 2.f * Goes.Size() * Ahead);
			More.Emplace(Those[k], Reach, Goes);
		}
	}
	if (Room.IsWhole() || UE_PI * Rows > MostRows(Those.Num()) * FMath::Square(Room.GetWide()))
	{
		Fills(Room, Within, Those, Struck);
		return;
	}
	for (const TTuple<int32, float, FVector3f>& One : More)
	{
		Ways(One.Get<0>(), One.Get<2>(), [&Room, Reach = One.Get<1>()](const FVector3f& From, const FVector3f& To) { Room.Add(From, To, Reach); });
	}
}

void FSomaFluidGoes::Adds(const FComes& One)
{
	const float Fast = One.Going.Size() + One.Besides;
	if (Fast <= Otherwise || !One.Round.IsValid)
	{
		return;
	}
	Fastest = FMath::Max(Fastest, FMath::Min(Fast, Sim.TopSpeed));
	if (Comes.Num() % InLot == 0)
	{
		Lots.Add(FBox3f(ForceInit));
	}
	Lots.Last() += One.Round;
	Comes.Add(One);
}

void FSomaFluidGoes::Notes(TConstArrayView<FSomaFluidSkin*> Skins, uint32 Before)
{
	for (FSomaFluidSkin* Skin : Skins)
	{
		const FSomaFluidPose& Now = Skin->Now();
		const FSomaFluidPose* Was = Skin->PoseIn(Before);
		if (!Was || Now.Took <= 0.f || Now.Rooms.Num() != Skin->Runs.Num() || Was->Rooms.Num() != Skin->Runs.Num())
		{
			continue;
		}
		for (const int32 Run : Skin->Near)
		{
			if (Now.Rooms[Run].IsValid && Was->Rooms[Run].IsValid)
			{
				const FVector3f Lay = Was->Rooms[Run].GetCenter();
				const FVector3f Going = (Now.Rooms[Run].GetCenter() - (Now.bCarried ? FVector3f(Now.Jump.TransformPosition(Lay)) : Lay)) / Now.Took;
				Adds({ (Now.Rooms[Run].ExpandBy(Now.Strays) + Was->Rooms[Run].ExpandBy(Was->Strays)).ExpandBy(Still), Going.GetClampedToMaxSize(Sim.TopSpeed), 0.f });
			}
		}
	}
}

void FSomaFluidGoes::Notes(const FSomaFluidSolids& Were)
{
	// (what turns goes fastest at its furthest point)
	for (const FSomaFluidSolids::FShape& Shape : Were.Shapes)
	{
		Notes(Shape.Bounds, Shape.Going, 0.5f * Shape.Turning.Size() * Shape.Bounds.GetSize().Size());
	}
	for (const TSharedPtr<const FSomaFluidSolids::FSurface, ESPMode::ThreadSafe>& Surface : Were.Surfaces)
	{
		if (Surface)
		{
			Notes(Surface->Bounds, Surface->Going, 0.5f * Surface->Turning.Size() * Surface->Bounds.GetSize().Size());
		}
	}
}

void FSomaFluidGoes::Notes(const FBox3f& Box, const FVector3f& Going, float Besides)
{
	// (where it is on its way: up to a tick on from there by now, or if the last steps are still being worked out, not even there yet)
	const FVector3f Way = Going * Ahead;
	Adds({ (Box + Box.ShiftBy(Way) + Box.ShiftBy(-Way)).ExpandBy(Still), Going.GetClampedToMaxSize(Sim.TopSpeed), Besides });
}

bool FSomaFluidGoes::Strikes(TConstArrayView<int32> Those, TArray<float>& Out)
{
	Out.Reset();
	if (Comes.Num() == 0)
	{
		return false;
	}
	// (Each particle by each of those, unless that is more than is worth finding out: then all are reckoned with as struck by the fastest. And each of them once: the body, the cloth that is round it
	// and what that hangs from all ask, one after the other, and mostly about the same ones.)
	const bool bEach = int64(Those.Num()) * Lots.Num() < 1000000;
	Out.SetNumUninitialized(Those.Num());
	if (StruckOf.Num() != Sim.Num() || StruckBy != Comes.Num())
	{
		StruckOf.Init(-1.f, Sim.Num());
		StruckBy = Comes.Num();
	}
	ParallelFor(TEXT("SomaFluidStruck"), Those.Num(), 128, [this, Those, &Out, bEach](int32 k)
	{
		const int32 i = Those[k];
		if (!bEach)
		{
			Out[k] = Fastest;
			return;
		}
		if (StruckOf[i] >= 0.f)
		{
			Out[k] = StruckOf[i];
			return;
		}
		float Hard = 0.f;
		for (int32 Lot = 0; Lot < Lots.Num(); ++Lot)
		{
			if (!Lots[Lot].IsInside(Sim.At[i]))
			{
				continue;
			}
			for (int32 n = Lot * InLot; n < FMath::Min((Lot + 1) * InLot, Comes.Num()); ++n)
			{
				if (Comes[n].Round.IsInside(Sim.At[i]))
				{
					Hard = FMath::Max(Hard, (Comes[n].Going - Sim.Going[i]).Size() + Comes[n].Besides);
				}
			}
		}
		Out[k] = StruckOf[i] = Hard;
	});
	for (int32 k = 0; k < Those.Num(); ++k)
	{
		FVector3f Goes;
		if ((Otherwise + FMath::Min(Out[k], Sim.TopSpeed) - Turns(Those[k], Goes)) * Ahead > 0.5f)
		{
			return true;
		}
	}
	return false;
}
