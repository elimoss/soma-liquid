#include "SomaWetMapGpu.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "ShaderParameterStruct.h"
#include "SomaLiquidBuffers.h"
#include "SomaThickCoatGpu.h"

BEGIN_SHADER_PARAMETER_STRUCT(FSomaWetMapParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Texels)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, Tiles)
	SHADER_PARAMETER(uint32, NumTiles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Corners)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, Places)
	SHADER_PARAMETER(float, Side)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, FeetAt)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, FeetFaces)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, FeetStart)
	SHADER_PARAMETER(uint32, FeetMask)
	SHADER_PARAMETER(float, Radius)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WideBits)
	SHADER_PARAMETER(uint32, WideMask)
	SHADER_PARAMETER(float, WideCell)
	SHADER_PARAMETER(FUintVector2, ChannelOf)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, HowWet)
	SHADER_PARAMETER(uint32, Channel)
	SHADER_PARAMETER(uint32, Bares)
	SHADER_PARAMETER(FUintVector4, Less)
	SHADER_PARAMETER(uint32, GroupsAcross)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Copied)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CellOn)
	SHADER_PARAMETER(uint32, NumCells)
	SHADER_PARAMETER(FVector4f, Thick)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Active)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, ActiveArgs)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ActiveRead)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Kept)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Map)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Touched)
	RDG_BUFFER_ACCESS(Args, ERHIAccess::IndirectArgs)
END_SHADER_PARAMETER_STRUCT()

#define SOMA_WET_PASS(Name) \
	class FSomaWet##Name##CS final : public FGlobalShader \
	{ \
	public: \
		DECLARE_GLOBAL_SHADER(FSomaWet##Name##CS); \
		SHADER_USE_PARAMETER_STRUCT(FSomaWet##Name##CS, FGlobalShader); \
		using FParameters = FSomaWetMapParameters; \
		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) \
		{ \
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5); \
		} \
	}; \
	IMPLEMENT_GLOBAL_SHADER(FSomaWet##Name##CS, "/Plugin/SomaLiquid/Private/SomaWetMap.usf", "Wet" #Name "CS", SF_Compute)

SOMA_WET_PASS(Tiles);
SOMA_WET_PASS(Paint);
SOMA_WET_PASS(Vertices);
SOMA_WET_PASS(Dry);
SOMA_WET_PASS(Take);
SOMA_WET_PASS(Touch);

// ---- What wets

static uint32 SomaWetBucket(const FIntVector& Cell)
{
	return (uint32(Cell.X) * 73856093u) ^ (uint32(Cell.Y) * 19349663u) ^ (uint32(Cell.Z) * 83492791u);
}

static FIntVector SomaWetCell(const FVector4f& P, float Wide)
{
	return FIntVector(FMath::FloorToInt32(P.X / Wide), FMath::FloorToInt32(P.Y / Wide), FMath::FloorToInt32(P.Z / Wide));
}

void FSomaWetFeet::Reset()
{
	At.Reset();
	Faces.Reset();
}

void FSomaWetFeet::Add(const FVector3f& Where, const FVector3f& Facing, float Much, uint32 Liquid)
{
	At.Emplace(Where.X, Where.Y, Where.Z, float(Liquid));
	Faces.Emplace(Facing.X, Facing.Y, Facing.Z, Much);
}

void FSomaWetFeet::Sort(float Reaches)
{
	const int32 Count = At.Num();
	const uint32 Buckets = FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(2 * Count, 256)));
	TArray<uint32> Of;
	Of.SetNumUninitialized(Count);
	Start.Init(0, int32(Buckets) + 1);
	WideCell = Reaches + Radius;
	constexpr uint32 Bits = 1u << 18;
	WideBits.Init(0, int32(Bits / 32));
	for (int32 f = 0; f < Count; ++f)
	{
		Of[f] = SomaWetBucket(SomaWetCell(At[f], Radius)) & (Buckets - 1);
		++Start[Of[f] + 1];
		const uint32 Bit = SomaWetBucket(SomaWetCell(At[f], WideCell)) & (Bits - 1);
		WideBits[Bit >> 5] |= 1u << (Bit & 31);
	}
	for (uint32 b = 0; b < Buckets; ++b)
	{
		Start[b + 1] += Start[b];
	}
	TArray<uint32> Next(Start.GetData(), int32(Buckets));
	SortedAt.SetNumUninitialized(Count);
	SortedFaces.SetNumUninitialized(Count);
	for (int32 f = 0; f < Count; ++f)
	{
		const uint32 To = Next[Of[f]]++;
		SortedAt[To] = At[f];
		SortedFaces[To] = Faces[f];
	}
}

// ---- The map

FSomaWetMapGpu::FSomaWetMapGpu() = default;

FSomaWetMapGpu::~FSomaWetMapGpu()
{
	if (KeptThere.IsValid() && !IsInRenderingThread())
	{
		ENQUEUE_RENDER_COMMAND(SomaWetMapGone)([A = MoveTemp(TexelsThere), B = MoveTemp(TilesThere), C = MoveTemp(CornersThere), D = MoveTemp(KeptThere)](FRHICommandListImmediate&) {});
	}
}

