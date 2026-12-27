/* Assimp model, ready to draw */
#pragma once

#include <string>
#include <cstdint>
#include <vector>
#include <memory>
#include <span>
#include <unordered_map>

#include <glm/glm.hpp>

#include "../vulkan/Texture.h"
#include "AssimpMesh.h"
#include "AssimpNode.h"
#include "AssimpAnimClip.h"
#include "../vulkan/VertexBuffer.h"
#include "../vulkan/IndexBuffer.h"
#include "../vulkan/ShaderStorageBuffer.h"
#include "ModelSettings.h"
#include "InstanceSettings.h"
#include "../tools/AABB.h"

#include "../vulkan/VkRenderData.h"
#include "../vulkan/InstanceDrawRange.h"

class AssimpModel {
  public:
    bool loadModel(VkRenderData &renderData, std::string modelFilename, unsigned int extraImportFlags = 0);
    glm::mat4 getRootTranformationMatrix();

    void draw(VkRenderData &renderData, bool selectionModeActive);
    void drawInstanced(VkRenderData &renderData, std::span<const InstanceDrawRange> ranges, bool selectionModeActive);
    void drawInstancedNoMorphAnims(VkRenderData &renderData, std::span<const InstanceDrawRange> ranges, bool selectionModeActive);
    void drawInstancedMorphAnims(VkRenderData &renderData, std::span<const InstanceDrawRange> ranges, bool selectionModeActive);
    unsigned int getTriangleCount();

    std::string getModelFileName();
    std::string getModelFileNamePath();

    bool hasAnimations();
    const std::vector<std::shared_ptr<AssimpAnimClip>>& getAnimClips();
    float getMaxClipDuration();

    const std::vector<std::shared_ptr<AssimpNode>>& getNodeList();
    const std::unordered_map<std::string, std::shared_ptr<AssimpNode>>& getNodeMap();

    const std::vector<std::shared_ptr<AssimpBone>>& getBoneList();
    const std::vector<std::string> getBoneNameList();

    VkShaderStorageBufferData& getBoneMatrixOffsetBuffer();
    VkShaderStorageBufferData& getBoneParentBuffer();
    VkShaderStorageBufferData& getAnimLookupBuffer();

    const std::vector<int32_t>& getBoneParentIndexList() const noexcept { return mBoneParentIndexList; }

    void setModelSettings(ModelSettings settings);
    ModelSettings& getModelSettings();

    VkDescriptorSet& getTransformDescriptorSet();
    VkDescriptorSet& getMatrixMultDescriptorSet();

    // Mesh bounds for editor drawing and spatial queries; not a collider.
    AABB getVisualBounds(const glm::mat4& worldTransform) const;

    bool hasAnimMeshes();
    unsigned int getAnimMeshVertexSize();

    bool hasHeadMovementAnimationsMapped();

    glm::mat4 getBoneOffsetMatrix(int boneId);
    glm::mat4 getInverseBoneOffsetMatrix(int boneId);

    void setIkNodeChain(int footId, int effektorNode, int targetNode);

    void setAsNavigationTarget(bool value);
    bool isNavigationTarget();

    const PhysXSettings& getPhysXSettings() const { return mModelSettings.isPhysX; }

    void setManualAABBPhysX(const glm::vec3& minPos, const glm::vec3& maxPos);

    void setCapsuleDimensionsPhysX(glm::vec2 dimensions);
    void setCapsuleOffsetPhysX(glm::vec3 offset);
    void setCapsuleSegmentsPhysX(glm::ivec2 segments);

    glm::vec2 getCapsuleDimensionsPhysX();
    glm::vec3 getCapsuleOffsetPhysX();
    glm::ivec2 getCapsuleSegmentsPhysX();

    void cleanup(VkRenderData &renderData);

private:
    friend struct HeadlessAnimationFixture;

    void processNode(VkRenderData &renderData, std::shared_ptr<AssimpNode> node, aiNode* aNode, const aiScene* scene, std::string assetDirectory);
    void createNodeList(std::shared_ptr<AssimpNode> node, std::shared_ptr<AssimpNode> newNode, std::vector<std::shared_ptr<AssimpNode>> &list);
    void drawInstanced(VkRenderData &renderData, int bufferIndex, std::span<const InstanceDrawRange> ranges, bool selectionModeActive, bool drawMorphMeshes);

    bool createDescriptorSet(VkRenderData &renderData);

    unsigned int mTriangleCount = 0;
    unsigned int mVertexCount = 0;

    float mMaxClipDuration = 0.0f;

    /* store the root node for direct access */
    std::shared_ptr<AssimpNode> mRootNode = nullptr;
    /* a map to find the node by name */
    std::unordered_map<std::string, std::shared_ptr<AssimpNode>> mNodeMap{};
    /* and a 'flat' map to keep the order of insertation  */
    std::vector<std::shared_ptr<AssimpNode>> mNodeList{};

    std::vector<VkMesh> mModelMeshes{};
    glm::vec3 mVisualBoundsMin{0.0f};
    glm::vec3 mVisualBoundsMax{0.0f};

    std::vector<std::shared_ptr<AssimpBone>> mBoneList;
    std::vector<std::string> mBoneNameList{};

    std::vector<glm::mat4> mBoneOffsetMatricesList{};
    std::vector<glm::mat4> mInverseBoneOffsetMatricesList{};

    std::vector<std::shared_ptr<AssimpAnimClip>> mAnimClips{};

    std::vector<VkVertexBufferData> mVertexBuffers{};
    std::vector<VkIndexBufferData> mIndexBuffers{};

    VkShaderStorageBufferData mShaderBoneParentBuffer{};
    std::vector<int32_t> mBoneParentIndexList{};

    VkShaderStorageBufferData mShaderBoneMatrixOffsetBuffer{};
    VkShaderStorageBufferData mInverseBoneMatrixOffsetBuffer{};
    VkShaderStorageBufferData mAnimLookupBuffer{};

    /* per-model-and-node adjustments for the spheres */

    // map textures to external or internal texture names
    std::unordered_map<std::string, VkTextureData> mTextures{};
    VkTextureData mPlaceholderTexture{};
    VkTextureData mWhiteTexture{};

    glm::mat4 mRootTransformMatrix = glm::mat4(1.0f);

    ModelSettings mModelSettings{};

    unsigned int mNumAnimatedMeshes = 0;
    unsigned int mAnimatedMeshVertexSize = 0;
    VkShaderStorageBufferData mAnimMeshVerticesBuffer{};

    VkDescriptorSet mTransformPerModelDescriptorSet = VK_NULL_HANDLE;
    VkDescriptorSet mMatrixMultPerModelDescriptorSet = VK_NULL_HANDLE;

    VkDescriptorSet mMorphAnimPerModelDescriptorSet = VK_NULL_HANDLE;
};
