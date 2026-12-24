param(
    [Parameter(Mandatory = $true)]
    [string]$Installer,
    [Parameter(Mandatory = $true)]
    [string]$Cli
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $Installer -PathType Leaf)) {
    throw "Installer does not exist: $Installer"
}
if (-not (Test-Path -LiteralPath $Cli -PathType Leaf)) {
    throw "CLI binary does not exist: $Cli"
}

Add-Type -AssemblyName System.IO.Compression.FileSystem

$TestRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("huxerui-update-test-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $TestRoot | Out-Null
$PackagesDir = Join-Path $TestRoot "packages"
$StagingBuildDir = Join-Path $TestRoot "pkg-staging"
New-Item -ItemType Directory -Path $PackagesDir | Out-Null
New-Item -ItemType Directory -Path $StagingBuildDir | Out-Null

$OriginalHome = $env:HUXERUI_HOME
$OriginalMirror = $env:HUXERUI_MIRROR
$OriginalPath = $env:Path
$OriginalLocalAppData = $env:LOCALAPPDATA
$OriginalFailPrefix = $env:TEST_FAIL_PREFIX

$global:SimulatedUserHome = $null
$global:TestRequestLog = [System.Collections.Generic.List[string]]::new()
$global:TestNetworkFailure = $false
$global:TestLatestVersion = "0.2.0"
$global:TestLatestRedirectUri = ""

$global:HuxerUITestGetUserHome = {
    return $global:SimulatedUserHome
}
$global:HuxerUITestSetUserHome = {
    param([string]$SdkRoot)
    $global:SimulatedUserHome = $SdkRoot
}
$global:HuxerUITestRemoveUserHome = {
    param([string]$SdkRoot)
    if ($global:SimulatedUserHome -and
        $global:SimulatedUserHome.TrimEnd('\', '/').Equals($SdkRoot.TrimEnd('\', '/'),
            [System.StringComparison]::OrdinalIgnoreCase)) {
        $global:SimulatedUserHome = $null
    }
}

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) {
        throw "Assertion failed: $Message"
    }
}

function Get-TestSha256([string]$Path) {
    $Hasher = [System.Security.Cryptography.SHA256]::Create()
    try {
        $Stream = [System.IO.File]::OpenRead($Path)
        try {
            return ([System.BitConverter]::ToString($Hasher.ComputeHash($Stream)) -replace "-", "").ToLowerInvariant()
        } finally {
            $Stream.Dispose()
        }
    } finally {
        $Hasher.Dispose()
    }
}