namespace
{
	/** A page of a map while it is laid out: which triangle each of its texels is on, and its place in that (shares of the second and the third corner). */
	struct FSomaWetPage
	{
		int32 Across = 0;
		/** How wide a texel is on the mesh (cm). */
		float Wide = 0.f;
		TArray<int32> On;
		TArray<FVector2f> Shares;
		/** Where in the map it begins. */
		FIntPoint From = FIntPoint::ZeroValue;

		/** Whether a place so far (cm) from the one that a texel has is taken for that one. */
		bool IsNear(float Off) const { return Off < 1.f + 4.f * Wide; }

		FSomaWetPage(double UnitCm, float TexelCm, int32 Widest)
		{
			Across = FMath::Clamp(int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Clamp(UnitCm / FMath::Max(double(TexelCm), 0.01), 1.0, 4096.0)))), 256, Widest);
			Wide = float(UnitCm / double(Across));
			On.Init(INDEX_NONE, Across * Across);
			Shares.SetNumZeroed(Across * Across);
		}
	};

	/** How wide a page can be, and how much of a map (texels) all of them can be together. */
	constexpr int32 SomaWetPageWidest = 2048, SomaWetMapMost = 3 * SomaWetPageWidest * SomaWetPageWidest;

	/** Lays pages side by side, the widest first: these in one row, what is left in rows below it. How large a map that takes. */
	FIntPoint SomaWetPagesLie(TArray<FSomaWetPage>& Pages)
	{
		TArray<FSomaWetPage*> Order;
		for (FSomaWetPage& Page : Pages)
		{
			Order.Add(&Page);
		}
		Order.StableSort([](const FSomaWetPage& A, const FSomaWetPage& B) { return A.Across > B.Across; });
		FIntPoint Size = FIntPoint::ZeroValue, Free = FIntPoint::ZeroValue;
		for (FSomaWetPage* Page : Order)
		{
			if (Page->Across == Order[0]->Across && Size.X < 3 * SomaWetPageWidest)
			{
				Size = FIntPoint(Size.X + Page->Across, Page->Across);
			}
			else if (Free.X + Page->Across > Size.X)
			{
				Free = FIntPoint(0, Size.Y);
				Size.Y += Page->Across;
			}
			Page->From = Free;
			Free.X += Page->Across;
		}
		return Size;
	}

	/** What goes on a page together: one of the mesh's materials, or that much of it on which its texture lies one way round (0: as it is, 1: mirrored). */
	struct FSomaWetPiece
	{
		int32 Slot = INDEX_NONE;
		int32 Way = INDEX_NONE;
		/** How much of the mesh it is (cm2), and of the texture. */
		double Skin = 0.0;
		double Said = 0.0;
	};

	/**
	 * The texels that a piece gets on a page. And of all where it lies: how many are free there; how many have another piece's place of the mesh (Taken), or the same as this one's (Same: a shell
	 * over the skin, with the skin's places in the texture); and how many lie on another place of its own (Again).
	 */
	struct FSomaWetFit
	{
		struct FTexel
		{
			int32 Where;
			int32 On;
			FVector2f Share;
		};
		TArray<FTexel> Has;
		int32 Free = 0;
		int32 Taken = 0;
		int32 Same = 0;
		int32 Again = 0;

		bool IsAny() const { return Has.Num() + Same > 0; }
		bool Goes() const { return IsAny() && Taken <= (Free + Same) / 10; }
	};

	/** A mesh as its map is laid out from it. */
	struct FSomaWetLay
	{
		const FSomaWetMapMesh& Mesh;
		/** Where each triangle's corners are in the texture, and which way round that lies there. */
		TArray<FVector2f> At;
		TArray<int32> Way;

		explicit FSomaWetLay(const FSomaWetMapMesh& InMesh)
			: Mesh(InMesh)
		{
		}

		FVector3f PlaceAt(int32 t, const FVector2f& Share) const
		{
			const FVector3f &A = Mesh.Rest[Mesh.Triangles[3 * t]], &B = Mesh.Rest[Mesh.Triangles[3 * t + 1]], &C = Mesh.Rest[Mesh.Triangles[3 * t + 2]];
			return A + (B - A) * Share.X + (C - A) * Share.Y;
		}

		FVector3f PlaceAt(const FSomaWetPage& Page, int32 Texel) const
		{
			return PlaceAt(Page.On[Texel], Page.Shares[Texel]);
		}

		bool SharesAt(int32 t, const FVector2f& P, FVector2f& Out) const
		{
			const FVector2f A = At[3 * t], B = At[3 * t + 1] - A, C = At[3 * t + 2] - A, Q = P - A;
			const float Det = B.X * C.Y - B.Y * C.X;
			if (FMath::Abs(Det) < 1.e-12f)
			{
				return false;
			}
			Out = FVector2f((Q.X * C.Y - Q.Y * C.X) / Det, (B.X * Q.Y - B.Y * Q.X) / Det);
			return true;
		}

		static FVector2f MidstOf(const FSomaWetPage& Page, int32 Texel)
		{
			return FVector2f((float(Texel % Page.Across) + 0.5f) / float(Page.Across), (float(Texel / Page.Across) + 0.5f) / float(Page.Across));
		}

		void Fits(const FSomaWetPiece& Piece, const FSomaWetPage& Page, FSomaWetFit& Out) const
		{
			Out = FSomaWetFit();
			const int32 Across = Page.Across;
			// (no more than so many texels, by how much of the texture it has: once a tenth of that is taken there is no need to look at the rest)
			const double Most = 1.2 * Piece.Said * double(Across) * double(Across) + 64.0;
			TArray<int32> Mine;
			Mine.Init(INDEX_NONE, Across * Across);
			for (int32 t = 0; t < Way.Num() && 10.0 * double(Out.Taken) <= Most; ++t)
			{
				if (Mesh.SlotOf[t] != Piece.Slot || (Piece.Way != INDEX_NONE && Way[t] != Piece.Way))
				{
					continue;
				}
				const FVector2f A = At[3 * t] * float(Across), B = At[3 * t + 1] * float(Across), C = At[3 * t + 2] * float(Across);
				const int32 X0 = FMath::Max(FMath::FloorToInt32(FMath::Min3(A.X, B.X, C.X) - 0.5f), 0), X1 = FMath::Min(FMath::CeilToInt32(FMath::Max3(A.X, B.X, C.X) - 0.5f), Across - 1);
				const int32 Y0 = FMath::Max(FMath::FloorToInt32(FMath::Min3(A.Y, B.Y, C.Y) - 0.5f), 0), Y1 = FMath::Min(FMath::CeilToInt32(FMath::Max3(A.Y, B.Y, C.Y) - 0.5f), Across - 1);
				for (int32 y = Y0; y <= Y1; ++y)
				{
					for (int32 x = X0; x <= X1; ++x)
					{
						const int32 Texel = y * Across + x;
						FVector2f Share;
						if (!SharesAt(t, MidstOf(Page, Texel), Share) || Share.X < -1.e-4f || Share.Y < -1.e-4f || Share.X + Share.Y > 1.0001f)
						{
							continue;
						}
						if (Page.On[Texel] != INDEX_NONE)
						{
							++(Page.IsNear(FVector3f::Dist(PlaceAt(Page, Texel), PlaceAt(t, Share))) ? Out.Same : Out.Taken);
							continue;
						}
						++Out.Free;
						if (Mine[Texel] == INDEX_NONE)
						{
							Mine[Texel] = Out.Has.Num();
							Out.Has.Add({ Texel, t, Share });
							continue;
						}
						// (neighbours share an edge; what lies further off is another place of the mesh)
						const FSomaWetFit::FTexel& Had = Out.Has[Mine[Texel]];
						Out.Again += FVector3f::DistSquared(PlaceAt(Had.On, Had.Share), PlaceAt(t, Share)) > FMath::Square(4.f * Page.Wide) ? 1 : 0;
					}
				}
			}
		}
	};
}

