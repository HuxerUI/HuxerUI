[CmdletBinding()]
param(
    [string]$BuildDirectory,
    [string]$OutputDirectory,
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [ValidateRange(1, 1024)]
    [int]$Jobs = [Math]::Max(1, [Environment]::ProcessorCount),
    [switch]$OhosArtifactsOnly,
    [switch]$Help
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Show-Usage {
    Write-Output @"
Usage: package_sdk.ps1 [-BuildDirectory <path>] [-OutputDirectory <path>]
                       [-Configuration Debug|Release] [-Jobs <count>]

Builds Android, HarmonyOS, and Web target artifacts, then packages a complete SDK for the
current host. Android SDK/NDK, Java, and Emscripten 4.0.19 or later must be
installed.
Set OHOS_NATIVE_SDK to the prepared HarmonyOS NDK, and put ohpm and hvigorw on PATH.
Use -OhosArtifactsOnly to build just the HarmonyOS artifacts for SDK assembly.
"@
}

if ($Help) {
    Show-Usage
    exit 0
}

function Get-AbsolutePath([string]$Path) {
    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $Path))
}

function Require-Command([string]$Name) {
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($null -eq $command) {
        throw "HuxerUI SDK packaging requires '$Name' on PATH"
    }
    return $command.Source
}

function Initialize-WindowsToolchain {
    if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
        return
    }
    if (Get-Command cl -ErrorAction SilentlyContinue) {
        return
    }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio/Installer/vswhere.exe"
    if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
        throw "HuxerUI SDK packaging requires Visual Studio with C++ tools"
    }
    $installationPath = (& $vswhere -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
            -property installationPath | Select-Object -First 1)
    if (-not $installationPath) {
        throw "HuxerUI SDK packaging cannot find Visual Studio C++ tools"
    }
    $developerCommand = Join-Path $installationPath "Common7/Tools/VsDevCmd.bat"
    if (-not (Test-Path -LiteralPath $developerCommand -PathType Leaf)) {
        throw "Visual Studio developer environment is missing: $developerCommand"
    }

    $environmentCommand = "call `"$developerCommand`" -arch=x64 -host_arch=x64 >nul && set"
    $environmentLines = & $env:ComSpec /d /c $environmentCommand
    if ($LASTEXITCODE -ne 0) {
        throw "Cannot initialize the Visual Studio developer environment"
    }
    foreach ($line in $environmentLines) {
        $separator = $line.IndexOf('=')
        if ($separator -le 0) {
            continue
        }
        $name = $line.Substring(0, $separator)
        $value = $line.Substring($separator + 1)
        [Environment]::SetEnvironmentVariable($name, $value, "Process")
    }
    $null = Require-Command "cl"
}

function Invoke-Checked(
    [string]$Executable,
    [string[]]$Arguments,
    [string]$WorkingDirectory
) {
    Write-Host "> $Executable $($Arguments -join ' ')"
    Push-Location $WorkingDirectory
    try {
        & $Executable @Arguments
        if ($LASTEXITCODE -ne 0) {
            throw "Command failed with exit code ${LASTEXITCODE}: $Executable"
        }
    } finally {
        Pop-Location
    }
}

function Reset-OwnedDirectory([string]$Path, [string]$Owner) {
    $absolutePath = [System.IO.Path]::GetFullPath($Path)
    $absoluteOwner = [System.IO.Path]::GetFullPath($Owner).TrimEnd('\', '/')
    $ownedPrefix = $absoluteOwner + [System.IO.Path]::DirectorySeparatorChar
    if (-not $absolutePath.StartsWith($ownedPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to replace a directory outside the SDK build root: $absolutePath"
    }
    if (Test-Path -LiteralPath $absolutePath) {
        Remove-Item -LiteralPath $absolutePath -Recurse -Force
    }
    New-Item -ItemType Directory -Path $absolutePath -Force | Out-Null
}

function Build-OhosArtifacts {
    if (-not $env:OHOS_NATIVE_SDK) {
        throw "Set OHOS_NATIVE_SDK to the prepared HarmonyOS NDK (see platform/ohos/README.md)"
    }
    $ndk = Get-AbsolutePath $env:OHOS_NATIVE_SDK
    $toolchain = Join-Path $ndk "build/cmake/ohos.toolchain.cmake"
    if (-not (Test-Path -LiteralPath $toolchain -PathType Leaf)) {
        throw "HarmonyOS NDK toolchain is missing: $toolchain"
    }
    $ohpm = Require-Command "ohpm"
    $hvigor = Require-Command "hvigorw"
    $ohosDirectory = Join-Path $sourceDirectory "platform/ohos"
    $ohosArtifacts = Join-Path $platformArtifactRoot "ohos"
    New-Item -ItemType Directory -Path $ohosArtifacts -Force | Out-Null
    Invoke-Checked $ohpm @("install", "--all") $ohosDirectory
    Invoke-Checked $hvigor @("--mode", "module", "-p", "product=default", "-p", "module=huxerui@default",
        "-p", "buildMode=release", "assembleHar", "--no-daemon") $ohosDirectory
    $har = Join-Path $ohosDirectory "huxerui/build/default/outputs/default/huxerui.har"
    Copy-Item -LiteralPath $har -Destination $ohosArtifacts

    foreach ($abi in @("arm64-v8a", "x86_64")) {
        $abiBuild = Join-Path $buildDirectory "ohos/$abi"
        Invoke-Checked $cmake @("-S", $sourceDirectory, "-B", $abiBuild, "-G", "Ninja",
            "-DCMAKE_TOOLCHAIN_FILE=$toolchain", "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_INSTALL_LIBDIR=.",
            "-DOHOS_ARCH=$abi", "-DOHOS_COMPATIBLE_SDK_VERSION=22.0.0",
            "-DOHOS_STL=c++_static",
            "-DHUXERUI_BUILD_TESTING_LIBRARY=ON",
            "-DHUXERUI_BUILD_SHARED=OFF", "-DHUXERUI_BUILD_STATIC=ON", "-DHUXERUI_ENABLE_PROFILING=OFF",
            "-DHUXERUI_OPTIMIZATION=default", "-DHUXERUI_ENABLE_LTO=OFF",
            "-DHUXERUI_BUILD_CLI=OFF", "-DHUXERUI_BUILD_EXAMPLES=OFF", "-DHUXERUI_BUILD_TESTS=OFF") $sourceDirectory
        Invoke-Checked $cmake @(
            "--build", $abiBuild, "--target", "huxerui_static", "huxerui_testing", "--parallel", $Jobs
        ) $sourceDirectory
        $abiArtifacts = Join-Path $ohosArtifacts $abi
        Invoke-Checked $cmake @("--install", $abiBuild, "--component", "HuxerUILibraries", "--prefix", $abiArtifacts) $sourceDirectory
    }
}

$sourceDirectory = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))
$buildDirectory = if ($BuildDirectory) {
    Get-AbsolutePath $BuildDirectory
} else {
    Join-Path $sourceDirectory "build/sdk"
}
$outputDirectory = if ($OutputDirectory) {
    Get-AbsolutePath $OutputDirectory
} else {
    Join-Path $buildDirectory "packages"
}
$platformArtifactRoot = Join-Path $buildDirectory "platform-artifacts"
$androidBuildDirectory = Join-Path $buildDirectory "android"
$webBuildDirectory = Join-Path $buildDirectory "web"
$hostBuildDirectory = Join-Path $buildDirectory "host"
$hostConfiguration = if ([Environment]::OSVersion.Platform -eq [PlatformID]::Win32NT) { "Release" } else { $Configuration }

New-Item -ItemType Directory -Path $buildDirectory, $outputDirectory -Force | Out-Null

$cmake = Require-Command "cmake"
$null = Require-Command "ninja"
if ($OhosArtifactsOnly) {
    Build-OhosArtifacts
    exit 0
}
$cpack = Require-Command "cpack"
$null = Require-Command "java"
$emcmake = Require-Command "emcmake"
$emcc = Require-Command "emcc"
Initialize-WindowsToolchain

$sdkDefinition = Get-Content -LiteralPath (Join-Path $sourceDirectory "cmake/HuxerUISdk.cmake") -Raw
if ($sdkDefinition -notmatch 'set\(HUXERUI_WEB_MINIMUM_EMSCRIPTEN_VERSION "([^"]+)"') {
    throw "Cannot resolve the minimum HuxerUI Web Emscripten version"
}
$minWebVersion = $Matches[1]
$emccOutput = (& $emcc --version 2>&1 | Out-String)
$emccMatch = [regex]::Match($emccOutput, '[0-9]+(?:\.[0-9]+)+')
if ($LASTEXITCODE -ne 0 -or -not $emccMatch.Success) {
    throw "Cannot parse the installed Emscripten version from 'emcc --version'"
}
$webVersion = $emccMatch.Value
if ([version]$webVersion -lt [version]$minWebVersion) {
    throw "HuxerUI SDK packaging requires Emscripten $minWebVersion or later (found $webVersion)"
}

Reset-OwnedDirectory $platformArtifactRoot $buildDirectory
Reset-OwnedDirectory $webBuildDirectory $buildDirectory
Reset-OwnedDirectory $hostBuildDirectory $buildDirectory
Build-OhosArtifacts

$androidDirectory = Join-Path $sourceDirectory "platform/android"
$androidProperties = Get-Content -LiteralPath (Join-Path $androidDirectory "gradle.properties") -Raw |
        ConvertFrom-StringData
foreach ($name in @("huxeruiNdkVersion", "huxeruiMinSdk", "huxeruiStl", "huxeruiAbis")) {
    if (-not $androidProperties[$name]) {
        throw "HuxerUI Android build property is missing: $name"
    }
}
$androidSdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { $env:ANDROID_SDK_ROOT }
if (-not $androidSdk) {
    throw "HuxerUI SDK packaging requires ANDROID_HOME or ANDROID_SDK_ROOT"
}
$androidNdk = Join-Path $androidSdk "ndk/$($androidProperties.huxeruiNdkVersion)"
if (-not (Test-Path -LiteralPath (Join-Path $androidNdk "build/cmake/android.toolchain.cmake") -PathType Leaf)) {
    throw "HuxerUI Android NDK is missing: $androidNdk"
}
$gradleVariant = $Configuration.ToLowerInvariant()
Invoke-Checked (Join-Path $androidDirectory "gradlew.bat") @(
    ":HuxerUI:assemble$Configuration", "-PhuxeruiBuildNative=false", "--no-daemon"
) $androidDirectory
$aar = Join-Path $androidDirectory "huxerui/build/outputs/aar/HuxerUI-$gradleVariant.aar"
$aarEntries = & $cmake -E tar tf $aar
if ($LASTEXITCODE -ne 0 -or ($aarEntries -match '^(jni|prefab)/')) {
    throw "HuxerUI SDK packaging requires a readable Java-only Android AAR"
}
$androidArtifactDirectory = Join-Path $platformArtifactRoot "android"
New-Item -ItemType Directory -Path $androidArtifactDirectory -Force | Out-Null
Copy-Item -LiteralPath $aar -Destination (Join-Path $androidArtifactDirectory "HuxerUI.aar")
foreach ($abi in $androidProperties.huxeruiAbis.Split(',')) {
    $abiBuild = Join-Path $androidBuildDirectory "$gradleVariant/$abi"
    Invoke-Checked $cmake @(
        "-S", $sourceDirectory, "-B", $abiBuild, "-G", "Ninja",
        "-DCMAKE_TOOLCHAIN_FILE=$(Join-Path $androidNdk 'build/cmake/android.toolchain.cmake')",
        "-DCMAKE_BUILD_TYPE=$Configuration", "-DCMAKE_INSTALL_LIBDIR=.",
        "-DANDROID_ABI=$abi", "-DANDROID_PLATFORM=android-$($androidProperties.huxeruiMinSdk)",
        "-DANDROID_STL=$($androidProperties.huxeruiStl)",
        "-DHUXERUI_BUILD_SHARED=OFF", "-DHUXERUI_BUILD_STATIC=ON", "-DHUXERUI_ENABLE_PROFILING=OFF",
        "-DHUXERUI_OPTIMIZATION=default", "-DHUXERUI_ENABLE_LTO=OFF",
        "-DHUXERUI_BUILD_CLI=OFF", "-DHUXERUI_BUILD_EXAMPLES=OFF", "-DHUXERUI_BUILD_TESTS=OFF",
        "-DHUXERUI_BUILD_TESTING_LIBRARY=ON", "-DHUXERUI_BUILD_TESTING_SMOKE_TESTS=OFF"
    ) $sourceDirectory
    Invoke-Checked $cmake @(
        "--build", $abiBuild, "--target", "huxerui_static", "huxerui_testing", "--parallel", $Jobs
    ) $sourceDirectory
    Invoke-Checked $cmake @(
        "--install", $abiBuild, "--config", $Configuration, "--component", "HuxerUILibraries",
        "--prefix", (Join-Path $androidArtifactDirectory $abi)
    ) $sourceDirectory
}

Invoke-Checked $emcmake @(
    $cmake,
    "-S", $sourceDirectory,
    "-B", $webBuildDirectory,
    "-DCMAKE_BUILD_TYPE=$Configuration",
    "-DHUXERUI_BUILD_SHARED=OFF",
    "-DHUXERUI_BUILD_STATIC=ON",
    "-DHUXERUI_ENABLE_PROFILING=OFF",
    "-DHUXERUI_OPTIMIZATION=default", "-DHUXERUI_ENABLE_LTO=OFF",
    "-DHUXERUI_BUILD_CLI=OFF",
    "-DHUXERUI_BUILD_EXAMPLES=OFF",
    "-DHUXERUI_BUILD_TESTING_LIBRARY=ON",
    "-DHUXERUI_BUILD_TESTS=OFF"
) $sourceDirectory
Invoke-Checked $cmake @(
    "--build", $webBuildDirectory,
    "--target", "huxerui_static", "huxerui_testing",
    "--parallel", $Jobs
) $sourceDirectory
$webLibrary = Join-Path $webBuildDirectory "lib/libhuxerui_static.a"
if (-not (Test-Path -LiteralPath $webLibrary -PathType Leaf)) {
    throw "HuxerUI Web build did not produce libhuxerui_static.a"
}
$webArtifactDirectory = Join-Path $platformArtifactRoot "web/emscripten-$webVersion"
New-Item -ItemType Directory -Path $webArtifactDirectory -Force | Out-Null
Copy-Item -LiteralPath $webLibrary -Destination (Join-Path $webArtifactDirectory "libhuxerui.a")
Copy-Item -LiteralPath (Join-Path $webBuildDirectory "lib/libhuxerui_testing.a") `
        -Destination (Join-Path $webArtifactDirectory "libhuxerui_testing.a")

