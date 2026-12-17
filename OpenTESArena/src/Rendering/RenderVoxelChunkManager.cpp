#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>

#include "RenderDrawCommand.h"
#include "RenderVoxelChunkManager.h"
#include "Renderer.h"
#include "RendererUtils.h"
#include "../Assets/TextureBuilder.h"
#include "../Assets/TextureManager.h"
#include "../Math/Constants.h"
#include "../Voxels/VoxelChunkManager.h"
#include "../Voxels/VoxelDoorUtils.h"
#include "../Voxels/VoxelFaceCombineChunkManager.h"
#include "../Voxels/VoxelFrustumCullingChunk.h"
#include "../Voxels/VoxelFrustumCullingChunkManager.h"

#include "components/debug/Debug.h"
#include "components/utilities/StaticVector.h"

namespace
{
	struct DrawCallTransformInitInfo
	{
		UniformBufferID id;
		int index;
	};

	struct DrawCallMeshInitInfo
	{
		VertexPositionBufferID positionBufferID;
		UniformBufferID normalBufferID;
		UniformBufferID texCoordBufferID;
		IndexBufferID indexBufferID;
	};

	struct DrawCallTextureInitInfo
	{
		ObjectTextureID id0, id1;
	};

	struct DrawCallShadingInitInfo
	{
		VertexShaderType vertexShaderType;
		FragmentShaderType fragmentShaderType;
		double texCoordAnimPercent;
	};

	struct DrawCallLightingInitInfo
	{
		RenderLightingType type;
		double meshLightPercent;
	};

	// SoftwareRenderer vertex-shades at most 1024 triangles and clips into a 4096-triangle buffer.
	// Stay under that so one atlased batch cannot overflow the software path.
	constexpr int MAX_COMBINED_FACE_BATCH_QUADS = 128;

	bool IsZeroTexCoord(double value)
	{
		return std::abs(value) <= Constants::Epsilon;
	}

	bool IsOneTexCoord(double value)
	{
		return std::abs(value - 1.0) <= Constants::Epsilon;
	}

	Double3 BilerpDouble3(const Double3 &c00, const Double3 &c10, const Double3 &c11, const Double3 &c01, double u, double v)
	{
		const Double3 edge0 = (c00 * (1.0 - u)) + (c10 * u);
		const Double3 edge1 = (c01 * (1.0 - u)) + (c11 * u);
		return (edge0 * (1.0 - v)) + (edge1 * v);
	}

	void WriteAtlasTexCoord(double sourceU, double sourceV, const RenderTextureAtlasEntry &atlasEntry, double *outU, double *outV)
	{
		const double u0 = static_cast<double>(atlasEntry.x) / static_cast<double>(RenderTextureAtlas::WIDTH);
		const double v0 = static_cast<double>(atlasEntry.y) / static_cast<double>(RenderTextureAtlas::HEIGHT);
		const double uSpan = static_cast<double>(atlasEntry.width) / static_cast<double>(RenderTextureAtlas::WIDTH);
		const double vSpan = static_cast<double>(atlasEntry.height) / static_cast<double>(RenderTextureAtlas::HEIGHT);
		*outU = u0 + (sourceU * uSpan * Constants::JustBelowOne);
		*outV = v0 + (sourceV * vSpan * Constants::JustBelowOne);
	}

	// Packs an 8-bit voxel texture into the current atlas, allocating another atlas when the current one is full.
	void TryAddTextureToAtlas(const TextureBuilder &textureBuilder, std::vector<RenderTextureAtlas> &textureAtlases, Renderer &renderer,
		RenderVoxelLoadedTexture *loadedTexture)
	{
		if (textureBuilder.bytesPerTexel != 1)
		{
			return;
		}

		const int width = textureBuilder.width;
		const int height = textureBuilder.height;
		if ((width <= 0) || (height <= 0) || (width > RenderTextureAtlas::WIDTH) || (height > RenderTextureAtlas::HEIGHT))
		{
			return;
		}

		RenderTextureAtlasEntry atlasEntry;
		if (!textureAtlases.empty())
		{
			RenderTextureAtlas &atlas = textureAtlases.back();
			if (atlas.tryAdd(textureBuilder, &atlasEntry))
			{
				loadedTexture->atlasTextureID = atlas.getTextureID();
				loadedTexture->atlasEntry = atlasEntry;
				return;
			}
		}

		RenderTextureAtlas newAtlas;
		if (!newAtlas.init(renderer))
		{
			return;
		}

		if (!newAtlas.tryAdd(textureBuilder, &atlasEntry))
		{
			newAtlas.free();
			return;
		}

		loadedTexture->atlasTextureID = newAtlas.getTextureID();
		loadedTexture->atlasEntry = atlasEntry;
		textureAtlases.emplace_back(std::move(newAtlas));
	}

	// Loads the given voxel definition's textures into the voxel textures list if they haven't been loaded yet.
	void LoadVoxelDefTextures(const VoxelTextureDefinition &voxelTextureDef, std::vector<RenderVoxelLoadedTexture> &textures,
		std::vector<RenderTextureAtlas> &textureAtlases, TextureManager &textureManager, Renderer &renderer)
	{
		for (int i = 0; i < voxelTextureDef.textureCount; i++)
		{
			const TextureAsset &textureAsset = voxelTextureDef.getTextureAsset(i);
			const auto cacheIter = std::find_if(textures.begin(), textures.end(),
				[&textureAsset](const RenderVoxelLoadedTexture &loadedTexture)
			{
				return loadedTexture.textureAsset == textureAsset;
			});

			if (cacheIter == textures.end())
			{
				const TextureBuilderID textureBuilderID = textureManager.getTextureBuilderID(textureAsset);
				if (textureBuilderID < 0)
				{
					DebugLogWarningFormat("Couldn't load voxel texture \"%s\".", textureAsset.filename.c_str());
					continue;
				}

				const TextureBuilder &textureBuilder = textureManager.getTextureBuilderHandle(textureBuilderID);
				const ObjectTextureID textureID = renderer.createObjectTexture(textureBuilder.width, textureBuilder.height, textureBuilder.bytesPerTexel);
				if (textureID < 0)
				{
					DebugLogWarningFormat("Couldn't create voxel texture \"%s\".", textureAsset.filename.c_str());
					continue;
				}

				if (!renderer.populateObjectTexture(textureID, textureBuilder.bytes))
				{
					DebugLogWarningFormat("Couldn't populate voxel texture \"%s\".", textureAsset.filename.c_str());
				}

				ScopedObjectTextureRef voxelTextureRef(textureID, renderer);
				RenderVoxelLoadedTexture newTexture;
				newTexture.init(textureAsset, std::move(voxelTextureRef));
				TryAddTextureToAtlas(textureBuilder, textureAtlases, renderer, &newTexture);
				textures.emplace_back(std::move(newTexture));
			}
		}
	}

	bool LoadedChasmFloorComparer(const RenderVoxelLoadedChasmFloorTexture &textureList, const VoxelChasmDefinition &chasmDef)
	{
		if (textureList.animType != chasmDef.animType)
		{
			return false;
		}

		if (textureList.animType == VoxelChasmAnimationType::SolidColor)
		{
			return textureList.paletteIndex == chasmDef.solidColor.paletteIndex;
		}
		else if (textureList.animType == VoxelChasmAnimationType::Animated)
		{
			const int textureAssetCount = static_cast<int>(textureList.textureAssets.size());
			const VoxelChasmAnimated &chasmDefAnimated = chasmDef.animated;

			if (textureAssetCount != chasmDefAnimated.textureAssets.getCount())
			{
				return false;
			}

			for (int i = 0; i < textureAssetCount; i++)
			{
				if (textureList.textureAssets[i] != chasmDefAnimated.textureAssets.get(i))
				{
					return false;
				}
			}

			return true;
		}
		else
		{
			DebugUnhandledReturnMsg(bool, std::to_string(static_cast<int>(textureList.animType)));
		}
	}

	void LoadChasmDefTextures(VoxelChasmDefID chasmDefID, const VoxelChunkManager &voxelChunkManager,
		Span<const RenderVoxelLoadedTexture> textures, std::vector<RenderVoxelLoadedChasmFloorTexture> &chasmFloorTextures,
		std::vector<RenderVoxelLoadedChasmTextureKey> &chasmTextureKeys, TextureManager &textureManager, Renderer &renderer)
	{
		const VoxelChasmDefinition &chasmDef = voxelChunkManager.getChasmDef(chasmDefID);

		// Check if this chasm already has a mapping (i.e. have we seen this chunk before?).
		const auto keyIter = std::find_if(chasmTextureKeys.begin(), chasmTextureKeys.end(),
			[chasmDefID](const RenderVoxelLoadedChasmTextureKey &loadedKey)
		{
			return loadedKey.chasmDefID == chasmDefID;
		});

		if (keyIter != chasmTextureKeys.end())
		{
			return;
		}

		// Check if any loaded chasm floors reference the same asset(s).
		const auto chasmFloorIter = std::find_if(chasmFloorTextures.begin(), chasmFloorTextures.end(),
			[&chasmDef](const RenderVoxelLoadedChasmFloorTexture &textureList)
		{
			return LoadedChasmFloorComparer(textureList, chasmDef);
		});

		int chasmFloorListIndex = -1;
		if (chasmFloorIter != chasmFloorTextures.end())
		{
			chasmFloorListIndex = static_cast<int>(std::distance(chasmFloorTextures.begin(), chasmFloorIter));
		}
		else
		{
			// Load the required textures and add a key for them.
			RenderVoxelLoadedChasmFloorTexture newFloorTexture;
			if (chasmDef.animType == VoxelChasmAnimationType::SolidColor)
			{
				// Dry chasms are a single color, no texture asset.
				const ObjectTextureID dryChasmTextureID = renderer.createObjectTexture(1, 1, 1);
				if (dryChasmTextureID < 0)
				{
					DebugLogWarning("Couldn't create dry chasm texture.");
					return;
				}

				ScopedObjectTextureRef dryChasmTextureRef(dryChasmTextureID, renderer);
				const uint8_t paletteIndex = chasmDef.solidColor.paletteIndex;
				Span<const uint8_t> srcTexel(&paletteIndex, 1);
				if (!renderer.populateObjectTexture8Bit(dryChasmTextureID, srcTexel))
				{
					DebugLogWarning("Couldn't populate dry chasm texture for writing.");
					return;
				}

				newFloorTexture.initColor(paletteIndex, std::move(dryChasmTextureRef));
				chasmFloorTextures.emplace_back(std::move(newFloorTexture));
			}
			else if (chasmDef.animType == VoxelChasmAnimationType::Animated)
			{
				const TextureAsset &firstFrameTextureAsset = chasmDef.animated.textureAssets[0];
				const TextureBuilderID firstFrameTextureBuilderID = textureManager.getTextureBuilderID(firstFrameTextureAsset);
				if (firstFrameTextureBuilderID < 0)
				{
					DebugLogWarning("Couldn't load first frame of chasm texture \"" + firstFrameTextureAsset.filename + "\".");
					return;
				}

				const TextureBuilder &firstFrameTextureBuilder = textureManager.getTextureBuilderHandle(firstFrameTextureBuilderID);
				int newObjectTextureWidth = firstFrameTextureBuilder.width;
				int newObjectTextureHeight = firstFrameTextureBuilder.height * chasmDef.animated.textureAssets.getCount();

				constexpr int bytesPerTexel = 1;
				DebugAssert(firstFrameTextureBuilder.bytesPerTexel == bytesPerTexel);

				const ObjectTextureID chasmTextureID = renderer.createObjectTexture(newObjectTextureWidth, newObjectTextureHeight, bytesPerTexel);
				if (chasmTextureID < 0)
				{
					DebugLogWarningFormat("Couldn't create chasm texture sheet %s %dx%d.", firstFrameTextureAsset.filename.c_str(), newObjectTextureWidth, newObjectTextureHeight);
					return;
				}

				ScopedObjectTextureRef newObjectTextureRef(chasmTextureID, renderer);
				LockedTexture lockedTexture = renderer.lockObjectTexture(chasmTextureID);
				if (!lockedTexture.isValid())
				{
					DebugLogWarningFormat("Couldn't lock chasm texture %s for writing.", firstFrameTextureAsset.filename.c_str());
					return;
				}

				std::vector<TextureAsset> newTextureAssets;
				int newObjectTextureCurrentY = 0;
				for (const TextureAsset &textureAsset : chasmDef.animated.textureAssets)
				{
					const TextureBuilderID textureBuilderID = textureManager.getTextureBuilderID(textureAsset);
					if (textureBuilderID < 0)
					{
						DebugLogWarning("Couldn't load chasm texture builder \"" + textureAsset.filename + "\".");
						continue;
					}

					const TextureBuilder &textureBuilder = textureManager.getTextureBuilderHandle(textureBuilderID);
					Span2D<const uint8_t> textureBuilderTexels = textureBuilder.getTexels8();
					const int dstByteOffset = (newObjectTextureCurrentY * newObjectTextureWidth) * bytesPerTexel;
					uint8_t *dstTexels = lockedTexture.getTexels8().begin();
					std::copy(textureBuilderTexels.begin(), textureBuilderTexels.end(), dstTexels + dstByteOffset);
					newObjectTextureCurrentY += firstFrameTextureBuilder.height;

					newTextureAssets.emplace_back(textureAsset);
				}

				renderer.unlockObjectTexture(chasmTextureID);

				newFloorTexture.initTextured(std::move(newTextureAssets), std::move(newObjectTextureRef));
				chasmFloorTextures.emplace_back(std::move(newFloorTexture));
			}
			else
			{
				DebugNotImplementedMsg(std::to_string(static_cast<int>(chasmDef.animType)));
			}

			chasmFloorListIndex = static_cast<int>(chasmFloorTextures.size()) - 1;
		}

		// The chasm wall (if any) should already be loaded as a voxel texture during map gen.
		// @todo: support chasm walls adding to the voxel textures list (i.e. for destroyed voxels; the list would have to be non-const)
		const auto chasmWallIter = std::find_if(textures.begin(), textures.end(),
			[&chasmDef](const RenderVoxelLoadedTexture &texture)
		{
			return texture.textureAsset == chasmDef.wallTextureAsset;
		});

		DebugAssert(chasmWallIter != textures.end());
		const int chasmWallIndex = static_cast<int>(std::distance(textures.begin(), chasmWallIter));

		DebugAssert(chasmFloorListIndex >= 0);
		DebugAssert(chasmWallIndex >= 0);

		RenderVoxelLoadedChasmTextureKey key;
		key.init(chasmDefID, chasmFloorListIndex, chasmWallIndex);
		chasmTextureKeys.emplace_back(std::move(key));
	}

