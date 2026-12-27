#pragma once

#include <string>
#include <map>
#include <memory>
#include <vector>
#include <utility>
#include <glm/glm.hpp>

#include "AssimpModel.h"
#include "AssimpNode.h"
#include "AssimpBone.h"
#include "InstanceSettings.h"
#include "../octree/BoundingBox3D.h"

class AssimpInstance {
  public:
    AssimpInstance(std::shared_ptr<AssimpModel> model, glm::vec3 position = glm::vec3(0.0f), glm::vec3 rotation = glm::vec3(0.0f), float modelScale = 1.0f);
    // Set once before publication. Generic settings changes (including Undo) cannot change identity.
    bool initializeSceneObjectId(std::string_view key);
    const std::string& getSceneObjectId() const noexcept { return mSceneObjectId; }
    const auto& getPrefabLink() const noexcept { return mInstanceSettings.isPrefabLink; }
    const std::string& getSceneParentId() const noexcept { return mInstanceSettings.isSceneParentId; }
    bool supportsAuthoredParenting() const;

    std::shared_ptr<AssimpModel> getModel();
    glm::vec3 getWorldPosition();
    glm::mat4 getWorldTransformMatrix();
    void updateModelRootMatrix();

    void setWorldPosition(glm::vec3 position);
    void setRotation(glm::vec3 rotation);
    void setScale(float scale);
    void setHierarchyWorldPose(const scripting::ScriptObjectTransform& pose) noexcept;
    void setSwapYZAxis(bool value);

    glm::vec3 getRotation();
    float getScale();
    void setScriptAnimationSpeed(float multiplier) { mScriptAnimationSpeed = multiplier; }
    void setScriptAnimationPaused(bool paused) { mScriptAnimationPaused = paused; }
    bool playScriptAnimation(unsigned clip, bool loop, float transition = 0);
    bool playNamedScriptAnimation(std::string_view name, bool loop, float transition);
    std::optional<float> animationDuration(std::string_view name) const;
    std::optional<scripting::ScriptAnimationInfo> animationInfo() const;
    bool seekScriptAnimation(float seconds);
    std::optional<scripting::ScriptBonePose> getScriptBonePose(std::string_view name) const;
    scripting::ScriptAnimationState getScriptAnimationState() const;
    void resetScriptAnimation();
    bool getSwapYZAxis();

    glm::vec3 get2DRotationVector();

    void setInstanceSettings(InstanceSettings settings);
    InstanceSettings getInstanceSettings();
    navigation::FollowerSettings getScriptNavigationSettings() const { return mInstanceSettings.isScriptNavigation; }
    const scripting::ScriptSettings& getScriptSettings() const { return mInstanceSettings.isScripting; }
    const AudioSourceSettingsMap& getAudioSources() const { return mInstanceSettings.isAudioSources; }
    const auto& getAudioAnimationMarkers() const { return mInstanceSettings.isAudioAnimationMarkers; }
    moveState getAudioMoveState() const { return mAnimState == animationState::playIdleWalkRun ? mInstanceSettings.isMoveState : mActionMoveState; }
    bool isAudioMoving() const { return glm::dot(mInstanceSettings.isSpeed, mInstanceSettings.isSpeed) > 0.01f; }
    bool isAudioGrounded() const { return mInstanceSettings.isInstanceOnGround; }
    unsigned getAudioClip() const { return mInstanceSettings.isAnimBlendFactor >= 0.5f ? mInstanceSettings.isSecondAnimClipNr : mInstanceSettings.isFirstAnimClipNr; }
    float getAudioClipTime() const { return mInstanceSettings.isAnimBlendFactor >= 0.5f ? mInstanceSettings.isSecondClipAnimPlayTimePos : mInstanceSettings.isFirstClipAnimPlayTimePos; }

    int getInstanceIndexPosition();
    int getInstancePerModelIndexPosition();
    void setInstanceIndexPosition(int index) { mInstanceSettings.isInstanceIndexPosition = index; }
    void setInstancePerModelIndexPosition(int index) { mInstanceSettings.isInstancePerModelIndexPosition = index; }
    void setObjectName(std::string name) { mInstanceSettings.isObjectName = std::move(name); }

    void blendIdleWalkRunAnimation(float deltaTime);
    void playIdleWalkRunAnimation();
    animationState getAnimState();

    void blendActionAnimation(float deltaTime, bool backwards = false);
    void playActionAnimation();

