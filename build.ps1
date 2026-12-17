param(
    [string]$Target = "",
    [switch]$TestsOnly,
    [string]$JuceDir = "",
    [string]$AsioSdkDir = "",
    [string]$ClapDir = ""
)

$ErrorActionPreference = "Stop"
$buildPlugin = if ($TestsOnly) { "OFF" } else { "ON" }

$cmakeArgs = @(
    "-B", "build",
    "-DCMAKE_BUILD_TYPE=Release",
    "-DOPENAMVIRUSCLASSIC_BUILD_PLUGIN=$buildPlugin"
)
$isWindowsHost = [System.Environment]::OSVersion.Platform -eq [System.PlatformID]::Win32NT
$usesVsGenerator = [string]::IsNullOrEmpty($env:CMAKE_GENERATOR) -or ($env:CMAKE_GENERATOR -like "Visual Studio*")
if ($isWindowsHost -and $usesVsGenerator) { $cmakeArgs += @("-T", "ClangCL") }
if ($JuceDir -ne "") { $cmakeArgs += "-DOPENAMVIRUSCLASSIC_JUCE_DIR=$JuceDir" }
if ($AsioSdkDir -ne "") { $cmakeArgs += "-DOPENAM_ASIO_SDK_DIR=$AsioSdkDir" }
if ($ClapDir -ne "") { $cmakeArgs += "-DOPENAM_CLAP_DIR=$ClapDir" }

& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$buildArgs = @("--build", "build", "--config", "Release", "--parallel", "4")
if ($Target -ne "") { $buildArgs += @("--target", $Target) }
& cmake @buildArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
