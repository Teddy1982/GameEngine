#include "PhysicsEngine.h"
#include <algorithm>

using namespace physx;

bool PhysicsEngine::init() {

    mFoundation = PxCreateFoundation(
        PX_PHYSICS_VERSION,
        mAllocator,
        mErrorCallback
    );

    if (!mFoundation)
        return false;

    mPhysics = PxCreatePhysics(
        PX_PHYSICS_VERSION,
        *mFoundation,
        PxTolerancesScale()
    );

    if (!mPhysics) {
        cleanup();
        return false;
    }

    PxSceneDesc sceneDesc(
        mPhysics->getTolerancesScale()
    );

    // Schwerkraft entlang der Y-Achse
    sceneDesc.gravity = PxVec3(
        0.0f, -9.81f, 0.0f
    );

    // Zwei Worker-Threads
    mDispatcher = PxDefaultCpuDispatcherCreate(2);

    if (!mDispatcher) {
        cleanup();
        return false;
    }

    sceneDesc.cpuDispatcher = mDispatcher;

    sceneDesc.filterShader =
        PxDefaultSimulationFilterShader;

    mScene = mPhysics->createScene(sceneDesc);

    if (!mScene) {
        cleanup();
        return false;
    }

    // Statische Reibung, dynamische Reibung,
    // Elastizität
    mMaterial = mPhysics->createMaterial(
        0.5f,
        0.5f,
        0.2f
    );

    if (!mMaterial) {
        cleanup();
        return false;
    }

    return true;
}

void PhysicsEngine::update(float deltaTime) {

    if (!mScene)
        return;

    mAccumulator += std::clamp(
        deltaTime, 0.0f, 0.25f
    );

    while (mAccumulator >= FIXED_TIMESTEP) {

        mScene->simulate(FIXED_TIMESTEP);

        mScene->fetchResults(true);

        mAccumulator -= FIXED_TIMESTEP;
    }
}

void PhysicsEngine::cleanup() {

    if (mScene) {
        mScene->release();
        mScene = nullptr;
    }

    if (mDispatcher) {
        mDispatcher->release();
        mDispatcher = nullptr;
    }

    if (mMaterial) {
        mMaterial->release();
        mMaterial = nullptr;
    }

    if (mPhysics) {
        mPhysics->release();
        mPhysics = nullptr;
    }

    if (mFoundation) {
        mFoundation->release();
        mFoundation = nullptr;
    }

    mAccumulator = 0.0f;
}