FVector4f FSomaWetMapGpu::PageOf(int32 Slot, bool bMirrored) const
{
	const TStaticArray<FVector4f, 2>* Has = PagesOf.Find(Slot);
	return Has ? (*Has)[bMirrored ? 1 : 0] : FVector4f(0.f, 0.f, 1.f, 1.f);
}

FVector2f FSomaWetMapGpu::PlaceOn(const FVector4f& Page, const FIntPoint& Size, const FVector2f& UV)
{
	const FVector2f In(UV.X - FMath::FloorToFloat(UV.X), UV.Y - FMath::FloorToFloat(UV.Y));
	if (Page.Z > 0.999f && Page.W > 0.999f)
	{
		return In;
	}
	// (half a texel in from the edge of the page: the next one begins there)
	const FVector2f Half(0.5f / float(Size.X), 0.5f / float(Size.Y));
	return FVector2f(Page.X + FMath::Clamp(In.X * Page.Z, Half.X, Page.Z - Half.X), Page.Y + FMath::Clamp(In.Y * Page.W, Half.Y, Page.W - Half.Y));
}

bool FSomaWetMapGpu::Lay(const FSomaWetMapMesh& Mesh, float TexelCm, bool bPages)
{
	const TArray<FVector3f>& Rest = Mesh.Rest;
	const int32 Faces = Mesh.Triangles.Num() / 3;
	Vertices = Rest.Num();
	SlotsIn.Reset();
	PagesOf.Reset();
	if (Faces == 0 || Mesh.UV.Num() != Vertices || Mesh.Faces.Num() != Vertices || Mesh.SlotOf.Num() != Faces)
	{
		return false;
	}
	Corners = Mesh.Triangles;
	// (Which way round the triangles go, by the ways their corners face; how much of the mesh and of its texture each
	// material has. A triangle that lies outside the texture is where the texture, laid out again and again, has it.)
	FSomaWetLay Of(Mesh);
	Of.At.SetNumUninitialized(3 * Faces);
	Of.Way.SetNumZeroed(Faces);
	double Votes = 0.0, Skin = 0.0;
	TMap<int32, TStaticArray<FSomaWetPiece, 3>> Parts;
	for (int32 t = 0; t < Faces; ++t)
	{
		const FVector3f &A = Rest[Corners[3 * t]], &B = Rest[Corners[3 * t + 1]], &C = Rest[Corners[3 * t + 2]];
		const FVector3f Raw = (B - A) ^ (C - A);
		Votes += double(Raw | Mesh.Faces[Corners[3 * t]]);
		const FVector2f Middle = (Mesh.UV[Corners[3 * t]] + Mesh.UV[Corners[3 * t + 1]] + Mesh.UV[Corners[3 * t + 2]]) / 3.f;
		const FVector2f Off(FMath::FloorToFloat(Middle.X), FMath::FloorToFloat(Middle.Y));
		int32 Turned = 0;
		for (int32 k = 0; k < 3; ++k)
		{
			Of.At[3 * t + k] = Mesh.UV[Corners[3 * t + k]] - Off;
			Turned += Mesh.Mirrored.Num() == Vertices && Mesh.Mirrored[Corners[3 * t + k]] ? 1 : 0;
		}
		Of.Way[t] = Turned > 1 ? 1 : 0;
		const FVector2f U = Of.At[3 * t + 1] - Of.At[3 * t], V = Of.At[3 * t + 2] - Of.At[3 * t];
		TStaticArray<FSomaWetPiece, 3>& Its = Parts.FindOrAdd(Mesh.SlotOf[t]);
		for (const int32 k : { Of.Way[t], 2 })
		{
			Its[k].Skin += 0.5 * double(Raw.Size());
			Its[k].Said += 0.5 * double(FMath::Abs(U.X * V.Y - U.Y * V.X));
		}
		Skin += 0.5 * double(Raw.Size());
	}
	Side = Votes >= 0.0 ? 1.f : -1.f;
	TArray<FSomaWetPiece> Whole;
	for (TPair<int32, TStaticArray<FSomaWetPiece, 3>>& Each : Parts)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			Each.Value[k].Slot = Each.Key;
			Each.Value[k].Way = k < 2 ? k : INDEX_NONE;
		}
		Whole.Add(Each.Value[2]);
	}
	const auto MoreFirst = [](const FSomaWetPiece& A, const FSomaWetPiece& B) { return A.Skin > B.Skin; };
	Whole.StableSort(MoreFirst);
	// Which triangle each texel is on: the materials with the most of the mesh first, each on the first page where its place is free. The pages are as wide as their first piece asks for, and less where
	// the map would get too large with that.
	TArray<FSomaWetPage> Laid;
	TMap<int32, FIntPoint> PageIn;
	int32 Claimed = 0, Again = 0;
	bool bRoom = false;
	for (int32 Wider = SomaWetPageWidest; !bRoom && Wider >= 256; Wider /= 2)
	{
		Laid.Reset();
		PageIn.Reset();
		Across = FIntPoint::ZeroValue;
		Claimed = Again = 0;
		bRoom = true;
		TArray<FSomaWetPiece> Next = Whole;
		for (int32 p = 0; bRoom && p < Next.Num(); ++p)
		{
			const FSomaWetPiece Piece = Next[p];
			const TStaticArray<FSomaWetPiece, 3>& Its = Parts[Piece.Slot];
			// (a small part of the mesh gets no page of its own: a head's teeth are a twelfth of it, and 200 cm2)
			const bool bMuch = bPages && (Its[2].Skin > 0.1 * Skin || Its[2].Skin > 500.0);
			FSomaWetFit Fit;
			int32 To = INDEX_NONE;
			for (int32 g = 0; g < Laid.Num() && To == INDEX_NONE; ++g)
			{
				Of.Fits(Piece, Laid[g], Fit);
				To = Fit.Goes() ? g : INDEX_NONE;
			}
			const bool bFresh = To == INDEX_NONE && (Laid.Num() == 0 || bMuch);
			if (bFresh)
			{
				To = Laid.Emplace(FMath::Sqrt(Piece.Skin / FMath::Max(Piece.Said, 1.e-6)), TexelCm, Wider);
				Of.Fits(Piece, Laid[To], Fit);
			}
			const bool bApart = To != INDEX_NONE && bMuch && Piece.Way == INDEX_NONE && Its[0].Skin > 0.0 && Its[1].Skin > 0.0 && Fit.Again > Fit.Has.Num() / 20;
			if (bFresh && (bApart || !Fit.IsAny()))
			{
				Laid.Pop();
			}
			if (bApart)
			{
				const int32 First = Its[1].Skin > Its[0].Skin ? 1 : 0;
				Next.Insert(Its[1 - First], p + 1);
				Next.Insert(Its[First], p + 1);
			}
			if (To == INDEX_NONE || bApart || !Fit.IsAny())
			{
				continue;
			}
			if (bFresh)
			{
				Across = SomaWetPagesLie(Laid);
				bRoom = int64(Across.X) * int64(Across.Y) <= int64(SomaWetMapMost);
			}
			for (const FSomaWetFit::FTexel& Texel : Fit.Has)
			{
				Laid[To].On[Texel.Where] = Texel.On;
				Laid[To].Shares[Texel.Where] = Texel.Share;
			}
			Claimed += Fit.Has.Num();
			Again += Fit.Again;
			FIntPoint& In = PageIn.FindOrAdd(Piece.Slot, FIntPoint(To, To));
			(Piece.Way == 0 ? In.X : In.Y) = To;
		}
	}
	Pages = Laid.Num();
	Twice = float(Again) / float(FMath::Max(Claimed, 1));
	Wide = 0.f;
	for (const FSomaWetPage& Page : Laid)
	{
		Wide = FMath::Max(Wide, Page.Wide);
	}
	if (!bRoom || Claimed == 0 || Twice > 0.05f)
	{
		return false;
	}
	// The materials that show it, at whatever level of detail: most of their places are the map's.
	TMap<int32, FIntPoint> Agrees;
	for (const FSomaWetMapMesh::FPlace& Place : Mesh.Places)
	{
		const FIntPoint In = PageIn.FindRef(Place.Slot, FIntPoint::ZeroValue);
		const FSomaWetPage& Page = Laid[Place.bMirrored ? In.Y : In.X];
		const FVector2f Is(Place.UV.X - FMath::FloorToFloat(Place.UV.X), Place.UV.Y - FMath::FloorToFloat(Place.UV.Y));
		const int32 X = FMath::Clamp(FMath::FloorToInt32(Is.X * float(Page.Across)), 0, Page.Across - 1), Y = FMath::Clamp(FMath::FloorToInt32(Is.Y * float(Page.Across)), 0, Page.Across - 1);
		float Nearest = MAX_flt;
		for (int32 n = 0; n < 9; ++n)
		{
			const int32 I = X + n % 3 - 1, J = Y + n / 3 - 1;
			if (I >= 0 && J >= 0 && I < Page.Across && J < Page.Across && Page.On[J * Page.Across + I] != INDEX_NONE)
			{
				Nearest = FMath::Min(Nearest, FVector3f::Dist(Place.Rest, Of.PlaceAt(Page, J * Page.Across + I)));
			}
		}
		FIntPoint& Votes2 = Agrees.FindOrAdd(Place.Slot, FIntPoint::ZeroValue);
		Votes2.X += Page.IsNear(Nearest) ? 1 : 0;
		++Votes2.Y;
	}
	for (const TPair<int32, FIntPoint>& Each : Agrees)
	{
		if (10 * Each.Value.X < 8 * Each.Value.Y)
		{
			continue;
		}
		SlotsIn.Add(Each.Key);
		const FIntPoint In = PageIn.FindRef(Each.Key, FIntPoint::ZeroValue);
		TStaticArray<FVector4f, 2>& Is = PagesOf.Add(Each.Key);
		for (int32 k = 0; k < 2; ++k)
		{
			const FSomaWetPage& Page = Laid[In[k]];
			Is[k] = FVector4f(float(Page.From.X) / float(Across.X), float(Page.From.Y) / float(Across.Y), float(Page.Across) / float(Across.X), float(Page.Across) / float(Across.Y));
		}
	}
	SlotsIn.Sort();
	// By tiles of eight by eight.
	Texels.Reset();
	Tiles.Reset();
	TArray<float> Reach;
	for (FSomaWetPage& Page : Laid)
	{
		// Round the edges of its pieces a few texels more, each as the nearest place on the edge: what is drawn there reads across them.
		for (int32 Ring = 0; Ring < 3; ++Ring)
		{
			TArray<TPair<int32, int32>> Fresh;
			for (int32 y = 0; y < Page.Across; ++y)
			{
				for (int32 x = 0; x < Page.Across; ++x)
				{
					if (Page.On[y * Page.Across + x] != INDEX_NONE)
					{
						continue;
					}
					int32 From = INDEX_NONE;
					for (int32 n = 0; n < 9 && From == INDEX_NONE; ++n)
					{
						const int32 X = x + n % 3 - 1, Y = y + n / 3 - 1;
						From = X >= 0 && Y >= 0 && X < Page.Across && Y < Page.Across ? Page.On[Y * Page.Across + X] : INDEX_NONE;
					}
					if (From != INDEX_NONE)
					{
						Fresh.Emplace(y * Page.Across + x, From);
					}
				}
			}
			for (const TPair<int32, int32>& One : Fresh)
			{
				FVector2f Share = FVector2f::ZeroVector;
				Of.SharesAt(One.Value, FSomaWetLay::MidstOf(Page, One.Key), Share);
				Share = FVector2f(FMath::Clamp(Share.X, 0.f, 1.f), FMath::Clamp(Share.Y, 0.f, 1.f));
				if (const float Sum = Share.X + Share.Y; Sum > 1.f)
				{
					Share /= Sum;
				}
				Page.On[One.Key] = One.Value;
				Page.Shares[One.Key] = Share;
			}
		}
		for (int32 ty = 0; ty < Page.Across; ty += 8)
		{
			for (int32 tx = 0; tx < Page.Across; tx += 8)
			{
				TArray<int32, TInlineAllocator<64>> Has;
				FVector3f Middle = FVector3f::ZeroVector;
				for (int32 n = 0; n < 64; ++n)
				{
					const int32 Texel = (ty + n / 8) * Page.Across + tx + n % 8;
					if (Page.On[Texel] != INDEX_NONE)
					{
						Has.Add(Texel);
						Middle += Of.PlaceAt(Page, Texel);
					}
				}
				if (Has.Num() == 0)
				{
					continue;
				}
				Middle /= float(Has.Num());
				int32 Midst = 0;
				for (int32 n = 1; n < Has.Num(); ++n)
				{
					Midst = FVector3f::DistSquared(Of.PlaceAt(Page, Has[n]), Middle) < FVector3f::DistSquared(Of.PlaceAt(Page, Has[Midst]), Middle) ? n : Midst;
				}
				float Furthest = 0.f;
				const uint32 First = uint32(Texels.Num() / 3);
				for (const int32 Texel : Has)
				{
					Furthest = FMath::Max(Furthest, FVector3f::Dist(Of.PlaceAt(Page, Texel), Of.PlaceAt(Page, Has[Midst])));
					Texels.Add(uint32(Page.From.X + Texel % Page.Across) | (uint32(Page.From.Y + Texel / Page.Across) << 16));
					Texels.Add(uint32(3 * Page.On[Texel]));
					Texels.Add(uint32(FMath::RoundToInt32(Page.Shares[Texel].X * 65535.f)) | (uint32(FMath::RoundToInt32(Page.Shares[Texel].Y * 65535.f)) << 16));
				}
				// (skin stretches: a quarter more than as it stands at rest)
				Reach.Add(1.25f * Furthest);
				Tiles.Emplace(First, uint32(Has.Num()), First + uint32(Midst), BitCast<uint32>(1.25f * Furthest));
			}
		}
	}
	// (a tile whose texels lie on two pieces of the map that are far apart on the mesh reaches from the one to the other:
	// those few are looked at in every frame, and the rest go by how far most reach)
	Reach.Sort();
	TileReaches = Reach.Num() > 0 ? FMath::Clamp(Reach[int32(0.95 * double(Reach.Num() - 1))], 0.5f, 6.f) : 1.f;
	return true;
}

