$ErrorActionPreference = "Stop"

Set-Location $PSScriptRoot

# Vulkan Shader Compiler
$dxc = Join-Path $env:VULKAN_SDK "Bin\dxc.exe"

if (!(Test-Path $dxc)) {
    throw "DXC wurde nicht gefunden: $dxc"
}

# Ausgabeverzeichnis erstellen
$outputDir = Join-Path $PSScriptRoot "PrecompiledShadersSPIRV"

New-Item -ItemType Directory -Force `
    -Path $outputDir | Out-Null

# Entry Points automatisch aus der CACAO-Implementierung ermitteln
$shaders = @(
    Get-Content "ffx_cacao_impl.cpp" |
        ForEach-Object {
            if ($_ -match '^\s*COMPUTE_SHADER\(\s*\w+,\s*(\w+),') {
                $Matches[1]
            }
        } |
        Select-Object -Unique
)

if ($shaders.Count -eq 0) {
    throw "Keine Shader-Einstiegsfunktionen gefunden."
}

# 32-Bit- und 16-Bit-Varianten kompilieren
foreach ($bits in 32, 16) {

    foreach ($shader in $shaders) {

        $entryPoint = "FFX_CACAO_$shader"
        $variableName = "CS${shader}SPIRV${bits}"

        $outputFile = Join-Path $outputDir `
            "CACAO${shader}_${bits}.h"

        $profile = "cs_6_0"
        $target = "vulkan1.1"
        $extraArgs = @()

        if ($bits -eq 16) {
            $profile = "cs_6_2"
            $target = "vulkan1.2"
            $extraArgs = @("-enable-16bit-types")
        }

        Write-Host "Kompiliere $entryPoint ($bits Bit)..." `
            -ForegroundColor Cyan

        $compilerArgs = @(
            "-spirv",
            "-Wno-conversion",
            "-fspv-target-env=$target",
            "-T", $profile,
            "-E", $entryPoint,
            "-fvk-s-shift", "0", "0",
            "-fvk-b-shift", "10", "0",
            "-fvk-t-shift", "20", "0",
            "-fvk-u-shift", "30", "0",
            "-fvk-use-dx-layout",
            "-Fh", $outputFile,
            "-Vn", $variableName,
            "ffx_cacao.hlsl"
        ) + $extraArgs

        & $dxc @compilerArgs

        if ($LASTEXITCODE -ne 0) {
            throw "Kompilierung fehlgeschlagen: $entryPoint ($bits Bit)"
        }

        # SPIR-V-Byte-Array auf 4 Byte ausrichten
        $header = Get-Content $outputFile -Raw

        $header = $header.Replace(
            "const unsigned char $variableName",
            "alignas(4) const unsigned char $variableName"
        )

        Set-Content -Path $outputFile -Value $header
    }
}

Write-Host ""
Write-Host "Alle Shader erfolgreich kompiliert!" `
    -ForegroundColor Green

Write-Host "Erzeugte Shader: $($shaders.Count * 2)"