	WorldDouble3 MakeVoxelMeshPosition(ChunkInt2 chunkPos, VoxelInt3 voxel, double ceilingScale)
	{
		const WorldInt3 worldVoxel = VoxelUtils::chunkVoxelToWorldVoxel(chunkPos, voxel);
		return WorldDouble3(
			static_cast<SNDouble>(worldVoxel.x),
			static_cast<double>(worldVoxel.y) * ceilingScale,
			static_cast<WEDouble>(worldVoxel.z));
	}

	Matrix4d MakeDoorFaceModelMatrix(ArenaDoorType doorType, int doorFaceIndex, WorldDouble3 meshPosition, WorldDouble3 floatingOriginPoint,
		double ceilingScale, double animPercent)
	{
		const Radians faceBaseRadians = VoxelDoorUtils::BaseAngles[doorFaceIndex];
		const Double3 hingeOffset = VoxelDoorUtils::SwingingHingeOffsets[doorFaceIndex];
		const Double3 hingePosition = (meshPosition - floatingOriginPoint) + hingeOffset;

		Matrix4d translationMatrix;
		Matrix4d rotationMatrix;
		Matrix4d scaleMatrix;
		switch (doorType)
		{
		case ArenaDoorType::Swinging:
		{
			const Radians rotationRadians = VoxelDoorUtils::getSwingingRotationRadians(faceBaseRadians, animPercent);
			translationMatrix = Matrix4d::translation(hingePosition.x, hingePosition.y, hingePosition.z);
			rotationMatrix = Matrix4d::yRotation(rotationRadians);
			scaleMatrix = Matrix4d::identity();
			break;
		}
		case ArenaDoorType::Sliding:
		{
			const double uMin = VoxelDoorUtils::getAnimatedTexCoordPercent(animPercent);
			const double scaleAmount = VoxelDoorUtils::getAnimatedScaleAmount(uMin);
			translationMatrix = Matrix4d::translation(hingePosition.x, hingePosition.y, hingePosition.z);
			rotationMatrix = Matrix4d::yRotation(faceBaseRadians);
			scaleMatrix = Matrix4d::scale(1.0, 1.0, scaleAmount);
			break;
		}
		case ArenaDoorType::Raising:
		{
			const double vMin = VoxelDoorUtils::getAnimatedTexCoordPercent(animPercent);
			const double scaleAmount = VoxelDoorUtils::getAnimatedScaleAmount(vMin);
			const Double3 preScaleTranslation(0.0, -ceilingScale, 0.0);
			translationMatrix = Matrix4d::translation(hingePosition.x, hingePosition.y, hingePosition.z);
			rotationMatrix = Matrix4d::yRotation(faceBaseRadians);
			scaleMatrix = Matrix4d::translation(-preScaleTranslation.x, -preScaleTranslation.y, -preScaleTranslation.z) *
				Matrix4d::scale(1.0, scaleAmount, 1.0) *
				Matrix4d::translation(preScaleTranslation.x, preScaleTranslation.y, preScaleTranslation.z);
			break;
		}
		default:
			DebugNotImplementedMsg(std::to_string(static_cast<int>(doorType)));
			break;
		}

		return translationMatrix * (rotationMatrix * scaleMatrix);
	}

	void WriteChunkCombinedFaceTransform(RenderVoxelChunk &renderChunk, const ChunkInt2 &chunkPos, const WorldDouble3 &floatingOriginPoint, double ceilingScale)
	{
		if (renderChunk.combinedFaceTransformIndex < 0)
		{
			return;
		}

		const WorldDouble3 chunkOrigin = MakeVoxelMeshPosition(chunkPos, VoxelInt3::Zero, ceilingScale);
		const WorldDouble3 floatingChunkOrigin = chunkOrigin - floatingOriginPoint;
		Matrix4d &modelMatrix = renderChunk.transformHeap.pool.values[renderChunk.combinedFaceTransformIndex];
		modelMatrix = Matrix4d::translation(floatingChunkOrigin.x, floatingChunkOrigin.y, floatingChunkOrigin.z);
	}

	struct CombinedFaceBatchWrite
	{
		RenderMaterialID materialID;
		RenderMaterialInstanceID materialInstID;
		VoxelInt3 minVoxel;
		VoxelInt3 maxVoxel;
		int quadCount;
		std::vector<double> positions;
		std::vector<double> normals;
		std::vector<double> texCoords;
		std::vector<int32_t> indices;

		CombinedFaceBatchWrite()
		{
			this->materialID = -1;
			this->materialInstID = -1;
			this->quadCount = 0;
		}
	};

	int FindCombinedFaceBatchIndex(const std::vector<CombinedFaceBatchWrite> &batches, RenderMaterialID materialID, RenderMaterialInstanceID materialInstID)
	{
		for (int i = 0; i < static_cast<int>(batches.size()); i++)
		{
			const CombinedFaceBatchWrite &batch = batches[i];
			if ((batch.materialID == materialID) && (batch.materialInstID == materialInstID) && (batch.quadCount < MAX_COMBINED_FACE_BATCH_QUADS))
			{
				return i;
			}
		}

		return -1;
	}

	void ExpandBatchBounds(CombinedFaceBatchWrite &batch, const VoxelInt3 &faceMin, const VoxelInt3 &faceMax)
	{
		if (batch.quadCount == 0)
		{
			batch.minVoxel = faceMin;
			batch.maxVoxel = faceMax;
			return;
		}

		batch.minVoxel.x = std::min(batch.minVoxel.x, faceMin.x);
		batch.minVoxel.y = std::min(batch.minVoxel.y, faceMin.y);
		batch.minVoxel.z = std::min(batch.minVoxel.z, faceMin.z);
		batch.maxVoxel.x = std::max(batch.maxVoxel.x, faceMax.x);
		batch.maxVoxel.y = std::max(batch.maxVoxel.y, faceMax.y);
		batch.maxVoxel.z = std::max(batch.maxVoxel.z, faceMax.z);
	}

	void AppendCombinedFaceQuad(CombinedFaceBatchWrite &batch, const Double3 positions[MeshUtils::VERTICES_PER_QUAD], const Double3 normals[MeshUtils::VERTICES_PER_QUAD],
		const double texCoords[MeshUtils::VERTICES_PER_QUAD * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX], const VoxelInt3 &faceMin, const VoxelInt3 &faceMax)
	{
		ExpandBatchBounds(batch, faceMin, faceMax);

		const int baseVertex = batch.quadCount * MeshUtils::VERTICES_PER_QUAD;
		for (int vertexIndex = 0; vertexIndex < MeshUtils::VERTICES_PER_QUAD; vertexIndex++)
		{
			const Double3 &position = positions[vertexIndex];
			batch.positions.emplace_back(position.x);
			batch.positions.emplace_back(position.y);
			batch.positions.emplace_back(position.z);

			const Double3 &normal = normals[vertexIndex];
			batch.normals.emplace_back(normal.x);
			batch.normals.emplace_back(normal.y);
			batch.normals.emplace_back(normal.z);

			const int texCoordIndex = vertexIndex * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX;
			batch.texCoords.emplace_back(texCoords[texCoordIndex]);
			batch.texCoords.emplace_back(texCoords[texCoordIndex + 1]);
		}

		batch.indices.emplace_back(baseVertex);
		batch.indices.emplace_back(baseVertex + 1);
		batch.indices.emplace_back(baseVertex + 2);
		batch.indices.emplace_back(baseVertex + 2);
		batch.indices.emplace_back(baseVertex + 3);
		batch.indices.emplace_back(baseVertex);
		batch.quadCount++;
	}

	void AppendQuadToMaterialBatch(std::vector<CombinedFaceBatchWrite> &batches, RenderMaterialID materialID, RenderMaterialInstanceID materialInstID,
		const Double3 positions[MeshUtils::VERTICES_PER_QUAD], const Double3 normals[MeshUtils::VERTICES_PER_QUAD],
		const double texCoords[MeshUtils::VERTICES_PER_QUAD * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX], const VoxelInt3 &faceMin, const VoxelInt3 &faceMax)
	{
		int batchIndex = FindCombinedFaceBatchIndex(batches, materialID, materialInstID);
		if (batchIndex < 0)
		{
			CombinedFaceBatchWrite newBatch;
			newBatch.materialID = materialID;
			newBatch.materialInstID = materialInstID;
			batches.emplace_back(std::move(newBatch));
			batchIndex = static_cast<int>(batches.size()) - 1;
		}

		AppendCombinedFaceQuad(batches[batchIndex], positions, normals, texCoords, faceMin, faceMax);
	}
}

