#include "SomaMeltTone.h"

#include "Engine/TextureRenderTarget2D.h"
#include "Math/Float16Color.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "TextureResource.h"

/** Of the smaller sizes of a photograph the largest that is no longer or wider than so many points. */
static constexpr int32 SomaMeltTonePoints = 32;

FSomaMeltTone::FSomaMeltTone() = default;
FSomaMeltTone::~FSomaMeltTone() = default;

bool FSomaMeltTone::Works(TConstArrayView<FVector3f> Colours, TConstArrayView<float> Much, FVector3f& OutTone)
{
	FVector3d Sum = FVector3d::ZeroVector;
	double Of = 0.0;
	for (int32 n = 0; n < Colours.Num(); ++n)
	{
		if (Colours[n].ContainsNaN())
		{
			continue;
		}
		Sum += FVector3d(Colours[n]);
		Of += Much.IsValidIndex(n) ? double(FMath::Clamp(Much[n], 0.f, 1.f)) : Colours[n].GetMax() > 0.f ? 1.0 : 0.0;
	}
	if (Of < 1.0e-3)
	{
		return false;
	}
	OutTone = FVector3f(Sum / Of).ComponentMin(FVector3f(1.f)).ComponentMax(FVector3f(0.f));
	return true;
}

void FSomaMeltTone::Asks(UTextureRenderTarget2D* Colour, UTextureRenderTarget2D* Rest)
{
	const FTextureRenderTargetResource* One = Colour ? Colour->GameThread_GetRenderTargetResource() : nullptr;
	const FTextureRenderTargetResource* Other = Rest ? Rest->GameThread_GetRenderTargetResource() : nullptr;
	if (!One)
	{
		Is = EIs::Known;
		return;
	}
	Is = EIs::Asked;
	ENQUEUE_RENDER_COMMAND(SomaMeltToneAsks)([Self = AsShared(), One, Other](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList);
		const FTextureRenderTargetResource* const Of[2] = { One, Other };
		for (int32 k = 0; k < 2; ++k)
		{
			if (!Of[k])
			{
				continue;
			}
			const FRDGTextureRef From = RegisterExternalTexture(GraphBuilder, Of[k]->GetRenderTargetTexture(), TEXT("SomaMeltTone"));
			const FIntPoint Whole = From->Desc.Extent;
			int32 Smaller = 0;
			while (Smaller + 1 < int32(From->Desc.NumMips) && FMath::Max(Whole.X, Whole.Y) >> Smaller > SomaMeltTonePoints)
			{
				++Smaller;
			}
			Self->Sizes[k] = FIntPoint(FMath::Max(Whole.X >> Smaller, 1), FMath::Max(Whole.Y >> Smaller, 1));
			Self->bEight[k] = From->Desc.Format == PF_B8G8R8A8;
			const FRDGTextureRef Small = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Self->Sizes[k], From->Desc.Format, FClearValueBinding::None, TexCreate_ShaderResource | (From->Desc.Flags & TexCreate_SRGB)), TEXT("SomaMeltToneSmall"));
			FRHICopyTextureInfo What;
			What.Size = FIntVector(Self->Sizes[k].X, Self->Sizes[k].Y, 1);
			What.SourceMipIndex = uint32(Smaller);
			AddCopyTexturePass(GraphBuilder, From, Small, What);
			Self->Back[k] = MakeUnique<FRHIGPUTextureReadback>(TEXT("SomaMeltTone"));
			AddEnqueueCopyPass(GraphBuilder, Self->Back[k].Get(), Small);
		}
		GraphBuilder.Execute();
	});
}

bool FSomaMeltTone::Looks()
{
	if (Is.load() == EIs::Asked)
	{
		ENQUEUE_RENDER_COMMAND(SomaMeltToneLooks)([Self = AsShared()](FRHICommandListImmediate& RHICmdList)
		{
			if (Self->Is.load() != EIs::Asked || !Self->Back[0] || !Self->Back[0]->IsReady() || (Self->Back[1] && !Self->Back[1]->IsReady()))
			{
				return;
			}
			TArray<FVector3f> Colours;
			TArray<float> Much;
			for (int32 k = 0; k < 2; ++k)
			{
				int32 Wide = 0, High = 0;
				const FIntPoint Its = Self->Sizes[k];
				const void* From = Self->Back[k] ? Self->Back[k]->Lock(Wide, &High) : nullptr;
				if (!From)
				{
					continue;
				}
				for (int32 n = 0; n < Its.X * Its.Y && Wide >= Its.X && High >= Its.Y; ++n)
				{
					const int32 At = (n / Its.X) * Wide + n % Its.X;
					const FColor* const Fewer = Self->bEight[k] ? static_cast<const FColor*>(From) + At : nullptr;
					const FLinearColor Texel = !Fewer ? FLinearColor(static_cast<const FFloat16Color*>(From)[At]) : k == 0 ? FLinearColor::FromSRGBColor(*Fewer) : Fewer->ReinterpretAsLinear();
					if (k == 0)
					{
						Colours.Add(FVector3f(Texel.R, Texel.G, Texel.B));
					}
					else
					{
						Much.Add(Texel.A);
					}
				}
				Self->Back[k]->Unlock();
			}
			for (TUniquePtr<FRHIGPUTextureReadback>& Each : Self->Back)
			{
				Each.Reset();
			}
			Self->bAny = Works(Colours, Much.Num() == Colours.Num() ? TConstArrayView<float>(Much) : TConstArrayView<float>(), Self->Tone);
			Self->Is = EIs::Known;
		});
	}
	return Is.load() == EIs::Known || Is.load() == EIs::Nothing;
}

bool FSomaMeltTone::Get(FLinearColor& OutTone) const
{
	if (Is.load() != EIs::Known || !bAny)
	{
		return false;
	}
	OutTone = FLinearColor(Tone.X, Tone.Y, Tone.Z);
	return true;
}