/** What every pass over a map has: the lay of it, what it has at each texel, and its texture. */
struct FSomaWetMapGpu::FPass
{
	FRDGBuilder& GraphBuilder;
	FSomaWetMapGpu& Mine;
	FSomaWetMapParameters By;
	FRDGBufferRef KeptBuffer = nullptr;
	FRDGTextureRef Map = nullptr;

	FRDGBufferRef There(TRefCountPtr<FRDGPooledBuffer>& Buffer, const TCHAR* Name, uint32 Each, int32 Num, const void* From)
	{
		if (Buffer.IsValid())
		{
			return GraphBuilder.RegisterExternalBuffer(Buffer);
		}
		FRDGBufferRef Fresh = GraphBuilder.CreateBuffer(From ? SomaLiquidBuffers::Uploaded(Each, Num) : SomaLiquidBuffers::Written(Each, Num), Name);
		if (From)
		{
			GraphBuilder.QueueBufferUpload(Fresh, From, uint64(Each) * uint64(Num), ERDGInitialDataFlags::NoCopy);
		}
		else
		{
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Fresh), 0u);
		}
		Buffer = GraphBuilder.ConvertToExternalBuffer(Fresh);
		return Fresh;
	}

	/** (what it is given has to be there still when the graph is run) */
	FRDGBufferSRVRef Given(const TCHAR* Name, uint32 Each, int32 Num, const void* From)
	{
		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Uploaded(Each, Num), Name);
		GraphBuilder.QueueBufferUpload(Buffer, From, uint64(Each) * uint64(Num), ERDGInitialDataFlags::NoCopy);
		return GraphBuilder.CreateSRV(Buffer);
	}

	FPass(FRDGBuilder& InGraphBuilder, FSomaWetMapGpu& InMine, FRHITexture* Texture)
		: GraphBuilder(InGraphBuilder), Mine(InMine)
	{
		FMemory::Memzero(By);
		By.Texels = GraphBuilder.CreateSRV(There(Mine.TexelsThere, TEXT("SomaWetMap.Texels"), 4, Mine.Texels.Num(), Mine.Texels.GetData()));
		By.Tiles = GraphBuilder.CreateSRV(There(Mine.TilesThere, TEXT("SomaWetMap.Tiles"), 16, Mine.Tiles.Num(), Mine.Tiles.GetData()));
		By.NumTiles = uint32(Mine.Tiles.Num());
		By.Corners = GraphBuilder.CreateSRV(There(Mine.CornersThere, TEXT("SomaWetMap.Corners"), 4, Mine.Corners.Num(), Mine.Corners.GetData()));
		By.Side = Mine.Side;
		By.GroupsAcross = 1024;
		KeptBuffer = There(Mine.KeptThere, TEXT("SomaWetMap.Kept"), 4, Mine.Texels.Num() / 3, nullptr);
		Map = RegisterExternalTexture(GraphBuilder, Texture, TEXT("SomaWetMap"));
	}

	FSomaWetMapParameters* Writes()
	{
		FSomaWetMapParameters* Pass = GraphBuilder.AllocParameters<FSomaWetMapParameters>(&By);
		Pass->Kept = GraphBuilder.CreateUAV(KeptBuffer);
		Pass->Map = GraphBuilder.CreateUAV(Map);
		return Pass;
	}

	FIntVector EveryTile() const
	{
		return FIntVector(1024, FMath::DivideAndRoundUp(Mine.Tiles.Num(), 1024), 1);
	}

	void Done()
	{
		GraphBuilder.SetTextureAccessFinal(Map, ERHIAccess::SRVMask);
		GraphBuilder.Execute();
	}
};