function New-TestInstaller([string]$OutPath, [string]$DefaultReleasesOverride = "") {
    $Source = [System.IO.File]::ReadAllText($Installer)

    $SetAnchor = "function Set-UserEnvironment([string]`$SdkRoot) {"
    $RemoveAnchor = "function Remove-UserEnvironment([string]`$SdkRoot) {"
    $GetUserAnchor = '[Environment]::GetEnvironmentVariable("HUXERUI_HOME", "User")'
    Assert-True ($Source.Contains($SetAnchor)) "Set-UserEnvironment anchor not found in install.ps1"
    Assert-True ($Source.Contains($RemoveAnchor)) "Remove-UserEnvironment anchor not found in install.ps1"
    Assert-True ($Source.Contains($GetUserAnchor)) "GetEnvironmentVariable(HUXERUI_HOME, User) anchor not found in install.ps1"

    $Patched = $Source.Replace(
        $SetAnchor,
        "$SetAnchor`n    & `$global:HuxerUITestSetUserHome `$SdkRoot; Update-ProcessEnvironment `$SdkRoot; return"
    ).Replace(
        $RemoveAnchor,
        "$RemoveAnchor`n    & `$global:HuxerUITestRemoveUserHome `$SdkRoot; Remove-ProcessEnvironment `$SdkRoot; return"
    ).Replace(
        $GetUserAnchor,
        '(& $global:HuxerUITestGetUserHome)'
    )

    if ($DefaultReleasesOverride) {
        $DefaultAnchor = '$DefaultReleasesUrl = $UpstreamReleasesUrl'
        Assert-True ($Patched.Contains($DefaultAnchor)) "DefaultReleasesUrl anchor not found in install.ps1"
        $Patched = $Patched.Replace($DefaultAnchor, "`$DefaultReleasesUrl = `"$DefaultReleasesOverride`"")
    }

    $Parent = Split-Path -Parent $OutPath
    New-Item -ItemType Directory -Path $Parent -Force | Out-Null
    [System.IO.File]::WriteAllText($OutPath, $Patched, [System.Text.UTF8Encoding]::new($false))
}

function Invoke-InstallerTest {
    param(
        [Parameter(Mandatory = $true)]
        [string]$ScriptPath,
        [string[]]$Arguments = @(),
        [int]$ExpectedExit = 0,
        [string]$ExpectedMessage = "",
        [string]$EnvMirror = ""
    )

    $SwitchNames = @("-Yes", "-Uninstall", "-Update", "-Check", "-Win7")
    $NamedParams = @{}
    $PositionalList = [System.Collections.Generic.List[string]]::new()
    for ($Index = 0; $Index -lt $Arguments.Count; $Index++) {
        $Arg = $Arguments[$Index]
        if ($SwitchNames -contains $Arg) {
            $NamedParams[$Arg.Substring(1)] = $true
        } elseif ($Arg.StartsWith("-") -and ($Index + 1) -lt $Arguments.Count) {
            $NamedParams[$Arg.Substring(1)] = $Arguments[++$Index]
        } else {
            $PositionalList.Add($Arg)
        }
    }
    $PositionalArgs = $PositionalList.ToArray()

    $PreviousMirror = $env:HUXERUI_MIRROR
    $env:HUXERUI_MIRROR = $EnvMirror
    $ExitCode = 0
    $CombinedOutput = ""
    try {
        $global:LASTEXITCODE = 0
        $CombinedOutput = (& $ScriptPath @PositionalArgs @NamedParams *>&1 | Out-String)
        if ($null -ne $global:LASTEXITCODE -and $global:LASTEXITCODE -ne 0) {
            $ExitCode = [int]$global:LASTEXITCODE
        }
    } catch {
        $ExitCode = 1
        $CombinedOutput = ($CombinedOutput + "`n" + $_.Exception.Message).Trim()
    } finally {
        $env:HUXERUI_MIRROR = $PreviousMirror
    }

    if ($ExitCode -ne $ExpectedExit) {
        throw "Expected exit $ExpectedExit for [$($Arguments -join ' ')], got $ExitCode.`nOutput:`n$CombinedOutput"
    }
    if ($ExpectedMessage -and $CombinedOutput.IndexOf($ExpectedMessage, [System.StringComparison]::OrdinalIgnoreCase) -lt 0) {
        throw "Expected output containing '$ExpectedMessage' for [$($Arguments -join ' ')], got:`n$CombinedOutput"
    }
    return $CombinedOutput
}

try {
    $env:HUXERUI_MIRROR = ""
    $env:LOCALAPPDATA = Join-Path $TestRoot "FakeLocalAppData"
    New-Item -ItemType Directory -Path $env:LOCALAPPDATA | Out-Null

    function global:Invoke-WebRequest {
        param(
            [string]$Uri,
            [string]$Method = "Get",
            [string]$OutFile = "",
            [switch]$UseBasicParsing
        )
        $global:TestRequestLog.Add("$Method $Uri")
        if ($global:TestNetworkFailure) {
            throw "simulated network failure for $Uri"
        }
        if ($Method -ieq "Head") {
            $Target = if ($global:TestLatestRedirectUri) {
                $global:TestLatestRedirectUri
            } else {
                "https://github.com/HuxerUI/HuxerUI/releases/tag/v$($global:TestLatestVersion)"
            }
            return [pscustomobject]@{
                BaseResponse = [pscustomobject]@{
                    RequestMessage = [pscustomobject]@{
                        RequestUri = [uri]$Target
                    }
                }
            }
        }
        $Leaf = ($Uri -split '/')[-1]
        $PackagePath = Join-Path $PackagesDir $Leaf
        if (-not (Test-Path -LiteralPath $PackagePath -PathType Leaf)) {
            throw "simulated 404 for $Uri (missing $PackagePath)"
        }
        Copy-Item -LiteralPath $PackagePath -Destination $OutFile -Force
    }

    $StubExe = Join-Path $TestRoot "stub-huxerui.exe"
    $StubSource = @'
using System;
using System.IO;

public static class StubHuxerUICli {
    public static int Main(string[] args) {
        string root = Environment.GetEnvironmentVariable("HUXERUI_HOME");
        if (string.IsNullOrEmpty(root)) {
            string binDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\', '/');
            DirectoryInfo parent = Directory.GetParent(binDir);
            root = parent != null ? parent.FullName : binDir;
        }
        string failPrefix = Environment.GetEnvironmentVariable("TEST_FAIL_PREFIX");
        if (File.Exists(Path.Combine(root, "fail-publication")) &&
            !string.IsNullOrEmpty(failPrefix) &&
            string.Equals(Path.GetFullPath(root).TrimEnd('\\', '/'),
                          Path.GetFullPath(failPrefix).TrimEnd('\\', '/'),
                          StringComparison.OrdinalIgnoreCase)) {
            return 1;
        }
        string joined = string.Join(" ", args);
        if (joined == "--version") {
            string verFile = Path.Combine(root, "version");
            string ver = File.Exists(verFile) ? File.ReadAllText(verFile).Trim() : "0.0.0";
            Console.WriteLine("huxerui " + ver);
            return 0;
        }
        if (joined == "sdk --help") {
            if (File.Exists(Path.Combine(root, "legacy-cli"))) {
                return 2;
            }
            Console.WriteLine("  huxerui sdk list");
            return 0;
        }
        return 2;
    }
}
'@
    Add-Type -TypeDefinition $StubSource -OutputAssembly $StubExe -OutputType ConsoleApplication
    Assert-True (Test-Path -LiteralPath $StubExe -PathType Leaf) "Failed to build stub huxerui.exe"

    $TestInstaller = Join-Path $TestRoot "install.ps1"
    $MirrorHostedInstaller = Join-Path $TestRoot "install-cnb.ps1"
    New-TestInstaller -OutPath $TestInstaller
    New-TestInstaller -OutPath $MirrorHostedInstaller -DefaultReleasesOverride "https://cnb.cool/HuxerUI/HuxerUI/-/releases"

    function Initialize-SdkDirectory {
        param(
            [string]$Root,
            [string]$SdkVersion,
            [string]$PackagePlatform = "windows",
            [switch]$FailPublication,
            [switch]$UseRealCli
        )
        foreach ($SubDir in @(
            "bin",
            "include/huxerui",
            "lib/cmake/HuxerUI",
            "share/huxerui/resources/huxerui",
            "share/huxerui/tools/windows/x86_64",
            "share/huxerui/skills/huxerui-app-development"
        )) {
            New-Item -ItemType Directory -Path (Join-Path $Root $SubDir) -Force | Out-Null
        }
        foreach ($RelFile in @(
            "include/huxerui/huxerui.h",
            "lib/cmake/HuxerUI/HuxerUIConfig.cmake",
            "share/huxerui/resources/huxerui/resources.bin"
        )) {
            [System.IO.File]::WriteAllText((Join-Path $Root $RelFile), "fixture`n", [System.Text.UTF8Encoding]::new($false))
        }
        [System.IO.File]::WriteAllText((Join-Path $Root "version"), "$SdkVersion`n", [System.Text.UTF8Encoding]::new($false))
        Copy-Item -LiteralPath ($(if ($UseRealCli) { $Cli } else { $StubExe })) -Destination (Join-Path $Root "bin/huxerui.exe") -Force
        Copy-Item -LiteralPath $TestInstaller -Destination (Join-Path $Root "install.ps1") -Force
        if ($PackagePlatform -eq "windows-win7") {
            [System.IO.File]::WriteAllText(
                (Join-Path $Root "share/huxerui/sdk-variant.txt"),
                "windows-win7-x86_64`n",
                [System.Text.UTF8Encoding]::new($false)
            )
        }
        if ($FailPublication) {
            [System.IO.File]::WriteAllText((Join-Path $Root "fail-publication"), "fail`n", [System.Text.UTF8Encoding]::new($false))
        }
    }

    function New-SdkArchivePackage {
        param(
            [string]$SdkVersion,
            [string]$PackagePlatform = "windows",
            [switch]$FailPublication
        )
        $ArchiveRoot = "huxerui-sdk-$SdkVersion-$PackagePlatform-x86_64"
        $BuildDir = Join-Path $StagingBuildDir $ArchiveRoot
        if (Test-Path -LiteralPath $BuildDir) {
            Remove-Item -LiteralPath $BuildDir -Recurse -Force
        }
        Initialize-SdkDirectory -Root $BuildDir -SdkVersion $SdkVersion -PackagePlatform $PackagePlatform -FailPublication:$FailPublication
        $ZipName = "$ArchiveRoot.zip"
        $ZipPath = Join-Path $PackagesDir $ZipName
        if (Test-Path -LiteralPath $ZipPath) {
            Remove-Item -LiteralPath $ZipPath -Force
        }
        [System.IO.Compression.ZipFile]::CreateFromDirectory(
            $BuildDir,
            $ZipPath,
            [System.IO.Compression.CompressionLevel]::Fastest,
            $true
        )
        $Sha = Get-TestSha256 $ZipPath
        [System.IO.File]::WriteAllText("$ZipPath.sha256", "$Sha  $ZipName`n", [System.Text.UTF8Encoding]::new($false))
        return $ZipPath
    }

    foreach ($Ver in @("0.1.0", "0.2.0", "0.3.0", "0.4.0", "0.5.0", "0.6.0")) {
        $null = New-SdkArchivePackage -SdkVersion $Ver -FailPublication:($Ver -eq "0.3.0")
    }
    $null = New-SdkArchivePackage -SdkVersion "0.4.0" -PackagePlatform "windows-win7"
    $null = New-SdkArchivePackage -SdkVersion "0.6.0" -PackagePlatform "windows-win7"

    $FreshDefault = Join-Path $TestRoot "fresh-default"
    $global:TestRequestLog.Clear()
    $global:TestLatestVersion = "0.2.0"
    $global:TestLatestRedirectUri = ""
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller -Arguments @("-Prefix", $FreshDefault, "-Yes") -ExpectedMessage "installed at"
    Assert-True ($global:SimulatedUserHome -eq $FreshDefault) "Default fresh install did not update HUXERUI_HOME"
    Assert-True ($global:TestRequestLog.Contains("Head https://github.com/HuxerUI/HuxerUI/releases/latest")) "Default fresh install did not query GitHub /latest"
    Assert-True ($global:TestRequestLog.Contains("Get https://github.com/HuxerUI/HuxerUI/releases/download/v0.2.0/huxerui-sdk-0.2.0-windows-x86_64.zip")) "Default fresh install did not download from GitHub"
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $FreshDefault "share/huxerui/sdk-mirror.txt"))) "Default GitHub install must not write sdk-mirror.txt"

    $FreshCnbHosted = Join-Path $TestRoot "fresh-cnb-hosted"
    $global:TestRequestLog.Clear()
    $global:TestLatestRedirectUri = "https://cnb.cool/HuxerUI/HuxerUI/-/releases/tag/v0.4.0/"
    $null = Invoke-InstallerTest -ScriptPath $MirrorHostedInstaller -Arguments @("-Prefix", $FreshCnbHosted, "-Yes") -ExpectedMessage "installed at"
    $global:TestLatestRedirectUri = ""
    Assert-True ($global:TestRequestLog.Contains("Head https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest")) "Mirror-hosted installer did not query mirror /latest"
    Assert-True ($global:TestRequestLog.Contains("Get https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v0.4.0/huxerui-sdk-0.4.0-windows-x86_64.zip")) "Mirror-hosted installer did not download from mirror"
    $HostedMirrorBytes = [System.IO.File]::ReadAllBytes((Join-Path $FreshCnbHosted "share/huxerui/sdk-mirror.txt"))
    Assert-True (-not ($HostedMirrorBytes.Length -ge 3 -and $HostedMirrorBytes[0] -eq 0xEF -and $HostedMirrorBytes[1] -eq 0xBB -and $HostedMirrorBytes[2] -eq 0xBF)) "sdk-mirror.txt must not contain a UTF-8 BOM"
    Assert-True ([System.Text.Encoding]::UTF8.GetString($HostedMirrorBytes) -eq "https://cnb.cool/HuxerUI/HuxerUI/-/releases`n") "Mirror-hosted installer did not persist normalized mirror URL"

    $FreshExplicitMirror = Join-Path $TestRoot "fresh-explicit-mirror"
    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Prefix", $FreshExplicitMirror, "-Mirror", "https://cnb.cool/HuxerUI/HuxerUI/-/releases/", "-Yes") `
        -ExpectedMessage "installed at"
    Assert-True ($global:TestRequestLog.Contains("Head https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest")) "Explicit -Mirror fresh install did not query mirror /latest"
    Assert-True ([System.IO.File]::ReadAllText((Join-Path $FreshExplicitMirror "share/huxerui/sdk-mirror.txt")) -eq "https://cnb.cool/HuxerUI/HuxerUI/-/releases`n") "Explicit -Mirror fresh install did not persist mirror URL"

    $FreshEnvMirror = Join-Path $TestRoot "fresh-env-mirror"
    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Prefix", $FreshEnvMirror, "-Yes") `
        -EnvMirror "https://env.example.com:8443/releases/" `
        -ExpectedMessage "installed at"
    Assert-True ($global:TestRequestLog.Contains("Head https://env.example.com:8443/releases/latest")) "HUXERUI_MIRROR fresh install did not query env mirror"
    Assert-True ($global:TestRequestLog.Contains("Get https://env.example.com:8443/releases/download/v0.2.0/huxerui-sdk-0.2.0-windows-x86_64.zip")) "HUXERUI_MIRROR fresh install did not download from env mirror"
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $FreshEnvMirror "share/huxerui/sdk-mirror.txt"))) "HUXERUI_MIRROR must not be persisted to sdk-mirror.txt"

    foreach ($BadRedirect in @(
        "http://cnb.cool/HuxerUI/HuxerUI/-/releases/tag/v0.2.0",
        "https://cnb.cool/HuxerUI/HuxerUI/-/releases",
        "https://cnb.cool/HuxerUI/HuxerUI/-/releases/tag/v0.2.0/extra"
    )) {
        $global:TestLatestRedirectUri = $BadRedirect
        $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
            -Arguments @("-Prefix", (Join-Path $TestRoot "bad-redirect"), "-Yes") `
            -ExpectedExit 1 `
            -ExpectedMessage "did not redirect to a valid tag"
    }
    $global:TestLatestRedirectUri = ""

    foreach ($BadMirror in @(
        "http://cnb.cool/HuxerUI/HuxerUI/-/releases",
        "cnb",
        "https://cnb.cool:0/HuxerUI/HuxerUI/-/releases",
        "https://cnb.cool:70000/HuxerUI/HuxerUI/-/releases",
        "https://user:pass@cnb.cool/HuxerUI/HuxerUI/-/releases",
        "https://cnb.cool/HuxerUI/../releases"
    )) {
        $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
            -Arguments @("-Prefix", (Join-Path $TestRoot "bad-mirror"), "-Mirror", $BadMirror, "-Yes") `
            -ExpectedExit 1 `
            -ExpectedMessage "invalid SDK mirror"
    }
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "list", "-Prefix", $FreshDefault, "-Mirror", "default") `
        -ExpectedExit 1 `
        -ExpectedMessage "-Mirror cannot be combined with -Sdk list"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Uninstall", "-Prefix", $FreshDefault, "-Mirror", "default", "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "-Uninstall cannot be combined"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Archive", (Join-Path $PackagesDir "huxerui-sdk-0.1.0-windows-x86_64.zip"), "-Prefix", (Join-Path $TestRoot "bad-archive"), "-Mirror", "default", "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "-Mirror and -Archive cannot be combined"

    $UpdatePrefix = Join-Path $TestRoot "SDK with spaces and 'quotes'"
    $env:TEST_FAIL_PREFIX = $UpdatePrefix
    Initialize-SdkDirectory -Root $UpdatePrefix -SdkVersion "0.1.0"
    [System.IO.File]::WriteAllText(
        (Join-Path $UpdatePrefix "share/huxerui/sdk-mirror.txt"),
        "https://cnb.cool/HuxerUI/HuxerUI/-/releases`n",
        [System.Text.UTF8Encoding]::new($false)
    )
    [System.IO.File]::WriteAllText((Join-Path $UpdatePrefix "local-modification"), "dirty`n")

    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Version", "0.1.0", "-Yes") `
        -ExpectedMessage "already at the requested version"
    Assert-True ($global:TestRequestLog.Count -eq 0) "Up-to-date explicit version check should not issue network requests"

    $global:TestLatestVersion = "0.2.0"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Mirror", "https://other.example.com/releases", "-Check") `
        -ExpectedMessage "update available"
    Assert-True ([System.IO.File]::ReadAllText((Join-Path $UpdatePrefix "share/huxerui/sdk-mirror.txt")) -eq "https://cnb.cool/HuxerUI/HuxerUI/-/releases`n") "-Check must not overwrite persisted sdk-mirror.txt"
    Assert-True (Test-Path -LiteralPath (Join-Path $UpdatePrefix "local-modification")) "-Check must not modify the installed SDK"

    $global:TestNetworkFailure = $true
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Check") `
        -ExpectedExit 1 `
        -ExpectedMessage "failed to resolve"
    $global:TestNetworkFailure = $false

    $HeldLock = [System.IO.File]::Open("$UpdatePrefix.huxerui-lock", [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write, [System.IO.FileShare]::None)
    try {
        $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
            -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Yes") `
            -ExpectedExit 1 `
            -ExpectedMessage "another installer"
    } finally {
        $HeldLock.Dispose()
        Remove-Item -LiteralPath "$UpdatePrefix.huxerui-lock" -Force
    }

    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Yes") `
        -ExpectedMessage "installed at"
    Assert-True ($global:TestRequestLog.Contains("Head https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest")) "-Update did not reuse persisted mirror /latest"
    Assert-True ($global:TestRequestLog.Contains("Get https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v0.2.0/huxerui-sdk-0.2.0-windows-x86_64.zip")) "-Update did not download from persisted mirror"
    Assert-True ((Get-Content -LiteralPath (Join-Path $UpdatePrefix "version") -TotalCount 1).Trim() -eq "0.2.0") "-Update did not upgrade SDK to 0.2.0"
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $UpdatePrefix "local-modification"))) "-Update did not replace old directory contents"
    Assert-True ([System.IO.File]::ReadAllText((Join-Path $UpdatePrefix "share/huxerui/sdk-mirror.txt")) -eq "https://cnb.cool/HuxerUI/HuxerUI/-/releases`n") "-Update did not preserve persisted sdk-mirror.txt"

    $global:TestLatestVersion = "0.1.0"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Yes") `
        -ExpectedMessage "installed SDK is newer"
    Assert-True ((Get-Content -LiteralPath (Join-Path $UpdatePrefix "version") -TotalCount 1).Trim() -eq "0.2.0") "Newer SDK should not downgrade without -Version"

    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Version", "0.1.0", "-Yes") `
        -ExpectedMessage "installed at"
    [System.IO.File]::WriteAllText((Join-Path $UpdatePrefix "local-modification"), "keep-on-rollback`n")

    # Post-swap publication failure must roll back to the previous SDK and release the lock.
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Version", "0.3.0", "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "cannot report its release version"
    Assert-True ((Get-Content -LiteralPath (Join-Path $UpdatePrefix "version") -TotalCount 1).Trim() -eq "0.1.0") "Failed 0.3.0 publication did not roll back to 0.1.0"
    Assert-True (Test-Path -LiteralPath (Join-Path $UpdatePrefix "local-modification")) "Rollback lost local marker file"
    Assert-True (-not (Test-Path -LiteralPath "$UpdatePrefix.huxerui-lock")) "Failed update left lock file behind"

    # Zip path traversal entry must be rejected before extraction while preserving the existing SDK.
    $TraversalName = "huxerui-sdk-0.9.9-windows-x86_64.zip"
    $TraversalZip = Join-Path $PackagesDir $TraversalName
    Copy-Item -LiteralPath (Join-Path $PackagesDir "huxerui-sdk-0.2.0-windows-x86_64.zip") -Destination $TraversalZip -Force
    $MutateZip = [System.IO.Compression.ZipFile]::Open($TraversalZip, [System.IO.Compression.ZipArchiveMode]::Update)
    try {
        $Entry = $MutateZip.CreateEntry("huxerui-sdk-0.9.9-windows-x86_64/../escape.txt")
        $Writer = [System.IO.StreamWriter]::new($Entry.Open())
        try { $Writer.WriteLine("evil") } finally { $Writer.Dispose() }
    } finally {
        $MutateZip.Dispose()
    }
    $TraversalSha = Get-TestSha256 $TraversalZip
    [System.IO.File]::WriteAllText("$TraversalZip.sha256", "$TraversalSha  $TraversalName`n", [System.Text.UTF8Encoding]::new($false))
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Version", "0.9.9", "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "invalid path or symbolic link"
    Assert-True (Test-Path -LiteralPath (Join-Path $UpdatePrefix "local-modification")) "Traversal failure modified existing SDK"

    # Checksum mismatch must roll back cleanly.
    $CorruptZip = Join-Path $PackagesDir "huxerui-sdk-0.5.0-windows-x86_64.zip"
    [System.IO.File]::AppendAllText($CorruptZip, "corrupt")
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Version", "0.5.0", "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "archive checksum does not match"
    Assert-True (Test-Path -LiteralPath (Join-Path $UpdatePrefix "local-modification")) "Checksum mismatch modified existing SDK"

    # Corrupted sdk-mirror.txt fails normal runs, and explicit -Mirror default recovers cleanly.
    $UpdateMirrorFile = Join-Path $UpdatePrefix "share/huxerui/sdk-mirror.txt"
    [System.IO.File]::WriteAllText($UpdateMirrorFile, "http://corrupted.example.com/releases`n")
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Check") `
        -ExpectedExit 1 `
        -ExpectedMessage "invalid SDK mirror"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Version", "0.1.0", "-Mirror", "default", "-Yes") `
        -ExpectedMessage "already at the requested version"
    Assert-True (-not (Test-Path -LiteralPath $UpdateMirrorFile)) "-Mirror default did not clear corrupted sdk-mirror.txt"

    # Reparse point (directory junction) at sdk-mirror.txt must be rejected.
    $JunctionTarget = Join-Path $TestRoot "junction-target"
    New-Item -ItemType Directory -Path $JunctionTarget | Out-Null
    $null = cmd.exe /c "mklink /J `"$UpdateMirrorFile`" `"$JunctionTarget`""
    if (Test-Path -LiteralPath $UpdateMirrorFile) {
        try {
            $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
                -Arguments @("-Update", "-Prefix", $UpdatePrefix, "-Check") `
                -ExpectedExit 1 `
                -ExpectedMessage "must be a regular file"
        } finally {
            cmd.exe /c "rmdir `"$UpdateMirrorFile`"" | Out-Null
        }
    }

    $ManagedPrefix = $FreshCnbHosted
    $global:SimulatedUserHome = $ManagedPrefix
    $global:TestLatestVersion = "0.6.0"
    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "update", "-Prefix", $ManagedPrefix, "-Yes") `
        -ExpectedMessage "Selected HuxerUI SDK 0.6.0"
    $ManagedV060 = "$ManagedPrefix-versions\0.6.0"
    Assert-True ($global:SimulatedUserHome -eq $ManagedV060) "-Sdk update did not switch HUXERUI_HOME to 0.6.0"
    Assert-True ($global:TestRequestLog.Contains("Head https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest")) "-Sdk update did not reuse persisted CNB mirror"
    Assert-True ($global:TestRequestLog.Contains("Get https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v0.6.0/huxerui-sdk-0.6.0-windows-x86_64.zip")) "-Sdk update did not download 0.6.0 from CNB mirror"
    Assert-True ([System.IO.File]::ReadAllText((Join-Path $ManagedV060 "share/huxerui/sdk-mirror.txt")) -eq "https://cnb.cool/HuxerUI/HuxerUI/-/releases`n") "New version directory did not inherit sdk-mirror.txt"

    $ListOut = Invoke-InstallerTest -ScriptPath $TestInstaller -Arguments @("-Sdk", "list", "-Prefix", $ManagedV060)
    Assert-True ($ListOut -match '\*\s+0\.6\.0') "-Sdk list did not mark 0.6.0 as default"
    Assert-True ($ListOut -match '0\.4\.0') "-Sdk list did not include original 0.4.0 SDK"

    # Offline -Sdk use switches back without network traffic.
    $global:TestNetworkFailure = $true
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "use", "-Prefix", $ManagedV060, "-Version", "0.4.0") `
        -ExpectedMessage "Selected HuxerUI SDK 0.4.0"
    $global:TestNetworkFailure = $false
    Assert-True ($global:SimulatedUserHome -eq $ManagedPrefix) "Offline -Sdk use did not select original 0.4.0 prefix"

    # Switch back to 0.6.0, reset mirror to default while already up to date, and verify switching back to 0.4.0 propagates default.
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "use", "-Prefix", $ManagedPrefix, "-Version", "0.6.0") `
        -ExpectedMessage "Selected HuxerUI SDK 0.6.0"
    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "update", "-Prefix", $ManagedV060, "-Mirror", "DEFAULT", "-Yes") `
        -ExpectedMessage "up to date"
    Assert-True ($global:TestRequestLog.Contains("Head https://github.com/HuxerUI/HuxerUI/releases/latest")) "-Mirror DEFAULT did not query GitHub"
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $ManagedV060 "share/huxerui/sdk-mirror.txt"))) "-Mirror DEFAULT did not remove sdk-mirror.txt from 0.6.0"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "use", "-Prefix", $ManagedV060, "-Version", "0.4.0") `
        -ExpectedMessage "Selected HuxerUI SDK 0.4.0"
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $ManagedPrefix "share/huxerui/sdk-mirror.txt"))) "Switching from reset 0.6.0 back to 0.4.0 did not clear 0.4.0 sdk-mirror.txt"

    # Reject releases older than 0.4.0 and legacy CLIs without the sdk subcommand.
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "use", "-Prefix", $ManagedPrefix, "-Version", "0.3.0", "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "SDK switching starts with HuxerUI 0.4.0"
    [System.IO.File]::WriteAllText((Join-Path $ManagedV060 "legacy-cli"), "legacy`n")
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "use", "-Prefix", $ManagedPrefix, "-Version", "0.6.0") `
        -ExpectedExit 1 `
        -ExpectedMessage "does not support SDK switching"
    Remove-Item -LiteralPath (Join-Path $ManagedV060 "legacy-cli") -Force

    # Windows 7 compatibility variant + mirror persistence across -Sdk update and -Sdk list.
    $Win7Prefix = Join-Path $TestRoot "win7-sdk"
    $global:TestLatestVersion = "0.4.0"
    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Prefix", $Win7Prefix, "-Win7", "-Mirror", "https://cnb.cool/HuxerUI/HuxerUI/-/releases", "-Yes") `
        -ExpectedMessage "installed at"
    Assert-True ($global:TestRequestLog.Contains("Get https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v0.4.0/huxerui-sdk-0.4.0-windows-win7-x86_64.zip")) "-Win7 fresh install did not download windows-win7 archive from mirror"
    $global:TestLatestVersion = "0.6.0"
    $global:TestRequestLog.Clear()
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Sdk", "update", "-Prefix", $Win7Prefix, "-Yes") `
        -ExpectedMessage "Selected HuxerUI SDK 0.6.0"
    Assert-True ($global:TestRequestLog.Contains("Get https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v0.6.0/huxerui-sdk-0.6.0-windows-win7-x86_64.zip")) "-Sdk update did not preserve windows-win7 variant and CNB mirror"
    $Win7List = Invoke-InstallerTest -ScriptPath $TestInstaller -Arguments @("-Sdk", "list", "-Prefix", "$Win7Prefix-versions\0.6.0")
    Assert-True ($Win7List -match '\*\s+0\.6\.0 \(win7\)') "-Sdk list did not label active 0.6.0 (win7)"
    Assert-True ($Win7List -match '0\.4\.0 \(win7\)') "-Sdk list did not label original 0.4.0 (win7)"

    $ArchivePrefix = Join-Path $TestRoot "archive-install"
    $ValidArchive = Join-Path $PackagesDir "huxerui-sdk-0.2.0-windows-x86_64.zip"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Archive", $ValidArchive, "-Prefix", $ArchivePrefix, "-Yes") `
        -ExpectedMessage "installed at"
    Assert-True (Test-Path -LiteralPath (Join-Path $ArchivePrefix "bin/huxerui.exe")) "-Archive did not publish huxerui.exe"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Archive", $ValidArchive, "-Prefix", $ArchivePrefix, "-Yes") `
        -ExpectedMessage "installed at"

    $NonSdkDir = Join-Path $TestRoot "unrelated-dir"
    New-Item -ItemType Directory -Path $NonSdkDir | Out-Null
    [System.IO.File]::WriteAllText((Join-Path $NonSdkDir "keep.txt"), "keep`n")
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Archive", $ValidArchive, "-Prefix", $NonSdkDir, "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "is not a HuxerUI SDK"
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Uninstall", "-Prefix", $NonSdkDir, "-Yes") `
        -ExpectedExit 1 `
        -ExpectedMessage "refusing to remove a directory that is not a HuxerUI SDK"
    Assert-True (Test-Path -LiteralPath (Join-Path $NonSdkDir "keep.txt")) "Installer modified an unrelated non-SDK directory"

    $ExtractedParent = Join-Path $TestRoot "extracted-archive"
    [System.IO.Compression.ZipFile]::ExtractToDirectory($ValidArchive, $ExtractedParent)
    $BundledSdk = Join-Path $ExtractedParent "huxerui-sdk-0.2.0-windows-x86_64"
    $BundledInstaller = Join-Path $BundledSdk "install.ps1"
    $BundledCopyPrefix = Join-Path $TestRoot "bundled-copy"

    $PreviousLocation = (Get-Location).Path
    try {
        Set-Location -LiteralPath $BundledSdk
        $null = Invoke-InstallerTest -ScriptPath $BundledInstaller `
            -Arguments @($BundledCopyPrefix, "-Yes") `
            -ExpectedMessage "installed at"
        Assert-True (Test-Path -LiteralPath (Join-Path $BundledCopyPrefix "bin/huxerui.exe")) "Bundled installer did not copy SDK to custom prefix"
        Assert-True (Test-Path -LiteralPath (Join-Path $BundledSdk "bin/huxerui.exe")) "Bundled installer removed files from extracted source SDK"

        $DefaultLocalPrefix = Join-Path $env:LOCALAPPDATA "HuxerUI"
        $null = Invoke-InstallerTest -ScriptPath $BundledInstaller -Arguments @("-Yes") -ExpectedMessage "installed at"
        Assert-True (Test-Path -LiteralPath (Join-Path $DefaultLocalPrefix "bin/huxerui.exe")) "Zero-arg bundled installer did not publish to LOCALAPPDATA\HuxerUI"

        $null = Invoke-InstallerTest -ScriptPath $BundledInstaller -Arguments @(".", "-Yes") -ExpectedMessage "installed at"
        Assert-True ($global:SimulatedUserHome -eq $BundledSdk) "In-place '.' registration did not set HUXERUI_HOME to extracted directory"

        $null = Invoke-InstallerTest -ScriptPath $BundledInstaller `
            -Arguments @((Join-Path $BundledSdk "nested"), "-Yes") `
            -ExpectedExit 1 `
            -ExpectedMessage "cannot be inside the source SDK directory"
    } finally {
        Set-Location -LiteralPath $PreviousLocation
    }

    $global:SimulatedUserHome = $ArchivePrefix
    $null = Invoke-InstallerTest -ScriptPath $TestInstaller `
        -Arguments @("-Uninstall", "-Prefix", $ArchivePrefix, "-Yes") `
        -ExpectedMessage "removed from"
    Assert-True (-not (Test-Path -LiteralPath $ArchivePrefix)) "-Uninstall left installation prefix behind"
    Assert-True ($null -eq $global:SimulatedUserHome) "-Uninstall did not clear HUXERUI_HOME"

    Write-Host "Windows SDK installer tests passed."
} finally {
    Remove-Item Function:\global:Invoke-WebRequest -ErrorAction SilentlyContinue
    Remove-Variable -Scope Global -Name SimulatedUserHome, TestRequestLog, TestNetworkFailure, TestLatestVersion, TestLatestRedirectUri, HuxerUITestGetUserHome, HuxerUITestSetUserHome, HuxerUITestRemoveUserHome -ErrorAction SilentlyContinue
    $env:HUXERUI_HOME = $OriginalHome
    $env:HUXERUI_MIRROR = $OriginalMirror
    $env:Path = $OriginalPath
    $env:LOCALAPPDATA = $OriginalLocalAppData
    $env:TEST_FAIL_PREFIX = $OriginalFailPrefix
    Remove-Item -LiteralPath $TestRoot -Recurse -Force -ErrorAction SilentlyContinue
}
