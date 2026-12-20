# Rebuild the tracked SPIR-V for scene lighting and SSAO compositing.
param([string]$SdkRoot = $env:VULKAN_SDK)
$ErrorActionPreference = 'Stop'
$compiler = if ($SdkRoot) { Join-Path $SdkRoot 'Bin/glslc.exe' } else { 'glslc.exe' }
$variants = @(
    'assimp', 'assimp_selection', 'assimp_skinning', 'assimp_skinning_selection',
    'assimp_skinning_morph', 'assimp_skinning_morph_selection', 'assimp_level'
)
foreach ($variant in $variants) {
    $fragment = if ($variant.EndsWith('_selection')) { 'assimp_selection' } else { 'assimp' }
    & $compiler (Join-Path $PSScriptRoot "$variant.vert") -o (Join-Path $PSScriptRoot "$variant.vert.spv")
    if ($LASTEXITCODE -ne 0) { throw "Could not compile $variant.vert" }
    & $compiler (Join-Path $PSScriptRoot "$fragment.frag") -o (Join-Path $PSScriptRoot "$variant.frag.spv")
    if ($LASTEXITCODE -ne 0) { throw "Could not compile $fragment.frag" }
}
foreach ($stage in 'vert', 'frag') {
    & $compiler (Join-Path $PSScriptRoot "ssao_composite.$stage") -o (Join-Path $PSScriptRoot "ssao_composite.$stage.spv")
    if ($LASTEXITCODE -ne 0) { throw "Could not compile ssao_composite.$stage" }
}