void FSomaWetMapGpu::MakesReady(TFunction<FRHITexture*()>&& Target)
{
	check(IsInGameThread());
	if (Texels.Num() == 0)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(SomaWetMapReady)([Mine = AsShared(), Target = MoveTemp(Target)](FRHICommandListImmediate& RHICmdList)
	{
		if (FRHITexture* const Texture = Target())
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaWetMapReady"));
			FPass Of(GraphBuilder, *Mine, Texture);
			Of.Done();
		}
	});
}

void FSomaWetMapGpu::Paint(TFunction<FRHITexture*()>&& Target, UE::Tasks::TTask<TArray<FVector3f>>&& Places, const TSharedRef<const FSomaWetFeet, ESPMode::ThreadSafe>& Feet, const FUintVector2& ChannelOf, bool bTurned,
	const TSharedPtr<FSomaThickCoatGpu, ESPMode::ThreadSafe>& Coat, const FVector4f& Thick)
{
	check(IsInGameThread());
	if (Texels.Num() == 0 || Feet->SortedAt.Num() == 0)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(SomaWetMapPaint)([Mine = AsShared(), Target = MoveTemp(Target), Coming = MoveTemp(Places), Feet, ChannelOf, bTurned, Coat, Thick](FRHICommandListImmediate& RHICmdList) mutable
	{
		FRHITexture* const Texture = Target();
		const TArray<FVector3f>& Places = Coming.GetResult();
		if (!Texture || Places.Num() != Mine->Vertices)
		{
			return;
		}
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaWetMap"));
		FPass Of(GraphBuilder, *Mine, Texture);
		const int32 NumTiles = Mine->Tiles.Num();
		FSomaWetMapParameters& By = Of.By;
		By.Places = Of.Given(TEXT("SomaWetMap.Places"), 4, 3 * Places.Num(), Places.GetData());
		By.FeetAt = Of.Given(TEXT("SomaWetMap.FeetAt"), 16, Feet->SortedAt.Num(), Feet->SortedAt.GetData());
		By.FeetFaces = Of.Given(TEXT("SomaWetMap.FeetFaces"), 16, Feet->SortedFaces.Num(), Feet->SortedFaces.GetData());
		By.FeetStart = Of.Given(TEXT("SomaWetMap.FeetStart"), 4, Feet->Start.Num(), Feet->Start.GetData());
		By.FeetMask = uint32(Feet->Start.Num() - 2);
		By.Radius = Feet->Radius;
		By.WideBits = Of.Given(TEXT("SomaWetMap.WideBits"), 4, Feet->WideBits.Num(), Feet->WideBits.GetData());
		By.WideMask = uint32(Feet->WideBits.Num() * 32 - 1);
		By.WideCell = Feet->WideCell;
		By.ChannelOf = ChannelOf;
		By.Side = bTurned ? -Mine->Side : Mine->Side;
		FRDGBufferRef Active = GraphBuilder.CreateBuffer(SomaLiquidBuffers::Written(4, NumTiles), TEXT("SomaWetMap.Active"));
		FRDGBufferRef Args = GraphBuilder.CreateBuffer(SomaLiquidBuffers::WorkedOn(FRDGBufferDesc::CreateIndirectDesc(4, 4)), TEXT("SomaWetMap.Args"));
		static const uint32 NoArgs[4] = { 0, 1, 1, 0 };
		GraphBuilder.QueueBufferUpload(Args, NoArgs, sizeof(NoArgs), ERDGInitialDataFlags::NoCopy);
		FGlobalShaderMap* const Shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);
		{
			FSomaWetMapParameters* Pass = GraphBuilder.AllocParameters<FSomaWetMapParameters>(&By);
			Pass->Active = GraphBuilder.CreateUAV(Active);
			Pass->ActiveArgs = GraphBuilder.CreateUAV(Args, PF_R32_UINT);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaWetTiles"), TShaderMapRef<FSomaWetTilesCS>(Shaders), Pass, FComputeShaderUtils::GetGroupCount(NumTiles, 64));
		}
		{
			FSomaWetMapParameters* Pass = Of.Writes();
			Pass->ActiveRead = GraphBuilder.CreateSRV(Active);
			Pass->Args = Args;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaWetPaint"), TShaderMapRef<FSomaWetPaintCS>(Shaders), Pass, Args, 0);
		}
		if (Coat.IsValid() && Coat->TouchedThere.IsValid())
		{
			const FSomaThickCoatLay& Lay = Coat->GetLay();
			const int32 NumCells = Lay.At.Num(), Groups = FMath::DivideAndRoundUp(NumCells, 64);
			FSomaWetMapParameters* Pass = GraphBuilder.AllocParameters<FSomaWetMapParameters>(&By);
			Pass->CellOn = GraphBuilder.CreateSRV(Of.There(Coat->OnThere, TEXT("SomaThickCoat.On"), 4, Lay.On.Num(), Lay.On.GetData()));
			Pass->NumCells = uint32(NumCells);
			Pass->Thick = Thick;
			Pass->Touched = GraphBuilder.CreateUAV(GraphBuilder.RegisterExternalBuffer(Coat->TouchedThere));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaWetTouch"), TShaderMapRef<FSomaWetTouchCS>(Shaders), Pass, Groups <= 1024 ? FIntVector(Groups, 1, 1) : FIntVector(1024, FMath::DivideAndRoundUp(Groups, 1024), 1));
		}
		Of.Done();
	});
}