void RenderVoxelLoadedTexture::init(const TextureAsset &textureAsset, ScopedObjectTextureRef &&objectTextureRef)
{
	this->textureAsset = textureAsset;
	this->objectTextureRef = std::move(objectTextureRef);
	this->atlasTextureID = -1;
	this->atlasEntry.clear();
}

RenderVoxelLoadedChasmFloorTexture::RenderVoxelLoadedChasmFloorTexture()
{
	this->animType = static_cast<VoxelChasmAnimationType>(-1);
	this->paletteIndex = 0;
}

void RenderVoxelLoadedChasmFloorTexture::initColor(uint8_t paletteIndex, ScopedObjectTextureRef &&objectTextureRef)
{
	this->animType = VoxelChasmAnimationType::SolidColor;
	this->paletteIndex = paletteIndex;
	this->objectTextureRef = std::move(objectTextureRef);
}

void RenderVoxelLoadedChasmFloorTexture::initTextured(std::vector<TextureAsset> &&textureAssets, ScopedObjectTextureRef &&objectTextureRef)
{
	this->animType = VoxelChasmAnimationType::Animated;
	this->textureAssets = std::move(textureAssets);
	this->objectTextureRef = std::move(objectTextureRef);
}

void RenderVoxelLoadedChasmTextureKey::init(VoxelChasmDefID chasmDefID, int chasmFloorListIndex, int chasmWallIndex)
{
	this->chasmDefID = chasmDefID;
	this->chasmFloorListIndex = chasmFloorListIndex;
	this->chasmWallIndex = chasmWallIndex;
}

RenderVoxelMaterialInstanceEntry::RenderVoxelMaterialInstanceEntry()
{
	this->materialInstID = -1;
}

RenderVoxelChunkManager::RenderVoxelChunkManager()
{
	this->lavaChasmMaterialInstID = -1;
}

void RenderVoxelChunkManager::init(Renderer &renderer)
{
	this->lavaChasmMaterialInstID = renderer.createMaterialInstance();
	if (this->lavaChasmMaterialInstID < 0)
	{
		DebugLogError("Couldn't create lava chasm material instance.");
		return;
	}

	renderer.setMaterialInstanceMeshLightPercent(this->lavaChasmMaterialInstID, 1.0);
}

void RenderVoxelChunkManager::shutdown(Renderer &renderer)
{
	for (int i = static_cast<int>(this->activeChunks.size()) - 1; i >= 0; i--)
	{
		ChunkPtr &chunkPtr = this->activeChunks[i];
		chunkPtr->freeBuffers(renderer);
		this->recycleChunk(i);
	}

	if (this->lavaChasmMaterialInstID >= 0)
	{
		renderer.freeMaterialInstance(this->lavaChasmMaterialInstID);
		this->lavaChasmMaterialInstID = -1;
	}

	this->textures.clear();
	this->clearTextureAtlases();
	this->chasmFloorTextures.clear();
	this->chasmTextureKeys.clear();
	this->drawCallsCache.clear();
}

void RenderVoxelChunkManager::clearTextureAtlases()
{
	for (RenderTextureAtlas &atlas : this->textureAtlases)
	{
		atlas.free();
	}

	this->textureAtlases.clear();
}

ObjectTextureID RenderVoxelChunkManager::getTextureID(const TextureAsset &textureAsset) const
{
	const auto iter = std::find_if(this->textures.begin(), this->textures.end(),
		[&textureAsset](const RenderVoxelLoadedTexture &loadedTexture)
	{
		return loadedTexture.textureAsset == textureAsset;
	});

	DebugAssertMsg(iter != this->textures.end(), "No loaded voxel texture for \"" + textureAsset.filename + "\".");
	const ScopedObjectTextureRef &objectTextureRef = iter->objectTextureRef;
	return objectTextureRef.get();
}

ObjectTextureID RenderVoxelChunkManager::getChasmFloorTextureID(VoxelChasmDefID chasmDefID) const
{
	const auto keyIter = std::find_if(this->chasmTextureKeys.begin(), this->chasmTextureKeys.end(),
		[chasmDefID](const RenderVoxelLoadedChasmTextureKey &key)
	{
		return key.chasmDefID == chasmDefID;
	});

	DebugAssertMsg(keyIter != this->chasmTextureKeys.end(), "No chasm texture key for chasm def ID \"" + std::to_string(chasmDefID) + "\".");

	const int floorListIndex = keyIter->chasmFloorListIndex;
	DebugAssertIndex(this->chasmFloorTextures, floorListIndex);
	const RenderVoxelLoadedChasmFloorTexture &textureList = this->chasmFloorTextures[floorListIndex];
	const ScopedObjectTextureRef &objectTextureRef = textureList.objectTextureRef;
	return objectTextureRef.get();
}

ObjectTextureID RenderVoxelChunkManager::getChasmWallTextureID(VoxelChasmDefID chasmDefID) const
{
	const auto keyIter = std::find_if(this->chasmTextureKeys.begin(), this->chasmTextureKeys.end(),
		[chasmDefID](const RenderVoxelLoadedChasmTextureKey &key)
	{
		return key.chasmDefID == chasmDefID;
	});

	DebugAssertMsg(keyIter != this->chasmTextureKeys.end(), "No chasm texture key for chasm def ID \"" + std::to_string(chasmDefID) + "\".");

	const int wallIndex = keyIter->chasmWallIndex;
	const RenderVoxelLoadedTexture &voxelTexture = this->textures[wallIndex];
	const ScopedObjectTextureRef &objectTextureRef = voxelTexture.objectTextureRef;
	return objectTextureRef.get();
}

void RenderVoxelChunkManager::loadChunkTextures(const VoxelChunk &voxelChunk, const VoxelChunkManager &voxelChunkManager, TextureManager &textureManager, Renderer &renderer)
{
	for (const VoxelTextureDefinition &voxelTextureDef : voxelChunk.textureDefs)
	{
		LoadVoxelDefTextures(voxelTextureDef, this->textures, this->textureAtlases, textureManager, renderer);
	}

	for (int i = 0; i < voxelChunkManager.getChasmDefCount(); i++)
	{
		const VoxelChasmDefID chasmDefID = static_cast<VoxelChasmDefID>(i);
		LoadChasmDefTextures(chasmDefID, voxelChunkManager, this->textures, this->chasmFloorTextures, this->chasmTextureKeys, textureManager, renderer);
	}
}

void RenderVoxelChunkManager::loadChunkNonCombinedVoxelMeshBuffers(RenderVoxelChunk &renderChunk, const VoxelChunk &voxelChunk, double ceilingScale, Renderer &renderer)
{
	const ChunkInt2 chunkPos = voxelChunk.position;

	// Add render chunk voxel mesh instances and create mappings to them.
	Span<const VoxelShapeDefinition> shapeDefs = voxelChunk.shapeDefs;
	for (int shapeDefIndex = 0; shapeDefIndex < shapeDefs.getCount(); shapeDefIndex++)
	{
		const VoxelShapeDefID voxelShapeDefID = static_cast<VoxelShapeDefID>(shapeDefIndex);
		const VoxelShapeDefinition &voxelShapeDef = shapeDefs[voxelShapeDefID];
		if (voxelShapeDef.allowsAdjacentFaceCombining)
		{
			// Let combined face draw call generation create vertex buffers instead.
			continue;
		}

		const VoxelMeshDefinition &voxelMeshDef = voxelShapeDef.mesh;
		const bool isRenderMeshValid = !voxelMeshDef.isEmpty(); // Air has a shape for trigger voxels but no mesh
		if (!isRenderMeshValid)
		{
			continue;
		}

		RenderMeshInstance renderMeshInst;
		constexpr int positionComponentsPerVertex = MeshUtils::POSITION_COMPONENTS_PER_VERTEX;
		constexpr int normalComponentsPerVertex = MeshUtils::NORMAL_COMPONENTS_PER_VERTEX;
		constexpr int texCoordComponentsPerVertex = MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX;

		const int vertexCount = MeshUtils::getVertexCount(voxelMeshDef.rendererPositions, MeshUtils::POSITION_COMPONENTS_PER_VERTEX);
		renderMeshInst.positionBufferID = renderer.createVertexPositionBuffer(vertexCount, positionComponentsPerVertex);
		if (renderMeshInst.positionBufferID < 0)
		{
			DebugLogError("Couldn't create vertex position buffer for voxel shape def ID " + std::to_string(voxelShapeDefID) + " in chunk (" + chunkPos.toString() + ").");
			continue;
		}

		renderMeshInst.normalBufferID = renderer.createVertexAttributeBuffer(vertexCount, normalComponentsPerVertex);
		if (renderMeshInst.normalBufferID < 0)
		{
			DebugLogError("Couldn't create vertex normal attribute buffer for voxel shape def ID " + std::to_string(voxelShapeDefID) + " in chunk (" + chunkPos.toString() + ").");
			renderMeshInst.freeBuffers(renderer);
			continue;
		}

		renderMeshInst.texCoordBufferID = renderer.createVertexAttributeBuffer(vertexCount, texCoordComponentsPerVertex);
		if (renderMeshInst.texCoordBufferID < 0)
		{
			DebugLogError("Couldn't create vertex tex coord attribute buffer for voxel shape def ID " + std::to_string(voxelShapeDefID) + " in chunk (" + chunkPos.toString() + ").");
			renderMeshInst.freeBuffers(renderer);
			continue;
		}

		// Populate renderer mesh geometry and indices from this voxel definition.
		renderer.populateVertexPositionBuffer(renderMeshInst.positionBufferID, voxelMeshDef.rendererPositions);
		renderer.populateVertexAttributeBuffer(renderMeshInst.normalBufferID, voxelMeshDef.rendererNormals);
		renderer.populateVertexAttributeBuffer(renderMeshInst.texCoordBufferID, voxelMeshDef.rendererTexCoords);

		// No longer supporting index buffer per face in one voxel -- this is just for doors and diagonals now which select one index buffer.
		DebugAssert(voxelMeshDef.indicesListCount >= 1);
		Span<const int32_t> indices = voxelMeshDef.indicesLists[0];
		const int indexCount = indices.getCount();

		renderMeshInst.indexBufferID = renderer.createIndexBuffer(indexCount);
		if (renderMeshInst.indexBufferID < 0)
		{
			DebugLogErrorFormat("Couldn't create index buffer for voxel shape def ID %d in chunk (%s).", voxelShapeDefID, voxelChunk.position.toString().c_str());
			renderMeshInst.freeBuffers(renderer);
			continue;
		}

		renderer.populateIndexBuffer(renderMeshInst.indexBufferID, indices);

		const RenderMeshInstID renderMeshInstID = renderChunk.addMeshInst(std::move(renderMeshInst));
		renderChunk.meshInstMappings.emplace(voxelShapeDefID, renderMeshInstID);
	}
}

