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
if ($JuceDir -ne "") { $cmakeArgs += "-DOPENAMVIRUSCLASSIC_JUCE_DIR=$JuceDir" }
if ($AsioSdkDir -ne "") { $cmakeArgs += "-DOPENAM_ASIO_SDK_DIR=$AsioSdkDir" }
if ($ClapDir -ne "") { $cmakeArgs += "-DOPENAM_CLAP_DIR=$ClapDir" }

& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Target -ne "") {
    & cmake --build build --config Release --target $Target --parallel 4
} else {
    & cmake --build build --config Release --parallel 4
}
exit $LASTEXITCODE