void FSomaWetMapGpu::PaintVertices(TFunction<FRHITexture*()>&& Target, TArray<float>&& HowWet, uint32 Channel, uint32 Bares)
{
	check(IsInGameThread());
	if (Texels.Num() == 0 || HowWet.Num() != Vertices)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(SomaWetMapPaintVertices)([Mine = AsShared(), Target = MoveTemp(Target), HowWet = MoveTemp(HowWet), Channel, Bares](FRHICommandListImmediate& RHICmdList)
	{
		if (FRHITexture* const Texture = Target())
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaWetMapVertices"));
			FPass Of(GraphBuilder, *Mine, Texture);
			Of.By.HowWet = Of.Given(TEXT("SomaWetMap.HowWet"), 4, HowWet.Num(), HowWet.GetData());
			Of.By.Channel = Channel;
			Of.By.Bares = Bares;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaWetVertices"), TShaderMapRef<FSomaWetVerticesCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Of.Writes(), Of.EveryTile());
			Of.Done();
		}
	});
}

void FSomaWetMapGpu::Dries(TFunction<FRHITexture*()>&& Target, const FUintVector4& Less)
{
	check(IsInGameThread());
	ENQUEUE_RENDER_COMMAND(SomaWetMapDries)([Mine = AsShared(), Target = MoveTemp(Target), Less](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* const Texture = Mine->KeptThere.IsValid() ? Target() : nullptr;
		if (Texture)
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaWetMapDries"));
			FPass Of(GraphBuilder, *Mine, Texture);
			Of.By.Less = Less;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaWetDry"), TShaderMapRef<FSomaWetDryCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Of.Writes(), Of.EveryTile());
			Of.Done();
		}
	});
}