void RenderVoxelChunkManager::rebuildChunkCombinedFaceBatches(RenderVoxelChunk &renderChunk, const WorldDouble3 &floatingOriginPoint,
	const VoxelChunk &voxelChunk, const VoxelFaceCombineChunk &faceCombineChunk, const VoxelChunkManager &voxelChunkManager,
	double ceilingScale, Renderer &renderer)
{
	const ChunkInt2 chunkPos = renderChunk.position;

	for (RenderVoxelCombinedFaceBatch &batch : renderChunk.combinedFaceBatches)
	{
		batch.freeBuffers(renderer);
	}

	renderChunk.combinedFaceBatches.clear();

	std::vector<CombinedFaceBatchWrite> batchWrites;
	const KeyValuePool<VoxelFaceCombineResultID, VoxelFaceCombineResult> &combinedFacesPool = faceCombineChunk.combinedFacesPool;
	for (const VoxelFaceCombineResultID faceCombineResultID : combinedFacesPool.keys)
	{
		const VoxelFaceCombineResult &faceCombineResult = combinedFacesPool.get(faceCombineResultID);
		const VoxelInt3 minVoxel = faceCombineResult.min;
		const VoxelInt3 maxVoxel = faceCombineResult.max;
		const VoxelFacing3D facing = faceCombineResult.facing;

		const VoxelTraitsDefID traitsDefID = voxelChunk.traitsDefIDs.get(minVoxel.x, minVoxel.y, minVoxel.z);
		const VoxelTraitsDefinition &traitsDef = voxelChunk.traitsDefs[traitsDefID];
		const ArenaVoxelType voxelType = traitsDef.type;

		int quadVoxelWidth = 0;
		int quadVoxelHeight = 0;
		MeshUtils::getVoxelFaceDimensions(minVoxel, maxVoxel, facing, voxelType, &quadVoxelWidth, &quadVoxelHeight);

		const VoxelShapeDefID shapeDefID = voxelChunk.shapeDefIDs.get(minVoxel.x, minVoxel.y, minVoxel.z);
		const VoxelShapeDefinition &shapeDef = voxelChunk.shapeDefs[shapeDefID];
		const VoxelMeshDefinition &meshDef = shapeDef.mesh;
		DebugAssert(shapeDef.allowsAdjacentFaceCombining);

		const int faceIndexBufferIndex = meshDef.findIndexBufferIndexWithFacing(facing);
		if (faceIndexBufferIndex < 0)
		{
			continue;
		}

		Span<const int32_t> faceIndicesList = meshDef.indicesLists[faceIndexBufferIndex];
		constexpr int quadVertexCount = MeshUtils::VERTICES_PER_QUAD;
		int32_t faceVertexIndices[quadVertexCount];
		std::fill(std::begin(faceVertexIndices), std::end(faceVertexIndices), -1);
		MeshUtils::writeFirstFourUniqueIndices(faceIndicesList, faceVertexIndices);

		bool hasValidVertexIndices = true;
		for (int vertexIndex = 0; vertexIndex < quadVertexCount; vertexIndex++)
		{
			if (faceVertexIndices[vertexIndex] < 0)
			{
				hasValidVertexIndices = false;
				break;
			}
		}

		if (!hasValidVertexIndices)
		{
			DebugLogErrorFormat("Couldn't map combined face vertices at (%s) in chunk (%s).", minVoxel.toString().c_str(), chunkPos.toString().c_str());
			continue;
		}

		const Double3 quadVoxelDimsReal(
			1.0 + static_cast<SNDouble>(maxVoxel.x - minVoxel.x),
			1.0 + static_cast<double>(maxVoxel.y - minVoxel.y),
			1.0 + static_cast<WEDouble>(maxVoxel.z - minVoxel.z));
		const double offsetX = static_cast<double>(minVoxel.x);
		const double offsetY = static_cast<double>(minVoxel.y) * ceilingScale;
		const double offsetZ = static_cast<double>(minVoxel.z);

		int uRepeat = quadVoxelWidth;
		int vRepeat = quadVoxelHeight;
		if (voxelType == ArenaVoxelType::Ceiling)
		{
			std::swap(uRepeat, vRepeat);
		}

		if ((uRepeat <= 0) || (vRepeat <= 0))
		{
			continue;
		}

		Double3 stretchedPositions[quadVertexCount];
		Double3 stretchedNormals[quadVertexCount];
		double sourceUs[quadVertexCount];
		double sourceVs[quadVertexCount];
		double scaledUs[quadVertexCount];
		double scaledVs[quadVertexCount];
		const double texCoordUScale = static_cast<double>(uRepeat);
		const double texCoordVScale = static_cast<double>(vRepeat);

		for (int vertexIndex = 0; vertexIndex < quadVertexCount; vertexIndex++)
		{
			const int32_t sourceVertexIndex = faceVertexIndices[vertexIndex];

			const int sourcePositionComponentIndex = sourceVertexIndex * MeshUtils::POSITION_COMPONENTS_PER_VERTEX;
			const double sourcePositionX = meshDef.rendererPositions[sourcePositionComponentIndex];
			const double sourcePositionY = meshDef.rendererPositions[sourcePositionComponentIndex + 1];
			const double sourcePositionZ = meshDef.rendererPositions[sourcePositionComponentIndex + 2];
			stretchedPositions[vertexIndex] = Double3(
				(sourcePositionX * quadVoxelDimsReal.x) + offsetX,
				(sourcePositionY * quadVoxelDimsReal.y) + offsetY,
				(sourcePositionZ * quadVoxelDimsReal.z) + offsetZ);

			const int sourceNormalComponentIndex = sourceVertexIndex * MeshUtils::NORMAL_COMPONENTS_PER_VERTEX;
			stretchedNormals[vertexIndex] = Double3(
				meshDef.rendererNormals[sourceNormalComponentIndex],
				meshDef.rendererNormals[sourceNormalComponentIndex + 1],
				meshDef.rendererNormals[sourceNormalComponentIndex + 2]);

			const int sourceTexCoordComponentIndex = sourceVertexIndex * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX;
			const double sourceTexCoordU = meshDef.rendererTexCoords[sourceTexCoordComponentIndex];
			const double sourceTexCoordV = meshDef.rendererTexCoords[sourceTexCoordComponentIndex + 1];
			sourceUs[vertexIndex] = sourceTexCoordU;
			sourceVs[vertexIndex] = sourceTexCoordV;
			scaledUs[vertexIndex] = sourceTexCoordU * (texCoordUScale * Constants::JustBelowOne);
			scaledVs[vertexIndex] = sourceTexCoordV * (texCoordVScale * Constants::JustBelowOne);
		}

		VoxelChasmDefID chasmDefID = -1;
		const bool isChasm = voxelChunk.tryGetChasmDefID(minVoxel.x, minVoxel.y, minVoxel.z, &chasmDefID);
		const VoxelChasmDefinition *chasmDef = nullptr;
		const bool isChasmFloor = isChasm && (facing == VoxelFacing3D::NegativeY);

		const RenderVoxelLoadedTexture *atlasedTexture = nullptr;
		if (isChasm)
		{
			chasmDef = &voxelChunkManager.getChasmDef(chasmDefID);
			if (!isChasmFloor)
			{
				const auto keyIter = std::find_if(this->chasmTextureKeys.begin(), this->chasmTextureKeys.end(),
					[chasmDefID](const RenderVoxelLoadedChasmTextureKey &key)
				{
					return key.chasmDefID == chasmDefID;
				});

				DebugAssertMsg(keyIter != this->chasmTextureKeys.end(), "No chasm texture key for chasm def ID \"" + std::to_string(chasmDefID) + "\".");
				DebugAssertIndex(this->textures, keyIter->chasmWallIndex);
				const RenderVoxelLoadedTexture &wallTexture = this->textures[keyIter->chasmWallIndex];
				if (wallTexture.atlasTextureID >= 0)
				{
					atlasedTexture = &wallTexture;
				}
			}
		}
		else
		{
			const int textureSlotIndex = meshDef.findTextureSlotIndexWithFacing(facing);
			const VoxelTextureDefID textureDefID = voxelChunk.textureDefIDs.get(minVoxel.x, minVoxel.y, minVoxel.z);
			const VoxelTextureDefinition &textureDef = voxelChunk.textureDefs[textureDefID];
			const TextureAsset &textureAsset = textureDef.getTextureAsset(textureSlotIndex);
			const auto textureIter = std::find_if(this->textures.begin(), this->textures.end(),
				[&textureAsset](const RenderVoxelLoadedTexture &loadedTexture)
			{
				return loadedTexture.textureAsset == textureAsset;
			});

			DebugAssertMsg(textureIter != this->textures.end(), "No loaded voxel texture for \"" + textureAsset.filename + "\".");
			if (textureIter->atlasTextureID >= 0)
			{
				atlasedTexture = &(*textureIter);
			}
		}

		const int faceQuadCount = uRepeat * vRepeat;
		bool tileInAtlas = (atlasedTexture != nullptr) && (faceQuadCount <= MAX_COMBINED_FACE_BATCH_QUADS);
		Double3 cornerPositions[2][2];
		Double3 cornerNormals[2][2];
		if (tileInAtlas)
		{
			bool cornerFound[2][2];
			for (int uIndex = 0; uIndex < 2; uIndex++)
			{
				for (int vIndex = 0; vIndex < 2; vIndex++)
				{
					cornerFound[uIndex][vIndex] = false;
				}
			}

			for (int vertexIndex = 0; vertexIndex < quadVertexCount; vertexIndex++)
			{
				const double sourceU = sourceUs[vertexIndex];
				const double sourceV = sourceVs[vertexIndex];
				const bool uIsCorner = IsZeroTexCoord(sourceU) || IsOneTexCoord(sourceU);
				const bool vIsCorner = IsZeroTexCoord(sourceV) || IsOneTexCoord(sourceV);
				if (!uIsCorner || !vIsCorner)
				{
					tileInAtlas = false;
					break;
				}

				const int uIndex = IsOneTexCoord(sourceU) ? 1 : 0;
				const int vIndex = IsOneTexCoord(sourceV) ? 1 : 0;
				if (cornerFound[uIndex][vIndex])
				{
					tileInAtlas = false;
					break;
				}

				cornerFound[uIndex][vIndex] = true;
				cornerPositions[uIndex][vIndex] = stretchedPositions[vertexIndex];
				cornerNormals[uIndex][vIndex] = stretchedNormals[vertexIndex];
			}

			if (tileInAtlas)
			{
				for (int uIndex = 0; uIndex < 2; uIndex++)
				{
					for (int vIndex = 0; vIndex < 2; vIndex++)
					{
						if (!cornerFound[uIndex][vIndex])
						{
							tileInAtlas = false;
						}
					}
				}
			}
		}

		const int textureSlotIndex = meshDef.findTextureSlotIndexWithFacing(facing);
		StaticVector<ObjectTextureID, 2> textureIDs;
		if (isChasm)
		{
			textureIDs.emplaceBack(this->getChasmFloorTextureID(chasmDefID));
			if (!isChasmFloor)
			{
				ObjectTextureID wallTextureID = this->getChasmWallTextureID(chasmDefID);
				if (tileInAtlas)
				{
					wallTextureID = atlasedTexture->atlasTextureID;
				}

				textureIDs.emplaceBack(wallTextureID);
			}
		}
		else
		{
			ObjectTextureID textureID = -1;
			if (tileInAtlas)
			{
				textureID = atlasedTexture->atlasTextureID;
			}
			else
			{
				const VoxelTextureDefID textureDefID = voxelChunk.textureDefIDs.get(minVoxel.x, minVoxel.y, minVoxel.z);
				const VoxelTextureDefinition &textureDef = voxelChunk.textureDefs[textureDefID];
				const TextureAsset &textureAsset = textureDef.getTextureAsset(textureSlotIndex);
				textureID = this->getTextureID(textureAsset);
			}

			textureIDs.emplaceBack(textureID);
		}

		const VoxelShadingDefID shadingDefID = voxelChunk.shadingDefIDs.get(minVoxel.x, minVoxel.y, minVoxel.z);
		const VoxelShadingDefinition &shadingDef = voxelChunk.shadingDefs[shadingDefID];
		DebugAssertIndex(shadingDef.fragmentShaderTypes, textureSlotIndex);
		DebugAssert(textureSlotIndex < shadingDef.fragmentShaderCount);
		const FragmentShaderType fragmentShaderType = shadingDef.fragmentShaderTypes[textureSlotIndex];

		DrawCallLightingInitInfo lightingInitInfo;
		lightingInitInfo.type = RenderLightingType::PerPixel;
		lightingInitInfo.meshLightPercent = 0.0;

		RenderMaterialInstanceID materialInstID = -1;
		int fadeAnimInstIndex;
		if (voxelChunk.tryGetFadeAnimInstIndex(minVoxel.x, minVoxel.y, minVoxel.z, &fadeAnimInstIndex))
		{
			const VoxelFadeAnimationInstance &fadeAnimInst = voxelChunk.fadeAnimInsts[fadeAnimInstIndex];
			if (!fadeAnimInst.isDoneFading())
			{
				lightingInitInfo.type = RenderLightingType::PerMesh;
				lightingInitInfo.meshLightPercent = std::clamp(1.0 - fadeAnimInst.percentFaded, 0.0, 1.0);

				auto fadeMaterialIter = std::find_if(renderChunk.fadeMaterialInstEntries.begin(), renderChunk.fadeMaterialInstEntries.end(),
					[minVoxel](const RenderVoxelMaterialInstanceEntry &entry)
				{
					return entry.voxel == minVoxel;
				});

				if (fadeMaterialIter == renderChunk.fadeMaterialInstEntries.end())
				{
					RenderVoxelMaterialInstanceEntry newEntry;
					newEntry.voxel = minVoxel;
					newEntry.materialInstID = renderer.createMaterialInstance();
					fadeMaterialIter = renderChunk.fadeMaterialInstEntries.emplace(renderChunk.fadeMaterialInstEntries.end(), std::move(newEntry));
				}

				materialInstID = fadeMaterialIter->materialInstID;
			}
		}
		else if (isChasm)
		{
			if (chasmDef->isEmissive)
			{
				lightingInitInfo.type = RenderLightingType::PerMesh;
				lightingInitInfo.meshLightPercent = 1.0;
				materialInstID = this->lavaChasmMaterialInstID;
			}
		}

		RenderMaterialKey materialKey;
		materialKey.init(shadingDef.vertexShaderType, fragmentShaderType, textureIDs, lightingInitInfo.type, !shapeDef.allowsBackFaces, true, true);

		RenderMaterialID materialID = -1;
		for (const RenderMaterial &material : this->materials)
		{
			if (material.key == materialKey)
			{
				materialID = material.id;
				break;
			}
		}

		if (materialID < 0)
		{
			materialID = renderer.createMaterial(materialKey);

			RenderMaterial material;
			material.key = materialKey;
			material.id = materialID;
			this->materials.emplace_back(std::move(material));
		}

		if ((lightingInitInfo.type == RenderLightingType::PerMesh) && (materialInstID >= 0))
		{
			renderer.setMaterialInstanceMeshLightPercent(materialInstID, lightingInitInfo.meshLightPercent);
		}

		if (tileInAtlas)
		{
			for (int cellV = 0; cellV < vRepeat; cellV++)
			{
				for (int cellU = 0; cellU < uRepeat; cellU++)
				{
					Double3 cellPositions[quadVertexCount];
					Double3 cellNormals[quadVertexCount];
					double cellTexCoords[quadVertexCount * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX];
					for (int vertexIndex = 0; vertexIndex < quadVertexCount; vertexIndex++)
					{
						const double snappedU = IsOneTexCoord(sourceUs[vertexIndex]) ? 1.0 : 0.0;
						const double snappedV = IsOneTexCoord(sourceVs[vertexIndex]) ? 1.0 : 0.0;
						const double uParam = (static_cast<double>(cellU) + snappedU) / static_cast<double>(uRepeat);
						const double vParam = (static_cast<double>(cellV) + snappedV) / static_cast<double>(vRepeat);
						cellPositions[vertexIndex] = BilerpDouble3(cornerPositions[0][0], cornerPositions[1][0], cornerPositions[1][1], cornerPositions[0][1], uParam, vParam);
						cellNormals[vertexIndex] = BilerpDouble3(cornerNormals[0][0], cornerNormals[1][0], cornerNormals[1][1], cornerNormals[0][1], uParam, vParam);

						double atlasU = 0.0;
						double atlasV = 0.0;
						WriteAtlasTexCoord(snappedU, snappedV, atlasedTexture->atlasEntry, &atlasU, &atlasV);
						const int texCoordIndex = vertexIndex * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX;
						cellTexCoords[texCoordIndex] = atlasU;
						cellTexCoords[texCoordIndex + 1] = atlasV;
					}

					AppendQuadToMaterialBatch(batchWrites, materialID, materialInstID, cellPositions, cellNormals, cellTexCoords, minVoxel, maxVoxel);
				}
			}
		}
		else
		{
			double wrappedTexCoords[quadVertexCount * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX];
			for (int vertexIndex = 0; vertexIndex < quadVertexCount; vertexIndex++)
			{
				const int texCoordIndex = vertexIndex * MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX;
				wrappedTexCoords[texCoordIndex] = scaledUs[vertexIndex];
				wrappedTexCoords[texCoordIndex + 1] = scaledVs[vertexIndex];
			}

			AppendQuadToMaterialBatch(batchWrites, materialID, materialInstID, stretchedPositions, stretchedNormals, wrappedTexCoords, minVoxel, maxVoxel);
		}
	}

	renderChunk.combinedFaceCeilingScale = ceilingScale;
	if (batchWrites.empty())
	{
		return;
	}

	if (renderChunk.combinedFaceTransformIndex < 0)
	{
		renderChunk.combinedFaceTransformIndex = renderChunk.transformHeap.alloc();
		if (renderChunk.combinedFaceTransformIndex < 0)
		{
			DebugLogErrorFormat("Couldn't allocate combined face transform for chunk (%s).", chunkPos.toString().c_str());
			return;
		}
	}

	WriteChunkCombinedFaceTransform(renderChunk, chunkPos, floatingOriginPoint, ceilingScale);

	for (const CombinedFaceBatchWrite &batchWrite : batchWrites)
	{
		if (batchWrite.quadCount <= 0)
		{
			continue;
		}

		const int vertexCount = batchWrite.quadCount * MeshUtils::VERTICES_PER_QUAD;
		const int indexCount = static_cast<int>(batchWrite.indices.size());

		RenderVoxelCombinedFaceBatch batch;
		batch.min = batchWrite.minVoxel;
		batch.max = batchWrite.maxVoxel;
		batch.positionBufferID = renderer.createVertexPositionBuffer(vertexCount, MeshUtils::POSITION_COMPONENTS_PER_VERTEX);
		batch.normalBufferID = renderer.createVertexAttributeBuffer(vertexCount, MeshUtils::NORMAL_COMPONENTS_PER_VERTEX);
		batch.texCoordBufferID = renderer.createVertexAttributeBuffer(vertexCount, MeshUtils::TEX_COORD_COMPONENTS_PER_VERTEX);
		batch.indexBufferID = renderer.createIndexBuffer(indexCount);
		if ((batch.positionBufferID < 0) || (batch.normalBufferID < 0) || (batch.texCoordBufferID < 0) || (batch.indexBufferID < 0))
		{
			DebugLogErrorFormat("Couldn't allocate combined face batch buffers in chunk (%s).", chunkPos.toString().c_str());
			batch.freeBuffers(renderer);
			continue;
		}

		renderer.populateVertexPositionBuffer(batch.positionBufferID, batchWrite.positions);
		renderer.populateVertexAttributeBuffer(batch.normalBufferID, batchWrite.normals);
		renderer.populateVertexAttributeBuffer(batch.texCoordBufferID, batchWrite.texCoords);
		renderer.populateIndexBuffer(batch.indexBufferID, batchWrite.indices);

		RenderDrawCall &drawCall = batch.drawCall;
		drawCall.transformBufferID = renderChunk.transformHeap.uniformBufferID;
		drawCall.transformIndex = renderChunk.combinedFaceTransformIndex;
		drawCall.positionBufferID = batch.positionBufferID;
		drawCall.normalBufferID = batch.normalBufferID;
		drawCall.texCoordBufferID = batch.texCoordBufferID;
		drawCall.indexBufferID = batch.indexBufferID;
		drawCall.materialID = batchWrite.materialID;
		drawCall.materialInstID = batchWrite.materialInstID;
		drawCall.multipassType = RenderMultipassType::None;

		renderChunk.combinedFaceBatches.emplace_back(std::move(batch));
	}
}

