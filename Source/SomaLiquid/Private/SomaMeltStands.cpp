#include "SomaMeltStands.h"

#include "Engine/TextureRenderTarget2D.h"
#include "Math/Float16Color.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "Tasks/Task.h"
#include "TextureResource.h"

/** It counts as higher or lower only where the two photographs then agree so much better than if it were not: a plain wall has nothing on it to go by. */
static constexpr double SomaMeltStandsBetter = 0.7;

FSomaMeltStands::FSomaMeltStands() = default;
FSomaMeltStands::~FSomaMeltStands() = default;

float FSomaMeltStands::Works(TConstArrayView<FVector3f> Straight, TConstArrayView<FVector3f> Aslant, TConstArrayView<float> Far, int32 Points, float Half, float Off, float Most)
{
	const int32 All = Points * Points;
	if (Points < 8 || Straight.Num() != All || Aslant.Num() != All || Far.Num() != All || Half <= 0.f)
	{
		return 0.f;
	}
	// Where each point of the one aslant lies as its distance says: how far to the right, and how far up.
	struct FSeen
	{
		float Right;
		float Up;
		FVector3f Colour;
	};
	TArray<FSeen> Seen;
	const int32 Each = FMath::Max(Points / 96, 1);
	Seen.Reserve((Points / Each) * (Points / Each));
	for (int32 y = Each / 2; y < Points; y += Each)
	{
		for (int32 x = Each / 2; x < Points; x += Each)
		{
			const int32 At = y * Points + x;
			const float Up = (1.f - 2.f * (float(y) + 0.5f) / float(Points)) * Half, Near = Off - Far[At];
			// (what is further off than the thing reaches is nothing of it)
			if (!FMath::IsFinite(Far[At]) || Far[At] <= 0.f || Far[At] > 2.f * Off)
			{
				continue;
			}
			Seen.Add({ (2.f * (float(x) + 0.5f) / float(Points) - 1.f) * Half, (Near + Up) * UE_INV_SQRT_2, Aslant[At] });
		}
	}
	// How far the colours of the two are from each other, on the average, if it is so much higher.
	const auto Differs = [&](float High)
	{
		double Sum = 0.0;
		int32 Of = 0;
		for (const FSeen& One : Seen)
		{
			const float X = (0.5f + 0.5f * One.Right / Half) * float(Points) - 0.5f, Y = (0.5f - 0.5f * (One.Up + High) / Half) * float(Points) - 0.5f;
			const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
			if (X0 < 0 || Y0 < 0 || X0 + 1 >= Points || Y0 + 1 >= Points)
			{
				continue;
			}
			const FVector3f* Row = &Straight[Y0 * Points + X0];
			const FVector3f Is = FMath::BiLerp(Row[0], Row[1], Row[Points], Row[Points + 1], X - float(X0), Y - float(Y0)) - One.Colour;
			Sum += double(FMath::Abs(Is.X) + FMath::Abs(Is.Y) + FMath::Abs(Is.Z));
			++Of;
		}
		// (where hardly any of the two is seen in both, that says nothing)
		return Of > Seen.Num() / 3 ? Sum / double(Of) : UE_BIG_NUMBER;
	};
	const float Step = FMath::Max(0.5f * Half / float(Points), 0.05f);
	const int32 Steps = FMath::CeilToInt32(Most / Step);
	TArray<double> Found;
	for (int32 n = -Steps; n <= Steps; ++n)
	{
		Found.Add(Differs(Step * float(n)));
	}
	int32 Best = Steps;
	for (int32 n = 0; n < Found.Num(); ++n)
	{
		Best = Found[n] < Found[Best] ? n : Best;
	}
	if (Seen.Num() < 64 || Found[Best] >= SomaMeltStandsBetter * Found[Steps])
	{
		return 0.f;
	}
	float High = Step * float(Best - Steps);
	if (Best > 0 && Best + 1 < Found.Num())
	{
		// (between two steps: the lowest place of the bow through the three)
		const double A = Found[Best - 1], B = Found[Best], C = Found[Best + 1], Bows = A - 2.0 * B + C;
		High += Bows > UE_DOUBLE_SMALL_NUMBER && A < UE_BIG_NUMBER && C < UE_BIG_NUMBER ? Step * float(FMath::Clamp(0.5 * (A - C) / Bows, -0.5, 0.5)) : 0.f;
	}
	return High;
}

