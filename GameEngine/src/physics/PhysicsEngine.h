#pragma once

#include <PxPhysicsAPI.h>

class PhysicsEngine {
public:
    bool init();
    void update(float deltaTime);
    void cleanup();

    physx::PxPhysics* getPhysics() const {
        return mPhysics;
    }

    physx::PxScene* getScene() const {
        return mScene;
    }

    physx::PxMaterial* getMaterial() const {
        return mMaterial;
    }

private:
    physx::PxDefaultAllocator mAllocator;
    physx::PxDefaultErrorCallback mErrorCallback;

    physx::PxFoundation* mFoundation = nullptr;
    physx::PxPhysics* mPhysics = nullptr;
    physx::PxScene* mScene = nullptr;

    physx::PxDefaultCpuDispatcher* mDispatcher = nullptr;
    physx::PxMaterial* mMaterial = nullptr;

    float mAccumulator = 0.0f;

    static constexpr float FIXED_TIMESTEP =
        1.0f / 60.0f;
};