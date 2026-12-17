#pragma once

#include <unordered_map>
#include <vector>

#include "RenderDrawCall.h"
#include "RenderMeshInstance.h"
#include "RenderMeshUtils.h"
#include "RenderShaderUtils.h"
#include "../Math/Matrix4.h"
#include "../Voxels/VoxelChunk.h"
#include "../Voxels/VoxelDoorUtils.h"
#include "../Voxels/VoxelUtils.h"
#include "../World/Chunk.h"

class Renderer;

// Several combined faces that share a material, drawn with one mesh in chunk space.
struct RenderVoxelCombinedFaceBatch
{
	VoxelInt3 min, max; // Inclusive bounds for frustum culling.
	VertexPositionBufferID positionBufferID;
	VertexAttributeBufferID normalBufferID;
	VertexAttributeBufferID texCoordBufferID;
	IndexBufferID indexBufferID;
	RenderDrawCall drawCall;

	RenderVoxelCombinedFaceBatch();

	void freeBuffers(Renderer &renderer);
};

struct RenderVoxelNonCombinedDrawCallEntry
{
	VoxelInt3 voxel;
	UniformBufferID transformBufferID; // One model matrix.
	// @todo transform index allocated from transform heap
	RenderDrawCall drawCall;

	RenderVoxelNonCombinedDrawCallEntry();
};

struct RenderVoxelDoorDrawCallsEntry
{
	VoxelInt3 voxel;
	ArenaDoorType doorType;
	int doorFaceIndices[VoxelDoorUtils::FACE_COUNT];
	UniformBufferID transformBufferID; // Four model matrices, one per face.
	// @todo 4 transform indices allocated from transform heap (don't have to be sequential)
	RenderDrawCall drawCalls[VoxelDoorUtils::FACE_COUNT];
	int drawCallCount;

	RenderVoxelDoorDrawCallsEntry();
};

struct RenderVoxelMaterialInstanceEntry
{
	VoxelInt3 voxel;
	RenderMaterialInstanceID materialInstID; // Allocated for whatever temporary effect is occurring (fading animation, door animation).

	RenderVoxelMaterialInstanceEntry();
};

struct RenderVoxelChunk final : public Chunk
{
	static constexpr RenderMeshInstID AIR_MESH_INST_ID = 0;

	std::vector<RenderMeshInstance> meshInsts;
	std::unordered_map<VoxelShapeDefID, RenderMeshInstID> meshInstMappings;

	// Combined faces grouped by material so an atlas texture is one draw call instead of one per face.
	std::vector<RenderVoxelCombinedFaceBatch> combinedFaceBatches;
	int combinedFaceTransformIndex; // Chunk-origin matrix shared by combinedFaceBatches.
	double combinedFaceCeilingScale; // Ceiling scale baked into combinedFaceBatches. Negative if unset.
	bool combinedFaceBatchesDirty;

	std::vector<RenderVoxelNonCombinedDrawCallEntry> nonCombinedDrawCallEntries; // One draw call + transform per non-combined voxel. Owned by this chunk.
	std::vector<RenderVoxelDoorDrawCallsEntry> doorDrawCallsEntries; // Draw calls + transforms for door voxel. Owned by this chunk.
	
	RenderTransformHeap transformHeap;

	std::vector<RenderVoxelMaterialInstanceEntry> doorMaterialInstEntries;
	std::vector<RenderVoxelMaterialInstanceEntry> fadeMaterialInstEntries;

	void init(const ChunkInt2 &position, int height);
	RenderMeshInstID addMeshInst(RenderMeshInstance &&meshInst);
	void freeDoorMaterial(SNInt x, int y, WEInt z, Renderer &renderer);
	void freeFadeMaterial(SNInt x, int y, WEInt z, Renderer &renderer);
	void freeBuffers(Renderer &renderer);
	void clear();
};
