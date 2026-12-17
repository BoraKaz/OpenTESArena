#include <algorithm>

#include "Renderer.h"
#include "RenderTextureAtlas.h"
#include "../Assets/TextureBuilder.h"

#include "components/debug/Debug.h"

RenderTextureAtlasEntry::RenderTextureAtlasEntry()
{
	this->clear();
}

bool RenderTextureAtlasEntry::isValid() const
{
	return (this->width > 0) && (this->height > 0);
}

void RenderTextureAtlasEntry::clear()
{
	this->x = 0;
	this->y = 0;
	this->width = 0;
	this->height = 0;
}

RenderTextureAtlas::RenderTextureAtlas()
{
	this->penX = 0;
	this->penY = 0;
	this->rowHeight = 0;
}

bool RenderTextureAtlas::isValid() const
{
	return this->textureRef.get() >= 0;
}

ObjectTextureID RenderTextureAtlas::getTextureID() const
{
	return this->textureRef.get();
}

bool RenderTextureAtlas::init(Renderer &renderer)
{
	DebugAssert(!this->isValid());

	const ObjectTextureID textureID = renderer.createObjectTexture(RenderTextureAtlas::WIDTH, RenderTextureAtlas::HEIGHT, 1);
	if (textureID < 0)
	{
		DebugLogErrorFormat("Couldn't create %dx%d voxel texture atlas.", RenderTextureAtlas::WIDTH, RenderTextureAtlas::HEIGHT);
		return false;
	}

	this->textureRef.init(textureID, renderer);

	LockedTexture lockedTexture = this->textureRef.lockTexels();
	if (!lockedTexture.isValid())
	{
		DebugLogError("Couldn't lock voxel texture atlas for clearing.");
		this->textureRef.destroy();
		return false;
	}

	lockedTexture.getTexels8().fill(0);
	this->textureRef.unlockTexels();

	this->penX = 0;
	this->penY = 0;
	this->rowHeight = 0;
	return true;
}

bool RenderTextureAtlas::tryAdd(const TextureBuilder &textureBuilder, RenderTextureAtlasEntry *outEntry)
{
	DebugAssert(outEntry != nullptr);

	if (!this->isValid())
	{
		return false;
	}

	if (textureBuilder.bytesPerTexel != 1)
	{
		return false;
	}

	const int width = textureBuilder.width;
	const int height = textureBuilder.height;
	if ((width <= 0) || (height <= 0) || (width > RenderTextureAtlas::WIDTH) || (height > RenderTextureAtlas::HEIGHT))
	{
		return false;
	}

	int dstX = this->penX;
	int dstY = this->penY;
	int nextRowHeight = this->rowHeight;
	if ((dstX + width) > RenderTextureAtlas::WIDTH)
	{
		dstX = 0;
		dstY += nextRowHeight;
		nextRowHeight = 0;
	}

	if ((dstY + height) > RenderTextureAtlas::HEIGHT)
	{
		return false;
	}

	LockedTexture lockedTexture = this->textureRef.lockTexels();
	if (!lockedTexture.isValid())
	{
		DebugLogErrorFormat("Couldn't lock voxel texture atlas to add a %dx%d texture.", width, height);
		return false;
	}

	Span2D<uint8_t> dstTexels = lockedTexture.getTexels8();
	const Span2D<const uint8_t> srcTexels = textureBuilder.getTexels8();
	DebugAssert(srcTexels.getWidth() == width);
	DebugAssert(srcTexels.getHeight() == height);

	for (int y = 0; y < height; y++)
	{
		for (int x = 0; x < width; x++)
		{
			dstTexels.set(dstX + x, dstY + y, srcTexels.get(x, y));
		}
	}

	this->textureRef.unlockTexels();

	outEntry->x = dstX;
	outEntry->y = dstY;
	outEntry->width = width;
	outEntry->height = height;

	this->penX = dstX + width;
	this->penY = dstY;
	if (height > nextRowHeight)
	{
		nextRowHeight = height;
	}

	this->rowHeight = nextRowHeight;
	return true;
}

void RenderTextureAtlas::free()
{
	this->textureRef.destroy();
	this->penX = 0;
	this->penY = 0;
	this->rowHeight = 0;
}