$hostConfigureArguments = @(
    "-S", $sourceDirectory,
    "-B", $hostBuildDirectory,
    "-DHUXERUI_ENABLE_PROFILING=OFF",
    "-DHUXERUI_OPTIMIZATION=default", "-DHUXERUI_ENABLE_LTO=OFF",
    "-DHUXERUI_BUILD_CLI=ON",
    "-DHUXERUI_BUILD_EXAMPLES=OFF",
    "-DHUXERUI_BUILD_TESTS=OFF",
    "-DHUXERUI_BUILD_TESTING_LIBRARY=ON",
    "-DHUXERUI_WEB_EMSCRIPTEN_VERSION=$webVersion",
    "-DHUXERUI_INTERNAL_SDK_ARTIFACT_ROOT=$platformArtifactRoot"
)
if ([Environment]::OSVersion.Platform -eq [PlatformID]::Win32NT) {
    $mtBuildDirectory = Join-Path $buildDirectory "host-mt"
    Reset-OwnedDirectory $mtBuildDirectory $buildDirectory
    Invoke-Checked $cmake @(
        "-S", $sourceDirectory, "-B", $mtBuildDirectory, "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
        "-DHUXERUI_BUILD_SHARED=OFF", "-DHUXERUI_BUILD_TESTS=OFF",
        "-DHUXERUI_BUILD_EXAMPLES=OFF", "-DHUXERUI_BUILD_CLI=OFF"
    ) $sourceDirectory
    Invoke-Checked $cmake @(
        "--build", $mtBuildDirectory, "--target", "huxerui_static", "--parallel", $Jobs
    ) $sourceDirectory
    $hostConfigureArguments += @(
        "-G", "Ninja Multi-Config",
        "-DHUXERUI_INTERNAL_WINDOWS_MT_LIBRARY=$mtBuildDirectory/lib/huxerui_static.lib",
        "-DHUXERUI_INTERNAL_PACKAGE_WINDOWS_DEBUG=ON"
    )
} else {
    $hostConfigureArguments += "-DCMAKE_BUILD_TYPE=$hostConfiguration"
}
Invoke-Checked $cmake $hostConfigureArguments $sourceDirectory
if ([Environment]::OSVersion.Platform -eq [PlatformID]::Win32NT) {
    Invoke-Checked $cmake @(
        "--build", $hostBuildDirectory,
        "--config", "Debug",
        "--target", "huxerui", "huxerui_static", "huxerui_testing",
        "--parallel", $Jobs
    ) $sourceDirectory
}
Invoke-Checked $cmake @(
    "--build", $hostBuildDirectory,
    "--config", $hostConfiguration,
    "--parallel", $Jobs
) $sourceDirectory
$packageGenerator = if ([Environment]::OSVersion.Platform -eq [PlatformID]::Win32NT) { "ZIP" } else { "TGZ" }
Invoke-Checked $cpack @(
    "--config", (Join-Path $hostBuildDirectory "CPackConfig.cmake"),
    "-C", $hostConfiguration,
    "-G", $packageGenerator,
    "-B", $outputDirectory
) $sourceDirectory

Write-Host "HuxerUI SDK package written to $outputDirectory"