void RenderVoxelChunkManager::updateChunkDiagonalVoxelDrawCalls(RenderVoxelChunk &renderChunk, Span<const VoxelInt3> dirtyVoxelPositions,
	const WorldDouble3 &floatingOriginPoint, const VoxelChunk &voxelChunk, const VoxelChunkManager &voxelChunkManager, double ceilingScale,
	Renderer &renderer)
{
	const ChunkInt2 chunkPos = renderChunk.position;

	// Regenerate all draw calls in the given dirty voxels.
	// Diagonals are treated separately since they can't use the face combining algorithm.
	for (const VoxelInt3 voxel : dirtyVoxelPositions)
	{
		const VoxelTraitsDefID voxelTraitsDefID = voxelChunk.traitsDefIDs.get(voxel.x, voxel.y, voxel.z);
		const VoxelTraitsDefinition &voxelTraitsDef = voxelChunk.traitsDefs[voxelTraitsDefID];
		if (voxelTraitsDef.type != ArenaVoxelType::Diagonal)
		{
			continue;
		}

		const VoxelShapeDefID voxelShapeDefID = voxelChunk.shapeDefIDs.get(voxel.x, voxel.y, voxel.z);
		const VoxelTextureDefID voxelTextureDefID = voxelChunk.textureDefIDs.get(voxel.x, voxel.y, voxel.z);
		const VoxelShadingDefID voxelShadingDefID = voxelChunk.shadingDefIDs.get(voxel.x, voxel.y, voxel.z);
		const VoxelShapeDefinition &voxelShapeDef = voxelChunk.shapeDefs[voxelShapeDefID];
		const VoxelMeshDefinition &voxelMeshDef = voxelShapeDef.mesh;
		const VoxelTextureDefinition &voxelTextureDef = voxelChunk.textureDefs[voxelTextureDefID];
		const VoxelShadingDefinition &voxelShadingDef = voxelChunk.shadingDefs[voxelShadingDefID];

		const auto meshInstIter = renderChunk.meshInstMappings.find(voxelShapeDefID);
		DebugAssert(meshInstIter != renderChunk.meshInstMappings.end());
		const RenderMeshInstID renderMeshInstID = meshInstIter->second;
		DebugAssertIndex(renderChunk.meshInsts, renderMeshInstID);
		const RenderMeshInstance &renderMeshInst = renderChunk.meshInsts[renderMeshInstID];

		const VoxelFadeAnimationInstance *fadeAnimInst = nullptr;
		bool isFading = false;
		int fadeAnimInstIndex;
		if (voxelChunk.tryGetFadeAnimInstIndex(voxel.x, voxel.y, voxel.z, &fadeAnimInstIndex))
		{
			fadeAnimInst = &voxelChunk.fadeAnimInsts[fadeAnimInstIndex];
			isFading = !fadeAnimInst->isDoneFading();
		}

		Span<RenderVoxelNonCombinedDrawCallEntry> nonCombinedDrawCallEntries = renderChunk.nonCombinedDrawCallEntries;
		int drawCallIndex = nonCombinedDrawCallEntries.findIndex(
			[voxel](const RenderVoxelNonCombinedDrawCallEntry &entry)
		{
			return entry.voxel == voxel;
		});

		if (drawCallIndex < 0)
		{
			const UniformBufferID transformBufferID = renderer.createUniformBufferMatrix4s(1);
			if (transformBufferID < 0)
			{
				DebugLogErrorFormat("Couldn't create uniform buffer for transform at voxel (%s).", voxel.toString().c_str());
				continue;
			}

			const WorldDouble3 meshPosition = MakeVoxelMeshPosition(chunkPos, voxel, ceilingScale);
			const WorldDouble3 floatingMeshPosition = meshPosition - floatingOriginPoint;
			const Matrix4d modelMatrix = Matrix4d::translation(floatingMeshPosition.x, floatingMeshPosition.y, floatingMeshPosition.z);
			renderer.populateUniformBufferMatrix4s(transformBufferID, Span<const Matrix4d>(&modelMatrix, 1));

			RenderVoxelNonCombinedDrawCallEntry newDrawCallEntry;
			newDrawCallEntry.voxel = voxel;
			newDrawCallEntry.transformBufferID = transformBufferID;

			drawCallIndex = static_cast<int>(renderChunk.nonCombinedDrawCallEntries.size());
			renderChunk.nonCombinedDrawCallEntries.emplace_back(std::move(newDrawCallEntry));
		}

		RenderVoxelNonCombinedDrawCallEntry &drawCallEntry = renderChunk.nonCombinedDrawCallEntries[drawCallIndex];

		// Populate various init infos to be used for generating draw calls.
		DrawCallTransformInitInfo transformInitInfo;
		transformInitInfo.id = drawCallEntry.transformBufferID;
		transformInitInfo.index = 0;

		DrawCallMeshInitInfo meshInitInfo;
		meshInitInfo.positionBufferID = renderMeshInst.positionBufferID;
		meshInitInfo.normalBufferID = renderMeshInst.normalBufferID;
		meshInitInfo.texCoordBufferID = renderMeshInst.texCoordBufferID;
		meshInitInfo.indexBufferID = renderMeshInst.indexBufferID;

		const TextureAsset &textureAsset = voxelTextureDef.getTextureAsset(0);
		DrawCallTextureInitInfo textureInitInfo;
		textureInitInfo.id0 = this->getTextureID(textureAsset);
		textureInitInfo.id1 = -1;

		DrawCallShadingInitInfo shadingInitInfo;
		shadingInitInfo.vertexShaderType = voxelShadingDef.vertexShaderType;

		const int textureSlotIndex = voxelMeshDef.textureSlotIndices[0];
		DebugAssertIndex(voxelShadingDef.fragmentShaderTypes, textureSlotIndex);
		shadingInitInfo.fragmentShaderType = voxelShadingDef.fragmentShaderTypes[textureSlotIndex];
		shadingInitInfo.texCoordAnimPercent = 0.0;

		DrawCallLightingInitInfo lightingInitInfo;
		lightingInitInfo.type = RenderLightingType::PerPixel;
		lightingInitInfo.meshLightPercent = 0.0;

		RenderMaterialInstanceID materialInstID = -1;

		if (isFading)
		{
			lightingInitInfo.type = RenderLightingType::PerMesh;
			lightingInitInfo.meshLightPercent = std::clamp(1.0 - fadeAnimInst->percentFaded, 0.0, 1.0);

			auto fadeMaterialIter = std::find_if(renderChunk.fadeMaterialInstEntries.begin(), renderChunk.fadeMaterialInstEntries.end(),
				[voxel](const RenderVoxelMaterialInstanceEntry &entry)
			{
				return entry.voxel == voxel;
			});

			if (fadeMaterialIter == renderChunk.fadeMaterialInstEntries.end())
			{
				RenderVoxelMaterialInstanceEntry newEntry;
				newEntry.voxel = voxel;
				newEntry.materialInstID = renderer.createMaterialInstance();
				fadeMaterialIter = renderChunk.fadeMaterialInstEntries.emplace(renderChunk.fadeMaterialInstEntries.end(), std::move(newEntry));
			}

			materialInstID = fadeMaterialIter->materialInstID;
		}

		RenderMaterialKey materialKey;
		materialKey.init(shadingInitInfo.vertexShaderType, shadingInitInfo.fragmentShaderType, Span<const ObjectTextureID>(&textureInitInfo.id0, 1), lightingInitInfo.type, !voxelShapeDef.allowsBackFaces, true, true);

		RenderMaterialID materialID = -1;
		for (const RenderMaterial &material : this->materials)
		{
			if (material.key == materialKey)
			{
				materialID = material.id;
				break;
			}
		}

		if (materialID < 0)
		{
			materialID = renderer.createMaterial(materialKey);

			RenderMaterial material;
			material.key = materialKey;
			material.id = materialID;
			this->materials.emplace_back(std::move(material));
		}

		bool requiresMeshLightPercent = lightingInitInfo.type == RenderLightingType::PerMesh;
		if (requiresMeshLightPercent)
		{
			if (materialInstID >= 0)
			{
				renderer.setMaterialInstanceMeshLightPercent(materialInstID, lightingInitInfo.meshLightPercent);
			}
		}

		RenderDrawCall &drawCall = drawCallEntry.drawCall;
		drawCall.transformBufferID = transformInitInfo.id;
		drawCall.transformIndex = transformInitInfo.index;
		drawCall.positionBufferID = meshInitInfo.positionBufferID;
		drawCall.normalBufferID = meshInitInfo.normalBufferID;
		drawCall.texCoordBufferID = meshInitInfo.texCoordBufferID;
		drawCall.indexBufferID = meshInitInfo.indexBufferID;
		drawCall.materialID = materialID;
		drawCall.materialInstID = materialInstID;
		drawCall.multipassType = RenderMultipassType::None;
	}
}

