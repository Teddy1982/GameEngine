#include "ScriptBehaviour.h"
#include "ScriptModule.h"

namespace {
    class SceneSwitch final : public scripting::ScriptBehaviour {
    public:
        void OnStart(scripting::ScriptContext& context) override {
            if (!context.GetProperty<bool>("SpawnPersistentMarker").value_or(false) ||
                context.FindGameObject("PersistentSceneMarker")) return;
            const glm::vec3 at{1.5f, 0, 0};
            if (context.GetProperty<bool>("UsePersistentPrefabTree").value_or(false))
                mMarker = context.Scene().Instantiate("VoxelGroup.prefab", at);
            else mMarker = context.Scene().Spawn(scripting::ModelAssetReference{"Models/Voxel/Voxel.glb"}, at);
        }
        void OnUpdate(scripting::ScriptContext& context, float) override { Update(context); }
        void OnPausedUpdate(scripting::ScriptContext& context, float) override { Update(context); }
    private:
        scripting::GameObjectId mMarker;
        void Update(scripting::ScriptContext& context) {
            const auto scene = context.Scene();
            if (mMarker) {
                if (scene.SetPersistent(mMarker)) context.GameObject().SetGameObjectName(mMarker, "PersistentSceneMarker");
                else context.Debug().LogWarning("Persistent marker is unavailable or has unsupported scene-bound settings.");
                mMarker = {};
            }
            const auto state = scene.GetSceneLoadState();
            const bool loading = state == scripting::ScriptSceneLoadState::Queued ||
                                 state == scripting::ScriptSceneLoadState::Preparing;
            if (const auto bar = context.UI().Find("SceneLoadingBar")) {
                context.UI().SetUIProgressBarMax(bar, 1.0f);
                context.UI().SetUIProgressBarValue(bar, scene.GetSceneLoadingProgress());
                context.UI().SetUIVisible(bar, loading);
            }
            // GLFW_KEY_F6; raw key keeps this demo independent of an action catalog.
            if (loading || !context.Input().IsKeyPressed(295)) return;
            const auto destination = context.GetProperty<std::string>("Destination").value_or("SceneCheckpoint");
            if (!scene.LoadSceneAsync(destination))
                context.Debug().Log("Scene request rejected; check the Play scene and resident assets.");
        }
    };
}
GAMEENGINE_SCRIPT(SceneSwitch, SceneSwitch, "Example.SceneSwitch", "Scene Switch",
    { {"Destination", std::string("SceneCheckpoint")}, {"SpawnPersistentMarker", false}, {"UsePersistentPrefabTree", false} })