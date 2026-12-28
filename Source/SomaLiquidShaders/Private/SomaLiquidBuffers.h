#pragma once

#include "RenderGraphResources.h"

/**
 * Buffers of the liquid, of one kind for what the game uploads, of another for what shaders write, and of a third for what is uploaded and then written over.
 *
 * The render graph's pool hands out a buffer again in the same frame, to whoever asks for one of that kind and size. With Vulkan and with Metal the engine puts the first upload into a buffer before everything else that the frame has asked of the graphics chip. So a buffer that a shader read or
 * wrote earlier in the frame, and that is then uploaded into for the first time, has the wrong content for one of the two: the second of two coats that began in one frame had zeros in place of its cells, and was not to be seen. The pool can't mix what isn't of one kind.
 */
namespace SomaLiquidBuffers
{
	/** What the game uploads. Shaders only read it. */
	inline FRDGBufferDesc Uploaded(uint32 Each, int32 Num)
	{
		return FRDGBufferDesc::CreateStructuredUploadDesc(Each, uint32(FMath::Max(Num, 1)));
	}

	/** What shaders write. SourceCopy tells this kind from FRDGBufferDesc::CreateStructuredDesc, which others upload into as well: the engine's own CreateStructuredBuffer, for example. */
	inline FRDGBufferDesc Written(uint32 Each, int32 Num)
	{
		FRDGBufferDesc Is = FRDGBufferDesc::CreateStructuredDesc(Each, uint32(FMath::Max(Num, 1)));
		Is.Usage |= EBufferUsageFlags::SourceCopy;
		return Is;
	}

	/**
	 * What the game uploads and shaders then write over: Is, marked as a third kind. Every one of these is uploaded into in each frame that it is used in, before a shader writes it, so the pool can hand it on to another of
	 * its own kind, but not one that somebody else's shaders have written in this frame. (The flag only tells it from others: it speaks of several graphics chips at once, and even there only of what outlives the graph.)
	 */
	inline FRDGBufferDesc WorkedOn(FRDGBufferDesc Is)
	{
		Is.Usage |= EBufferUsageFlags::MultiGPUGraphIgnore;
		return Is;
	}
}