void FSomaWetMapGpu::TakesOver(TFunction<FRHITexture*()>&& Target, TFunction<FRHITexture*()>&& From)
{
	check(IsInGameThread());
	if (Texels.Num() == 0)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(SomaWetMapTakesOver)([Mine = AsShared(), Target = MoveTemp(Target), From = MoveTemp(From)](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* const Texture = Target();
		FRHITexture* const Is = From();
		if (Texture && Is && Is->GetDesc().Extent == Texture->GetDesc().Extent)
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaWetMapTakesOver"));
			FPass Of(GraphBuilder, *Mine, Texture);
			Of.By.Copied = RegisterExternalTexture(GraphBuilder, Is, TEXT("SomaWetMap.Copied"));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SomaWetTake"), TShaderMapRef<FSomaWetTakeCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), Of.Writes(), Of.EveryTile());
			GraphBuilder.SetTextureAccessFinal(Of.By.Copied, ERHIAccess::SRVMask);
			Of.Done();
		}
	});
}

void FSomaWetMapGpu::Copies(TFunction<FRHITexture*()>&& From, TFunction<FRHITexture*()>&& To)
{
	check(IsInGameThread());
	ENQUEUE_RENDER_COMMAND(SomaWetMapCopies)([From = MoveTemp(From), To = MoveTemp(To)](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* const Has = From();
		FRHITexture* const Gets = To();
		if (Has && Gets && Has->GetDesc().Extent == Gets->GetDesc().Extent && Has->GetFormat() == Gets->GetFormat())
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("SomaWetMapCopies"));
			const FRDGTextureRef Is = RegisterExternalTexture(GraphBuilder, Has, TEXT("SomaWetMap")), Made = RegisterExternalTexture(GraphBuilder, Gets, TEXT("SomaWetMap.Copy"));
			AddCopyTexturePass(GraphBuilder, Is, Made);
			GraphBuilder.SetTextureAccessFinal(Is, ERHIAccess::SRVMask);
			GraphBuilder.SetTextureAccessFinal(Made, ERHIAccess::SRVMask);
			GraphBuilder.Execute();
		}
	});
}