void RenderVoxelChunkManager::updateChunkDoorVoxelDrawCalls(RenderVoxelChunk &renderChunk, Span<const VoxelInt3> dirtyVoxelPositions,
	const WorldDouble3 &floatingOriginPoint, const VoxelChunk &voxelChunk, const VoxelChunkManager &voxelChunkManager, double ceilingScale,
	Renderer &renderer)
{
	const ChunkInt2 chunkPos = renderChunk.position;

	// Regenerate all draw calls in the given dirty voxels.
	for (const VoxelInt3 voxel : dirtyVoxelPositions)
	{
		VoxelDoorDefID doorDefID;
		if (!voxelChunk.tryGetDoorDefID(voxel.x, voxel.y, voxel.z, &doorDefID))
		{
			continue;
		}

		const VoxelDoorDefinition &doorDef = voxelChunk.doorDefs[doorDefID];
		const ArenaDoorType doorType = doorDef.type;

		const VoxelShapeDefID voxelShapeDefID = voxelChunk.shapeDefIDs.get(voxel.x, voxel.y, voxel.z);
		const VoxelTextureDefID voxelTextureDefID = voxelChunk.textureDefIDs.get(voxel.x, voxel.y, voxel.z);
		const VoxelShadingDefID voxelShadingDefID = voxelChunk.shadingDefIDs.get(voxel.x, voxel.y, voxel.z);
		const VoxelShapeDefinition &voxelShapeDef = voxelChunk.shapeDefs[voxelShapeDefID];
		const VoxelMeshDefinition &voxelMeshDef = voxelShapeDef.mesh;
		const VoxelTextureDefinition &voxelTextureDef = voxelChunk.textureDefs[voxelTextureDefID];
		const VoxelShadingDefinition &voxelShadingDef = voxelChunk.shadingDefs[voxelShadingDefID];

		const auto meshInstIter = renderChunk.meshInstMappings.find(voxelShapeDefID);
		DebugAssert(meshInstIter != renderChunk.meshInstMappings.end());
		const RenderMeshInstID renderMeshInstID = meshInstIter->second;
		DebugAssertIndex(renderChunk.meshInsts, renderMeshInstID);
		const RenderMeshInstance &renderMeshInst = renderChunk.meshInsts[renderMeshInstID];

		double doorAnimPercent = 0.0;
		int doorAnimInstIndex;
		if (voxelChunk.tryGetDoorAnimInstIndex(voxel.x, voxel.y, voxel.z, &doorAnimInstIndex))
		{
			const VoxelDoorAnimationInstance &doorAnimInst = voxelChunk.doorAnimInsts[doorAnimInstIndex];
			doorAnimPercent = doorAnimInst.percentOpen;
		}

		// Populate various init infos to be used for generating draw calls.
		constexpr int doorTransformCount = VoxelDoorUtils::FACE_COUNT;
		DrawCallTransformInitInfo transformInitInfos[doorTransformCount];

		Span<RenderVoxelDoorDrawCallsEntry> doorDrawCallsEntries = renderChunk.doorDrawCallsEntries;
		int drawCallsEntryIndex = doorDrawCallsEntries.findIndex(
			[voxel](const RenderVoxelDoorDrawCallsEntry &entry)
		{
			return entry.voxel == voxel;
		});

		if (drawCallsEntryIndex < 0)
		{
			const WorldDouble3 meshPosition = MakeVoxelMeshPosition(voxelChunk.position, voxel, ceilingScale);
			const double doorAnimPercent = VoxelDoorUtils::getAnimPercentOrZero(voxel.x, voxel.y, voxel.z, voxelChunk);

			RenderVoxelDoorDrawCallsEntry newDoorDrawCallsEntry;
			newDoorDrawCallsEntry.voxel = voxel;
			newDoorDrawCallsEntry.doorType = doorType;
			newDoorDrawCallsEntry.transformBufferID = renderer.createUniformBufferMatrix4s(VoxelDoorUtils::FACE_COUNT);
			if (newDoorDrawCallsEntry.transformBufferID < 0)
			{
				DebugLogErrorFormat("Couldn't create uniform buffer for door transforms at voxel (%s).", voxel.toString().c_str());
				continue;
			}

			// Initialize to default appearance. Dirty door animations trigger an update.
			const Matrix4d doorFaceModelMatrices[] =
			{
				MakeDoorFaceModelMatrix(doorType, 0, meshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent),
				MakeDoorFaceModelMatrix(doorType, 1, meshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent),
				MakeDoorFaceModelMatrix(doorType, 2, meshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent),
				MakeDoorFaceModelMatrix(doorType, 3, meshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent)
			};

			renderer.populateUniformBufferMatrix4s(newDoorDrawCallsEntry.transformBufferID, doorFaceModelMatrices);

			drawCallsEntryIndex = static_cast<int>(renderChunk.doorDrawCallsEntries.size());
			renderChunk.doorDrawCallsEntries.emplace_back(std::move(newDoorDrawCallsEntry));
		}

		RenderVoxelDoorDrawCallsEntry &doorDrawCallsEntry = renderChunk.doorDrawCallsEntries[drawCallsEntryIndex];

		for (int i = 0; i < doorTransformCount; i++)
		{
			DrawCallTransformInitInfo &doorTransformInitInfo = transformInitInfos[i];
			doorTransformInitInfo.id = doorDrawCallsEntry.transformBufferID;
			doorTransformInitInfo.index = i;
		}

		DrawCallMeshInitInfo meshInitInfo;
		meshInitInfo.positionBufferID = renderMeshInst.positionBufferID;
		meshInitInfo.normalBufferID = renderMeshInst.normalBufferID;
		meshInitInfo.texCoordBufferID = renderMeshInst.texCoordBufferID;
		meshInitInfo.indexBufferID = renderMeshInst.indexBufferID;

		DrawCallTextureInitInfo textureInitInfo;
		textureInitInfo.id0 = this->getTextureID(voxelTextureDef.getTextureAsset(0));
		textureInitInfo.id1 = -1;

		DrawCallShadingInitInfo shadingInitInfo;
		DebugAssert(voxelShadingDef.fragmentShaderCount == 1);
		shadingInitInfo.vertexShaderType = voxelShadingDef.vertexShaderType;
		shadingInitInfo.fragmentShaderType = voxelShadingDef.fragmentShaderTypes[0];

		switch (doorType)
		{
		case ArenaDoorType::Swinging:
			shadingInitInfo.texCoordAnimPercent = 0.0;
			break;
		case ArenaDoorType::Sliding:
			shadingInitInfo.texCoordAnimPercent = VoxelDoorUtils::getAnimatedTexCoordPercent(doorAnimPercent);
			break;
		case ArenaDoorType::Raising:
			shadingInitInfo.texCoordAnimPercent = VoxelDoorUtils::getAnimatedTexCoordPercent(doorAnimPercent);
			break;
		case ArenaDoorType::Splitting:
			shadingInitInfo.texCoordAnimPercent = VoxelDoorUtils::getAnimatedTexCoordPercent(doorAnimPercent);
			break;
		default:
			DebugNotImplementedMsg(std::to_string(static_cast<int>(doorType)));
			break;
		}

		DrawCallLightingInitInfo lightingInitInfo;
		lightingInitInfo.type = RenderLightingType::PerPixel;
		lightingInitInfo.meshLightPercent = 0.0;

		RenderMaterialInstanceID materialInstID = -1;

		if (shadingInitInfo.texCoordAnimPercent > 0.0)
		{
			auto doorMaterialIter = std::find_if(renderChunk.doorMaterialInstEntries.begin(), renderChunk.doorMaterialInstEntries.end(),
				[voxel](const RenderVoxelMaterialInstanceEntry &entry)
			{
				return entry.voxel == voxel;
			});

			if (doorMaterialIter == renderChunk.doorMaterialInstEntries.end())
			{
				RenderVoxelMaterialInstanceEntry newEntry;
				newEntry.voxel = voxel;
				newEntry.materialInstID = renderer.createMaterialInstance();
				doorMaterialIter = renderChunk.doorMaterialInstEntries.emplace(renderChunk.doorMaterialInstEntries.end(), std::move(newEntry));
			}

			materialInstID = doorMaterialIter->materialInstID;
		}

		RenderMaterialKey materialKey;
		materialKey.init(shadingInitInfo.vertexShaderType, shadingInitInfo.fragmentShaderType, Span<const ObjectTextureID>(&textureInitInfo.id0, 1), lightingInitInfo.type, true, true, true);

		RenderMaterialID materialID = -1;
		for (const RenderMaterial &material : this->materials)
		{
			if (material.key == materialKey)
			{
				materialID = material.id;
				break;
			}
		}

		if (materialID < 0)
		{
			materialID = renderer.createMaterial(materialKey);

			RenderMaterial material;
			material.key = materialKey;
			material.id = materialID;
			this->materials.emplace_back(std::move(material));
		}

		const bool requiresTexCoordAnimPercent = doorType != ArenaDoorType::Swinging;
		if (requiresTexCoordAnimPercent)
		{
			if (materialInstID >= 0)
			{
				renderer.setMaterialInstanceTexCoordAnimPercent(materialInstID, shadingInitInfo.texCoordAnimPercent);
			}
		}

		bool visibleDoorFaces[VoxelDoorUtils::FACE_COUNT];
		int drawCallCount = 0;
		int doorVisInstIndex;
		if (!voxelChunk.tryGetDoorVisibilityInstIndex(voxel.x, voxel.y, voxel.z, &doorVisInstIndex))
		{
			DebugLogErrorFormat("Expected door visibility instance at (%s) in chunk (%s).", voxel.toString().c_str(), chunkPos.toString().c_str());
			continue;
		}

		const VoxelDoorVisibilityInstance &doorVisInst = voxelChunk.doorVisInsts[doorVisInstIndex];
		std::fill(std::begin(visibleDoorFaces), std::end(visibleDoorFaces), false);
		for (size_t i = 0; i < std::size(visibleDoorFaces); i++)
		{
			const VoxelFacing2D doorFacing = VoxelDoorUtils::Facings[i];
			bool &canRenderFace = visibleDoorFaces[i];
			for (int j = 0; j < doorVisInst.visibleFaceCount; j++)
			{
				if (doorVisInst.visibleFaces[j] == doorFacing)
				{
					canRenderFace = true;
					break;
				}
			}
		}

		drawCallCount = static_cast<int>(std::count(std::begin(visibleDoorFaces), std::end(visibleDoorFaces), true));
		DebugAssert(drawCallCount <= VoxelDoorVisibilityInstance::MAX_FACE_COUNT);

		// Handle "closets" with three walled sides, causing zero visible faces when camera is on one side
		// (happens on second level of northeasternmost province's map dungeon).
		if (drawCallCount == 0)
		{
			continue;
		}

		doorDrawCallsEntry.drawCallCount = drawCallCount;
		DebugAssert(doorTransformCount == VoxelDoorUtils::FACE_COUNT);

		int doorDrawCallWriteIndex = 0;
		for (int i = 0; i < doorTransformCount; i++)
		{
			if (!visibleDoorFaces[i])
			{
				continue;
			}

			doorDrawCallsEntry.doorFaceIndices[doorDrawCallWriteIndex] = i;

			const DrawCallTransformInitInfo &doorTransformInitInfo = transformInitInfos[i];
			RenderDrawCall &doorDrawCall = doorDrawCallsEntry.drawCalls[doorDrawCallWriteIndex];
			doorDrawCall.transformBufferID = doorTransformInitInfo.id;
			doorDrawCall.transformIndex = doorTransformInitInfo.index;
			doorDrawCall.positionBufferID = meshInitInfo.positionBufferID;
			doorDrawCall.normalBufferID = meshInitInfo.normalBufferID;
			doorDrawCall.texCoordBufferID = meshInitInfo.texCoordBufferID;
			doorDrawCall.indexBufferID = meshInitInfo.indexBufferID;
			doorDrawCall.materialID = materialID;
			doorDrawCall.materialInstID = materialInstID;
			doorDrawCall.multipassType = RenderMultipassType::None;

			doorDrawCallWriteIndex++;
		}
	}
}

