/* Assimp model, ready to draw */
#pragma once

#include <string>
#include <vector>
#include <memory>
#include <map>
#include <unordered_map>

#include <glm/glm.hpp>

#include "../vulkan/Texture.h"
#include "AssimpMesh.h"
#include "AssimpNode.h"
#include "AssimpAnimClip.h"
#include "../vulkan/VertexBuffer.h"
#include "../vulkan/IndexBuffer.h"
#include "../vulkan/ShaderStorageBuffer.h"
#include "LevelSettings.h"
#include "../tools/AABB.h"

#include "../vulkan/VkRenderData.h"

class AssimpLevel {
  public:
    bool loadLevel(VkRenderData &renderData, std::string levelFilename, unsigned int extraImportFlags = 0,
        bool boundedPlayImport = false);

    void draw(VkRenderData &renderData);
    unsigned int getTriangleCount();

    void updateLevelRootMatrix();
    glm::mat4 getWorldTransformMatrix();
    glm::mat4 getNormalTransformMatrix();

    std::string getLevelFileName();
    std::string getLevelFileNamePath();

    LevelSettings getLevelSettings();
    const std::string& getMeshMaterial(std::size_t mesh) const { return mMeshMaterials.at(mesh); }
    const AudioSurface* getAudioSurface(const std::string& material) const {
      const auto it = mLevelSettings.lsAudioSurfaces.find(material);
      return it == mLevelSettings.lsAudioSurfaces.end() ? nullptr : &it->second;
    }
    void setLevelSettings(LevelSettings settings);

    void generateAABB();
    AABB getAABB();

    std::vector<VkMesh>& getLevelMeshes();

    void cleanup(VkRenderData &renderData);

    uint64_t id;

private:
    void processNode(VkRenderData &renderData, std::shared_ptr<AssimpNode> node, aiNode* aNode, const aiScene* scene, std::string assetDirectory);
    bool createDescriptorSet(VkRenderData &renderData);

    unsigned int mTriangleCount = 0;
    unsigned int mVertexCount = 0;

    glm::mat4 mLocalTranslationMatrix = glm::mat4(1.0f);
    glm::mat4 mLocalRotationMatrix = glm::mat4(1.0f);
    glm::mat4 mLocalScaleMatrix = glm::mat4(1.0f);
    glm::mat4 mLocalSwapAxisMatrix = glm::mat4(1.0f);

    glm::mat4 mLocalTransformMatrix = glm::mat4(1.0f);
    glm::mat4 mNormalTransformMatrix = glm::mat4(1.0f);

    glm::mat4 mLevelRootMatrix = glm::mat4(1.0f);

    /* store the root node for direct access */
    std::shared_ptr<AssimpNode> mRootNode = nullptr;
    std::vector<std::shared_ptr<AssimpNode>> mNodeList{};

    glm::mat4 mRootTransformMatrix = glm::mat4(1.0f);
    LevelSettings mLevelSettings{};

    std::vector<VkMesh> mLevelMeshes{};
    std::vector<std::string> mMeshMaterials;
    std::vector<VkVertexBufferData> mVertexBuffers{};
    std::vector<VkIndexBufferData> mIndexBuffers{};

    // map textures to external or internal texture names
    std::unordered_map<std::string, VkTextureData> mTextures{};
    VkTextureData mPlaceholderTexture{};

    AABB mLevelAABB{};
};