    void updateAnimation(float deltaTime, std::vector<scripting::ScriptAnimationEvent>* events = nullptr);
    void updateInstanceState(moveState state, moveDirection dir);
    void updateInstanceSpeed(float deltaTime);
    void updateInstancePosition(float deltaTime);
    void setNextInstanceState(moveState state);

    void rotateInstance(float angle);
    void rotateInstance(glm::vec3 angles);
    void rotateTo(glm::vec3 targetPos, float deltaTime);

    void setForwardSpeed(float speed);
    void stopInstance();

    BoundingBox3D getBoundingBox();
    void setBoundingBox(BoundingBox3D box);

    void setFaceAnim(faceAnimation faceAnim);
    void setFaceAnimWeight(float weight);

    void setHeadAnim(glm::vec2 leftRightUpDownValues);

    void setInstanceOnGround(bool value);

    void setCurrentGroundTriangleIndex(int index);
    int getCurrentGroundTriangleIndex();
    void setNeighborGroundTriangleIndices(std::vector<int> indices);

    void setNavigationEnabled(bool value);
    bool isNavigationEnabled();

    void setPathStartTriIndex(int index);
    void setPathTargetTriIndex(int index);
    int getPathTargetTriIndex();
    void setPathTargetInstanceId(int instanceId);

    void setPathToTarget(std::vector<int> indices);
    std::vector<int> getPathToTarget();

    glm::vec3 getRequestedMovementDelta(float deltaTime) const;
    void applyInstanceMovementDelta(const glm::vec3& delta);

    std::uint64_t id = 0;
    bool scriptOwnsVelocity = false;
    bool scriptPhysicsRotation = false; // Dynamic box angular motion drives visible orientation.
    bool scriptNavigationOwned = false; // Opt-in path follower excludes legacy movement.
    bool scriptKinematicPose = false; // Explicit kinematic movement owns the visual target.
    unsigned getGameplayLayer() const { return scriptLayer.value_or(mInstanceSettings.isGameplay.layer); }
    std::optional<unsigned> scriptLayer;
    bool scriptParented = false; // Runtime owns this child's world pose.
    glm::vec3 scriptMaterialColor{1.0f}; // Play-only RGB multiplier, never serialized.
    bool scriptModelVisible = true; // Play-only draw flag; not copied via InstanceSettings.
    bool scriptInactive = false; // Play-only; separate from serialized settings.

private:
    std::shared_ptr<AssimpModel> mAssimpModel = nullptr;

    std::string mSceneObjectId;
    InstanceSettings mInstanceSettings{};

    glm::mat4 mLocalTranslationMatrix = glm::mat4(1.0f);
    glm::mat4 mLocalRotationMatrix = glm::mat4(1.0f);
    glm::mat4 mLocalScaleMatrix = glm::mat4(1.0f);
    glm::mat4 mLocalSwapAxisMatrix = glm::mat4(1.0f);

    glm::mat4 mLocalTransformMatrix = glm::mat4(1.0f);

    glm::mat4 mInstanceRootMatrix = glm::mat4(1.0f);
    glm::mat4 mModelRootMatrix = glm::mat4(1.0f);

    /* calculated via glm::length */
    const float MAX_ACCEL = 4.0f;
    const float MAX_ABS_SPEED = 1.0f;
    const float MIN_STOP_SPEED = 0.01f;
    const float GRAVITY_CONSTANT = 9.81f;

    float mMaxInstanceSpeed = MAX_ABS_SPEED;

    moveDirection mPrevMoveDirection = moveDirection::none;

    moveState mNextMoveState = moveState::idle;
    moveState mActionMoveState = moveState::idle;

    float mScriptAnimationSpeed = 1.0f;
    bool mScriptAnimationPaused = false, mScriptAnimationLoop = true;
    struct ExplicitClip {
      unsigned index;
      double seconds, duration;
      bool loop, atStart = true, finished = false;
    };
    std::optional<ExplicitClip> mScriptClip;
    struct ClipFade { unsigned source; float sourceFrame, elapsed, duration; };
    std::optional<ClipFade> mScriptClipFade;
    void publishScriptPose();
    void advanceScriptClip(double seconds, std::vector<scripting::ScriptAnimationEvent>* events);
    struct AnimationValues { unsigned a, b; float ta, tb, blend; };
    std::optional<AnimationValues> mSavedScriptAnimation;
    bool mAnimRestarted = false;

    animationState mAnimState = animationState::playIdleWalkRun;
    void updateAnimStateMachine(float deltaTime);

    BoundingBox3D mBoundingBox{};
};