void FSomaMeltStands::Asks(UTextureRenderTarget2D* const (&Sheets)[3])
{
	const FTextureRenderTargetResource* From[3] = {};
	for (int32 k = 0; k < 3; ++k)
	{
		From[k] = Sheets[k] ? Sheets[k]->GameThread_GetRenderTargetResource() : nullptr;
		if (!From[k])
		{
			Is = EIs::Known;
			return;
		}
	}
	Is = EIs::Asked;
	ENQUEUE_RENDER_COMMAND(SomaMeltStandsAsks)([Self = AsShared(), A = From[0], B = From[1], C = From[2]](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList);
		const FTextureRenderTargetResource* const Of[3] = { A, B, C };
		for (int32 k = 0; k < 3; ++k)
		{
			Self->Back[k] = MakeUnique<FRHIGPUTextureReadback>(TEXT("SomaMeltStands"));
			AddEnqueueCopyPass(GraphBuilder, Self->Back[k].Get(), RegisterExternalTexture(GraphBuilder, Of[k]->GetRenderTargetTexture(), TEXT("SomaMeltStands")));
		}
		GraphBuilder.Execute();
	});
}

bool FSomaMeltStands::Looks()
{
	if (Is.load() == EIs::Asked)
	{
		ENQUEUE_RENDER_COMMAND(SomaMeltStandsLooks)([Self = AsShared()](FRHICommandListImmediate& RHICmdList)
		{
			if (Self->Is.load() != EIs::Asked || !Self->Back[0] || !Self->Back[0]->IsReady() || !Self->Back[1]->IsReady() || !Self->Back[2]->IsReady())
			{
				return;
			}
			const int32 Points = Self->Points;
			TArray<FVector3f> Colours[2];
			TArray<float> Far;
			bool bCame = true;
			for (int32 k = 0; k < 3; ++k)
			{
				int32 Wide = 0, High = 0;
				const void* From = Self->Back[k]->Lock(Wide, &High);
				if (From && Wide >= Points && High >= Points)
				{
					if (k < 2)
					{
						Colours[k].SetNumUninitialized(Points * Points);
						for (int32 n = 0; n < Points * Points; ++n)
						{
							const FFloat16Color& Texel = static_cast<const FFloat16Color*>(From)[(n / Points) * Wide + n % Points];
							Colours[k][n] = FVector3f(Texel.R.GetFloat(), Texel.G.GetFloat(), Texel.B.GetFloat());
						}
					}
					else
					{
						Far.SetNumUninitialized(Points * Points);
						for (int32 y = 0; y < Points; ++y)
						{
							FMemory::Memcpy(&Far[y * Points], static_cast<const float*>(From) + y * Wide, Points * sizeof(float));
						}
					}
				}
				else
				{
					bCame = false;
				}
				if (From)
				{
					Self->Back[k]->Unlock();
				}
			}
			for (TUniquePtr<FRHIGPUTextureReadback>& Each : Self->Back)
			{
				Each.Reset();
			}
			if (!bCame)
			{
				Self->Is = EIs::Known;
				return;
			}
			Self->Is = EIs::Worked;
			UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self, One = MoveTemp(Colours[0]), Other = MoveTemp(Colours[1]), Far = MoveTemp(Far)]()
			{
				Self->High = Works(One, Other, Far, Self->Points, Self->Half, Self->Off, Self->Most);
				Self->Is = EIs::Known;
			}, UE::Tasks::ETaskPriority::BackgroundNormal);
		});
	}
	return Is.load() == EIs::Known || Is.load() == EIs::Nothing;
}
