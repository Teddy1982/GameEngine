# SSAO (AMD FidelityFX CACAO)

In the editor, open **View > SSAO** and check **Enable SSAO**. Settings take effect on the next rendered frame. **Show occlusion only** displays the mask (white is unoccluded). The effect runs on perspective cameras and is off by default. It is a view setting, not stored in `.acfg` files.

The Vulkan pass reads the scene's depth and encoded view-space normals within the docked viewport, optionally reconstructs normals from depth, and runs CACAO at native or half resolution. It composites the mask before the editor overlays. Vulkan 1.1, a graphics queue with compute support, extended storage image formats and extended image gather are required. The engine uses CACAO's 32-bit shaders.

## Rebuilding the shaders

From the `GameEngine` project directory, with `VULKAN_SDK` pointing to an SDK with DXC and `glslc`:

```powershell
.\libs\FidelityFX-CACAO\src\compileCACAO.ps1
.\shader\build-assimp-lighting.ps1
```

The standalone CACAO API headers are from GPUOpen's [FidelityFX-CACAO repository](https://github.com/GPUOpen-Effects/FidelityFX-CACAO/tree/0ddca95e6714727a252ead345591ca8f2598f261). The local Vulkan shader declarations explicitly match the backend's storage image formats. The local backend also uses nearest filtering for its point samplers, and its kernel rotation and scale settings are applied when generating the sample pattern.