void RenderVoxelChunkManager::clearChunkNonCombinedVoxelDrawCalls(RenderVoxelChunk &renderChunk, Span<const VoxelInt3> dirtyVoxelPositions, Renderer &renderer)
{
	for (const VoxelInt3 voxel : dirtyVoxelPositions)
	{
		for (int i = static_cast<int>(renderChunk.nonCombinedDrawCallEntries.size()) - 1; i >= 0; i--)
		{
			RenderVoxelNonCombinedDrawCallEntry &drawCallEntry = renderChunk.nonCombinedDrawCallEntries[i];
			if (drawCallEntry.voxel == voxel)
			{
				renderer.freeUniformBuffer(drawCallEntry.transformBufferID);
				renderChunk.nonCombinedDrawCallEntries.erase(renderChunk.nonCombinedDrawCallEntries.begin() + i);
			}
		}

		for (int i = static_cast<int>(renderChunk.doorDrawCallsEntries.size()) - 1; i >= 0; i--)
		{
			RenderVoxelDoorDrawCallsEntry &drawCallsEntry = renderChunk.doorDrawCallsEntries[i];
			if (drawCallsEntry.voxel == voxel)
			{
				renderer.freeUniformBuffer(drawCallsEntry.transformBufferID);
				renderChunk.doorDrawCallsEntries.erase(renderChunk.doorDrawCallsEntries.begin() + i);
			}
		}
	}
}

void RenderVoxelChunkManager::rebuildDrawCallsList(const VoxelFrustumCullingChunkManager &voxelFrustumCullingChunkManager)
{
	this->drawCallsCache.clear();

	for (int i = 0; i < static_cast<int>(this->activeChunks.size()); i++)
	{
		const ChunkPtr &chunkPtr = this->activeChunks[i];
		const RenderVoxelChunk &renderChunk = *chunkPtr;
		const VoxelFrustumCullingChunk &voxelFrustumCullingChunk = voxelFrustumCullingChunkManager.getChunkAtIndex(i);
		const VisibilityType rootVisibilityType = voxelFrustumCullingChunk.getRootVisibilityType();
		const bool anyVisibleLeafNodes = rootVisibilityType != VisibilityType::Outside;
		if (!anyVisibleLeafNodes)
		{
			continue;
		}

		// Add draw calls that are at least partially in the camera frustum.
		for (const RenderVoxelCombinedFaceBatch &batch : renderChunk.combinedFaceBatches)
		{
			bool isBatchVisible = false;
			for (WEInt z = batch.min.z; z <= batch.max.z; z++)
			{
				for (SNInt x = batch.min.x; x <= batch.max.x; x++)
				{
					const int visibilityLeafNodeIndex = x + (z * Chunk::WIDTH);
					DebugAssertIndex(voxelFrustumCullingChunk.leafNodeFrustumTests, visibilityLeafNodeIndex);
					const bool isVoxelColumnVisible = voxelFrustumCullingChunk.leafNodeFrustumTests[visibilityLeafNodeIndex];
					if (isVoxelColumnVisible)
					{
						isBatchVisible = true;
						break;
					}
				}

				if (isBatchVisible)
				{
					break;
				}
			}

			if (isBatchVisible)
			{
				this->drawCallsCache.emplace_back(batch.drawCall);
			}
		}

		for (const RenderVoxelNonCombinedDrawCallEntry &drawCallEntry : renderChunk.nonCombinedDrawCallEntries)
		{
			const VoxelInt3 voxel = drawCallEntry.voxel;

			const int visibilityLeafNodeIndex = voxel.x + (voxel.z * Chunk::WIDTH);
			DebugAssertIndex(voxelFrustumCullingChunk.leafNodeFrustumTests, visibilityLeafNodeIndex);
			const bool isVoxelColumnVisible = voxelFrustumCullingChunk.leafNodeFrustumTests[visibilityLeafNodeIndex];

			if (isVoxelColumnVisible)
			{
				this->drawCallsCache.emplace_back(drawCallEntry.drawCall);
			}
		}

		for (const RenderVoxelDoorDrawCallsEntry &drawCallsEntry : renderChunk.doorDrawCallsEntries)
		{
			const VoxelInt3 voxel = drawCallsEntry.voxel;

			const int visibilityLeafNodeIndex = voxel.x + (voxel.z * Chunk::WIDTH);
			DebugAssertIndex(voxelFrustumCullingChunk.leafNodeFrustumTests, visibilityLeafNodeIndex);
			const bool isVoxelColumnVisible = voxelFrustumCullingChunk.leafNodeFrustumTests[visibilityLeafNodeIndex];

			if (isVoxelColumnVisible)
			{
				for (int i = 0; i < drawCallsEntry.drawCallCount; i++)
				{
					this->drawCallsCache.emplace_back(drawCallsEntry.drawCalls[i]);
				}
			}
		}
	}
}

void RenderVoxelChunkManager::populateCommandList(RenderDrawCommandList &commandList) const
{
	if (!this->drawCallsCache.empty())
	{
		commandList.addDrawCalls(this->drawCallsCache);
	}
}

void RenderVoxelChunkManager::updateActiveChunks(Span<const ChunkInt2> newChunkPositions, Span<const ChunkInt2> freedChunkPositions,
	const VoxelChunkManager &voxelChunkManager, Renderer &renderer)
{
	for (const ChunkInt2 chunkPos : freedChunkPositions)
	{
		const int chunkIndex = this->getChunkIndex(chunkPos);
		RenderVoxelChunk &renderChunk = this->getChunkAtIndex(chunkIndex);
		renderChunk.freeBuffers(renderer);
		this->recycleChunk(chunkIndex);
	}

	for (const ChunkInt2 chunkPos : newChunkPositions)
	{
		const VoxelChunk &voxelChunk = voxelChunkManager.getChunkAtPosition(chunkPos);

		const int spawnIndex = this->spawnChunk();
		RenderVoxelChunk &renderChunk = this->getChunkAtIndex(spawnIndex);
		renderChunk.init(chunkPos, voxelChunk.height);
	}

	// Free any unneeded chunks for memory savings in case the chunk distance was once large
	// and is now small. This is significant even for chunk distance 2->1, or 25->9 chunks.
	this->chunkPool.clear();
}

