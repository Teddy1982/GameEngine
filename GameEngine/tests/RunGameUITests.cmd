@echo off
setlocal
if not defined VULKAN_SDK exit /b 1
where cl.exe >nul 2>nul || exit /b 1
set "ROOT=%~dp0.."
set "BUILD=%TEMP%\GameEngine-UI-%RANDOM%-%RANDOM%"
mkdir "%BUILD%" || exit /b 1
pushd "%BUILD%" || exit /b 1
cl /nologo /std:c++20 /EHsc /MDd /D YAML_CPP_STATIC_DEFINE /D GLM_ENABLE_EXPERIMENTAL /I"%VULKAN_SDK:\=/%/Include" /I"%ROOT%\libs\yaml-cpp\include" /I"%ROOT%\libs\glfw\include" /I"%ROOT%\libs\assimp\include" /I"%ROOT%\libs\FidelityFX-CACAO\inc" /I"%ROOT%\vkb" /I"%ROOT%\vma" /I"%ROOT%\include" /I"%ROOT%\imgui" "%ROOT%\tests\GameUITests.cpp" "%ROOT%\src\ui\GameUI.cpp" "%ROOT%\src\ui\GameUIYaml.cpp" "%ROOT%\src\tools\SceneObjectIds.cpp" /Fe:GameUITests.exe "%ROOT%\libs\yaml-cpp\lib\yaml-cppd.lib" ole32.lib
if errorlevel 1 exit /b 1
GameUITests.exe "%ROOT%\projects\demo\Assets\Scenes\GameUIPreview.scene.yml" "%ROOT%\config\GameUIDemo.acfg"
exit /b %ERRORLEVEL%
