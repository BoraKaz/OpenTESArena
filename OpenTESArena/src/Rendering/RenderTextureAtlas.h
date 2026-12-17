#pragma once

#include "RenderTextureUtils.h"

class Renderer;
class TextureBuilder;

// Sub-rectangle of a voxel texture inside a shared atlas.
struct RenderTextureAtlasEntry
{
	int x;
	int y;
	int width;
	int height;

	RenderTextureAtlasEntry();

	bool isValid() const;
	void clear();
};

// One object texture that stores many 8-bit voxel textures. Combined faces that sample a
// sub-rectangle can share this texture and therefore the same material.
class RenderTextureAtlas
{
private:
	ScopedObjectTextureRef textureRef;
	int penX;
	int penY;
	int rowHeight;
public:
	static constexpr int WIDTH = 2048;
	static constexpr int HEIGHT = WIDTH;

	RenderTextureAtlas();

	bool isValid() const;
	ObjectTextureID getTextureID() const;

	bool init(Renderer &renderer);
	bool tryAdd(const TextureBuilder &textureBuilder, RenderTextureAtlasEntry *outEntry);
	void free();
};