void RenderVoxelChunkManager::update(Span<const ChunkInt2> activeChunkPositions, Span<const ChunkInt2> newChunkPositions,
	double ceilingScale, double chasmAnimPercent, const WorldDouble3 &floatingOriginPoint, bool isFloatingOriginChanged,
	const VoxelChunkManager &voxelChunkManager, const VoxelFaceCombineChunkManager &voxelFaceCombineChunkManager,
	const VoxelFrustumCullingChunkManager &voxelFrustumCullingChunkManager, TextureManager &textureManager, Renderer &renderer)
{
	// Chasm animation is a screen-space uniform, not part of combined-face geometry.
	static_cast<void>(chasmAnimPercent);

	for (const ChunkInt2 chunkPos : newChunkPositions)
	{
		RenderVoxelChunk &renderChunk = this->getChunkAtPosition(chunkPos);
		const VoxelChunk &voxelChunk = voxelChunkManager.getChunkAtPosition(chunkPos);
		const VoxelFaceCombineChunk &faceCombineChunk = voxelFaceCombineChunkManager.getChunkAtPosition(chunkPos);
		this->loadChunkNonCombinedVoxelMeshBuffers(renderChunk, voxelChunk, ceilingScale, renderer);
		this->loadChunkTextures(voxelChunk, voxelChunkManager, textureManager, renderer);

		renderChunk.transformHeap.uniformBufferID = renderer.createUniformBufferMatrix4s(RenderTransformHeap::MAX_TRANSFORMS);
		if (renderChunk.transformHeap.uniformBufferID < 0)
		{
			DebugLogErrorFormat("Couldn't create model matrix uniform buffer ID for chunk (%s).", chunkPos.toString().c_str());
		}
	}

	for (const ChunkInt2 chunkPos : activeChunkPositions)
	{
		RenderVoxelChunk &renderChunk = this->getChunkAtPosition(chunkPos);
		const VoxelChunk &voxelChunk = voxelChunkManager.getChunkAtPosition(chunkPos);
		RenderTransformHeap &transformHeap = renderChunk.transformHeap;

		for (const VoxelInt3 voxel : voxelChunk.destroyedDoorAnimInsts)
		{
			renderChunk.freeDoorMaterial(voxel.x, voxel.y, voxel.z, renderer);
		}

		for (const VoxelInt3 voxel : voxelChunk.destroyedFadeAnimInsts)
		{
			renderChunk.freeFadeMaterial(voxel.x, voxel.y, voxel.z, renderer);
		}

		if (isFloatingOriginChanged)
		{
			// Combined faces are stored in chunk space, so one chunk-origin matrix covers the batch.
			WriteChunkCombinedFaceTransform(renderChunk, chunkPos, floatingOriginPoint, ceilingScale);

			for (const RenderVoxelNonCombinedDrawCallEntry &entry : renderChunk.nonCombinedDrawCallEntries)
			{
				const WorldDouble3 meshPosition = MakeVoxelMeshPosition(chunkPos, entry.voxel, ceilingScale);
				const WorldDouble3 floatingMeshPosition = meshPosition - floatingOriginPoint;
				const Matrix4d modelMatrix = Matrix4d::translation(floatingMeshPosition.x, floatingMeshPosition.y, floatingMeshPosition.z);
				renderer.populateUniformBufferMatrix4s(entry.transformBufferID, Span<const Matrix4d>(&modelMatrix, 1));
			}

			for (const RenderVoxelDoorDrawCallsEntry &entry : renderChunk.doorDrawCallsEntries)
			{
				Matrix4d doorModelMatrices[VoxelDoorUtils::FACE_COUNT];

				const ArenaDoorType doorType = entry.doorType;
				for (int i = 0; i < entry.drawCallCount; i++)
				{
					const VoxelInt3 doorVoxel = entry.voxel;
					const int doorFaceIndex = entry.doorFaceIndices[i];
					const WorldDouble3 doorMeshPosition = MakeVoxelMeshPosition(chunkPos, entry.voxel, ceilingScale);
					const double doorAnimPercent = VoxelDoorUtils::getAnimPercentOrZero(doorVoxel.x, doorVoxel.y, doorVoxel.z, voxelChunk);
					doorModelMatrices[i] = MakeDoorFaceModelMatrix(doorType, doorFaceIndex, doorMeshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent);
				}

				renderer.populateUniformBufferMatrix4s(entry.transformBufferID, doorModelMatrices);
			}
		}

		// Update animating doors.
		// @todo can we get rid of this and just rely on the dirty draw call updating below?
		Span<const VoxelInt3> dirtyDoorAnimInstVoxels = voxelChunk.dirtyDoorAnimInstPositions;
		for (const VoxelInt3 doorVoxel : dirtyDoorAnimInstVoxels)
		{
			VoxelDoorDefID doorDefID;
			if (!voxelChunk.tryGetDoorDefID(doorVoxel.x, doorVoxel.y, doorVoxel.z, &doorDefID))
			{
				DebugLogErrorFormat("Expected door def ID at (%s).", doorVoxel.toString().c_str());
				continue;
			}

			const VoxelDoorDefinition &doorDef = voxelChunk.doorDefs[doorDefID];
			const ArenaDoorType doorType = doorDef.type;
			const WorldDouble3 doorMeshPosition = MakeVoxelMeshPosition(voxelChunk.position, doorVoxel, ceilingScale);
			const double doorAnimPercent = VoxelDoorUtils::getAnimPercentOrZero(doorVoxel.x, doorVoxel.y, doorVoxel.z, voxelChunk);

			Span<const RenderVoxelDoorDrawCallsEntry> doorDrawCallsEntries = renderChunk.doorDrawCallsEntries;
			int doorDrawCallsEntryIndex = doorDrawCallsEntries.findIndex(
				[doorVoxel](const RenderVoxelDoorDrawCallsEntry &entry)
			{
				return entry.voxel == doorVoxel;
			});

			const RenderVoxelDoorDrawCallsEntry &doorDrawCallsEntry = doorDrawCallsEntries[doorDrawCallsEntryIndex];
			const UniformBufferID doorTransformBufferID = doorDrawCallsEntry.transformBufferID;
			const Matrix4d doorFaceModelMatrices[] =
			{
				MakeDoorFaceModelMatrix(doorType, 0, doorMeshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent),
				MakeDoorFaceModelMatrix(doorType, 1, doorMeshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent),
				MakeDoorFaceModelMatrix(doorType, 2, doorMeshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent),
				MakeDoorFaceModelMatrix(doorType, 3, doorMeshPosition, floatingOriginPoint, ceilingScale, doorAnimPercent)
			};

			renderer.populateUniformBufferMatrix4s(doorTransformBufferID, doorFaceModelMatrices);
		}

		const VoxelFaceCombineChunk &faceCombineChunk = voxelFaceCombineChunkManager.getChunkAtPosition(chunkPos);
		Span<const VoxelFaceCombineResultID> dirtyFaceCombineResultIDs = faceCombineChunk.dirtyIDs;

		// Update draw calls of dirty voxels.
		// - @todo: there is some double/triple updating possible here, maybe optimize.
		Span<const VoxelInt3> dirtyShapeDefVoxels = voxelChunk.dirtyShapeDefPositions;
		Span<const VoxelInt3> dirtyFaceActivationVoxels = voxelChunk.dirtyFaceActivationPositions;
		Span<const VoxelInt3> dirtyDoorVisInstVoxels = voxelChunk.dirtyDoorVisInstPositions;
		Span<const VoxelInt3> dirtyFadeAnimInstVoxels = voxelChunk.dirtyFadeAnimInstPositions;

		// @todo all these dirty lists should be one list of DirtyVoxelFlags instead

		if ((dirtyFaceCombineResultIDs.getCount() > 0) || (renderChunk.combinedFaceCeilingScale != ceilingScale))
		{
			renderChunk.combinedFaceBatchesDirty = true;
		}

		this->clearChunkNonCombinedVoxelDrawCalls(renderChunk, dirtyShapeDefVoxels, renderer);
		this->clearChunkNonCombinedVoxelDrawCalls(renderChunk, dirtyFaceActivationVoxels, renderer);
		this->clearChunkNonCombinedVoxelDrawCalls(renderChunk, dirtyDoorAnimInstVoxels, renderer);
		this->clearChunkNonCombinedVoxelDrawCalls(renderChunk, dirtyDoorVisInstVoxels, renderer);
		this->clearChunkNonCombinedVoxelDrawCalls(renderChunk, dirtyFadeAnimInstVoxels, renderer);

		if (renderChunk.combinedFaceBatchesDirty)
		{
			this->rebuildChunkCombinedFaceBatches(renderChunk, floatingOriginPoint, voxelChunk, faceCombineChunk, voxelChunkManager, ceilingScale, renderer);
			renderChunk.combinedFaceBatchesDirty = false;
		}

		this->updateChunkDiagonalVoxelDrawCalls(renderChunk, dirtyShapeDefVoxels, floatingOriginPoint, voxelChunk, voxelChunkManager, ceilingScale, renderer);
		this->updateChunkDiagonalVoxelDrawCalls(renderChunk, dirtyFaceActivationVoxels, floatingOriginPoint, voxelChunk, voxelChunkManager, ceilingScale, renderer);
		this->updateChunkDiagonalVoxelDrawCalls(renderChunk, dirtyFadeAnimInstVoxels, floatingOriginPoint, voxelChunk, voxelChunkManager, ceilingScale, renderer);

		this->updateChunkDoorVoxelDrawCalls(renderChunk, dirtyShapeDefVoxels, floatingOriginPoint, voxelChunk, voxelChunkManager, ceilingScale, renderer);
		this->updateChunkDoorVoxelDrawCalls(renderChunk, dirtyDoorAnimInstVoxels, floatingOriginPoint, voxelChunk, voxelChunkManager, ceilingScale, renderer);
		this->updateChunkDoorVoxelDrawCalls(renderChunk, dirtyDoorVisInstVoxels, floatingOriginPoint, voxelChunk, voxelChunkManager, ceilingScale, renderer);

		Span<const Matrix4d> chunkModelMatrices(transformHeap.pool.values.get(), transformHeap.pool.capacity);
		renderer.populateUniformBufferMatrix4s(transformHeap.uniformBufferID, chunkModelMatrices);
	}

	this->rebuildDrawCallsList(voxelFrustumCullingChunkManager);
}

void RenderVoxelChunkManager::endFrame()
{

}

void RenderVoxelChunkManager::unloadScene(Renderer &renderer)
{
	this->textures.clear();
	this->clearTextureAtlases();
	this->chasmFloorTextures.clear();
	this->chasmTextureKeys.clear();

	// Free vertex/attribute/index buffer IDs.
	for (int i = static_cast<int>(this->activeChunks.size()) - 1; i >= 0; i--)
	{
		ChunkPtr &chunkPtr = this->activeChunks[i];
		chunkPtr->freeBuffers(renderer);
		this->recycleChunk(i);
	}

	for (RenderMaterial &material : this->materials)
	{
		if (material.id >= 0)
		{
			renderer.freeMaterial(material.id);
		}
	}

	this->materials.clear();
	this->drawCallsCache.clear();
}
