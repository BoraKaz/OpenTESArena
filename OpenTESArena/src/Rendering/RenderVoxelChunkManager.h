#pragma once

#include <array>
#include <optional>
#include <vector>

#include "RenderDrawCall.h"
#include "RenderMaterialUtils.h"
#include "RenderShaderUtils.h"
#include "RenderTextureAtlas.h"
#include "RenderVoxelChunk.h"
#include "../Voxels/VoxelChasmDefinition.h"
#include "../World/SpecializedChunkManager.h"

#include "components/utilities/Buffer.h"
#include "components/utilities/FlatMap.h"
#include "components/utilities/Span.h"

class Renderer;
class TextureManager;
class VoxelChunkManager;
class VoxelFaceCombineChunkManager;
class VoxelFrustumCullingChunkManager;

struct RenderCamera;
struct RenderDrawCommandList;
struct VoxelFaceCombineChunk;
struct VoxelFrustumCullingChunk;

struct RenderVoxelLoadedTexture
{
	TextureAsset textureAsset;
	ScopedObjectTextureRef objectTextureRef; // Full texture for doors, diagonals, and faces that still wrap in 0-1.

	// Shared atlas texture when this voxel texture was packed. -1 when it was not.
	ObjectTextureID atlasTextureID;
	RenderTextureAtlasEntry atlasEntry;

	void init(const TextureAsset &textureAsset, ScopedObjectTextureRef &&objectTextureRef);
};

// Chasm walls are multi-textured. They use the chasm animation and a separate wall texture.
// The draw call and fragment shader need two textures in order to support chasm wall rendering.
struct RenderVoxelLoadedChasmFloorTexture
{
	VoxelChasmAnimationType animType;

	uint8_t paletteIndex;
	std::vector<TextureAsset> textureAssets; // All frames packed vertically into object texture ref.

	ScopedObjectTextureRef objectTextureRef;

	RenderVoxelLoadedChasmFloorTexture();

	void initColor(uint8_t paletteIndex, ScopedObjectTextureRef &&objectTextureRef);
	void initTextured(std::vector<TextureAsset> &&textureAssets, ScopedObjectTextureRef &&objectTextureRef);
};

struct RenderVoxelLoadedChasmTextureKey
{
	VoxelChasmDefID chasmDefID;
	int chasmFloorListIndex;
	int chasmWallIndex; // Points into voxel textures.

	void init(VoxelChasmDefID chasmDefID, int chasmFloorListIndex, int chasmWallIndex);
};

class RenderVoxelChunkManager final : public SpecializedChunkManager<RenderVoxelChunk>
{
private:
	// Shared by all lava chasm draw calls.
	RenderMaterialInstanceID lavaChasmMaterialInstID;

	std::vector<RenderVoxelLoadedTexture> textures; // Includes chasm walls.
	std::vector<RenderTextureAtlas> textureAtlases;
	std::vector<RenderVoxelLoadedChasmFloorTexture> chasmFloorTextures;
	std::vector<RenderVoxelLoadedChasmTextureKey> chasmTextureKeys; // Points into floor lists and wall textures.

	std::vector<RenderMaterial> materials;

	// All accumulated draw calls from scene components each frame. This is sent to the renderer.
	std::vector<RenderDrawCall> drawCallsCache;

	ObjectTextureID getTextureID(const TextureAsset &textureAsset) const;
	ObjectTextureID getChasmFloorTextureID(VoxelChasmDefID chasmDefID) const;
	ObjectTextureID getChasmWallTextureID(VoxelChasmDefID chasmDefID) const;

	void loadChunkTextures(const VoxelChunk &voxelChunk, const VoxelChunkManager &voxelChunkManager, TextureManager &textureManager, Renderer &renderer);
	void loadChunkNonCombinedVoxelMeshBuffers(RenderVoxelChunk &renderChunk, const VoxelChunk &voxelChunk, double ceilingScale, Renderer &renderer);

	void rebuildChunkCombinedFaceBatches(RenderVoxelChunk &renderChunk, const WorldDouble3 &floatingOriginPoint, const VoxelChunk &voxelChunk,
		const VoxelFaceCombineChunk &faceCombineChunk, const VoxelChunkManager &voxelChunkManager, double ceilingScale, Renderer &renderer);
	void updateChunkDiagonalVoxelDrawCalls(RenderVoxelChunk &renderChunk, Span<const VoxelInt3> dirtyVoxelPositions, const WorldDouble3 &floatingOriginPoint,
		const VoxelChunk &voxelChunk, const VoxelChunkManager &voxelChunkManager, double ceilingScale, Renderer &renderer);
	void updateChunkDoorVoxelDrawCalls(RenderVoxelChunk &renderChunk, Span<const VoxelInt3> dirtyVoxelPositions, const WorldDouble3 &floatingOriginPoint,
		const VoxelChunk &voxelChunk, const VoxelChunkManager &voxelChunkManager, double ceilingScale, Renderer &renderer);

	void clearChunkNonCombinedVoxelDrawCalls(RenderVoxelChunk &renderChunk, Span<const VoxelInt3> dirtyVoxelPositions, Renderer &renderer);
	void clearTextureAtlases();

	void rebuildDrawCallsList(const VoxelFrustumCullingChunkManager &voxelFrustumCullingChunkManager);
public:
	RenderVoxelChunkManager();

	void init(Renderer &renderer);
	void shutdown(Renderer &renderer);

	void populateCommandList(RenderDrawCommandList &commandList) const;

	// Chunk allocating/freeing update function, called before voxel resources are updated.
	void updateActiveChunks(Span<const ChunkInt2> newChunkPositions, Span<const ChunkInt2> freedChunkPositions,
		const VoxelChunkManager &voxelChunkManager, Renderer &renderer);

	void update(Span<const ChunkInt2> activeChunkPositions, Span<const ChunkInt2> newChunkPositions,
		double ceilingScale, double chasmAnimPercent, const WorldDouble3 &floatingOriginPoint, bool isFloatingOriginChanged,
		const VoxelChunkManager &voxelChunkManager, const VoxelFaceCombineChunkManager &voxelFaceCombineChunkManager,
		const VoxelFrustumCullingChunkManager &voxelFrustumCullingChunkManager, TextureManager &textureManager, Renderer &renderer);

	// End of frame clean-up.
	void endFrame();

	// Clears all allocated rendering resources.
	void unloadScene(Renderer &renderer);
};
