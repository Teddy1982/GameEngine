@echo off
setlocal
if not defined VULKAN_SDK (
    echo Set VULKAN_SDK to your Vulkan SDK directory.
    exit /b 1
)
where cl.exe >nul 2>nul || (
    echo Run this from an x64 Visual Studio Native Tools Command Prompt.
    exit /b 1
)
set "ROOT=%~dp0.."
set "BUILD=%TEMP%\GameEngine-ScriptingTests-%RANDOM%-%RANDOM%"
mkdir "%BUILD%" || exit /b 1
pushd "%BUILD%" || exit /b 1
cl /nologo /std:c++20 /EHsc /MDd /Gy /D YAML_CPP_STATIC_DEFINE /D GLM_ENABLE_EXPERIMENTAL ^
    /I"%VULKAN_SDK:\=/%/Include" /I"%ROOT%\libs\yaml-cpp\include" /I"%ROOT%\libs\glfw\include" ^
    /I"%ROOT%\libs\FidelityFX-CACAO\inc" /I"%ROOT%\libs\assimp\include" /I"%ROOT%\include" /I"%ROOT%\imgui" /I"%ROOT%\vkb" /I"%ROOT%\vma" ^
    "%ROOT%\tests\ScriptingTests.cpp" "%ROOT%\tests\HeadlessModelAccessors.cpp" "%ROOT%\src\scripting\ScriptRuntime.cpp" "%ROOT%\src\scripting\ScriptDebugDraw.cpp" ^
    "%ROOT%\src\scripting\SaveStore.cpp" "%ROOT%\src\scripting\InputActions.cpp" "%ROOT%\src\scripting\ProjectScripts.cpp" "%ROOT%\src\scripting\VisualStudioScripts.cpp" "%ROOT%\src\scripting\ScriptBuildConsole.cpp" ^
    "%ROOT%\src\model\AssimpSettingsContainer.cpp" "%ROOT%\src\model\AssimpInstance.cpp" "%ROOT%\src\model\AssimpAnimClip.cpp" ^
    "%ROOT%\src\model\AssimpAnimChannel.cpp" "%ROOT%\src\model\AssimpBone.cpp" "%ROOT%\src\tools\Camera.cpp" "%ROOT%\src\tools\PlayCameras.cpp" ^
    "%ROOT%\src\tools\GroundNavigation.cpp" ^
    "%ROOT%\src\tools\SceneObjectIds.cpp" "%ROOT%\src\tools\PlaySceneAssets.cpp" "%ROOT%\src\ui\GameUI.cpp" "%ROOT%\src\ui\GameUIYaml.cpp" "%ROOT%\src\tools\PrefabAssets.cpp" "%ROOT%\src\tools\Logger.cpp" /Fe:ScriptingTests.exe "%ROOT%\libs\yaml-cpp\lib\yaml-cppd.lib" ole32.lib /link /OPT:REF
if errorlevel 1 exit /b 1
set "PHYSX=%ROOT%\libs\physx"
set "STEAMAUDIO=%ROOT%\libs\steamaudio_4.8.1"
cl /nologo /std:c++20 /EHsc /MDd /Gy /D GAMEENGINE_PHYSX /D GLM_ENABLE_EXPERIMENTAL ^
    /I"%VULKAN_SDK:\=/%/Include" /I"%STEAMAUDIO%\include" /I"%PHYSX%\include" /I"%ROOT%\libs\glfw\include" ^
    /I"%ROOT%\libs\FidelityFX-CACAO\inc" /I"%ROOT%\libs\assimp\include" /I"%ROOT%\include" /I"%ROOT%\imgui" /I"%ROOT%\vkb" /I"%ROOT%\vma" ^
    "%ROOT%\tests\PhysicsScriptingTests.cpp" "%ROOT%\src\model\PhysXWorld.cpp" "%ROOT%\src\model\PhysXBoundaryModel.cpp" ^
    "%ROOT%\src\model\CapsuleModel.cpp" "%ROOT%\src\model\SphereModel.cpp" "%ROOT%\src\tools\AABB.cpp" ^
    "%ROOT%\src\scripting\ScriptInstanceActor.cpp" "%ROOT%\src\tools\AudioManager.cpp" "%ROOT%\src\tools\Miniaudio.cpp" ^
    HeadlessModelAccessors.obj SceneObjectIds.obj GroundNavigation.obj GameUI.obj ole32.lib ScriptRuntime.obj ScriptDebugDraw.obj AssimpInstance.obj AssimpAnimClip.obj Camera.obj PrefabAssets.obj ^
    AssimpAnimChannel.obj AssimpBone.obj Logger.obj /Fe:PhysicsScriptingTests.exe /link /OPT:REF /LIBPATH:"%PHYSX%\debug\lib" ^
    SaveStore.obj "%ROOT%\libs\yaml-cpp\lib\yaml-cppd.lib" "%STEAMAUDIO%\lib\windows-x64\phonon.lib" ^
    PhysX_64.lib PhysXCommon_64.lib PhysXFoundation_64.lib PhysXExtensions_static_64.lib
if errorlevel 1 exit /b 1
set "PATH=%PHYSX%\debug\bin;%STEAMAUDIO%\lib\windows-x64;%PATH%"
PhysicsScriptingTests.exe
if errorlevel 1 exit /b 1
ScriptingTests.exe "%ROOT%" "%BUILD%\Fixtures" %1
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
