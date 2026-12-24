[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Position = 0)]
    [string]$Prefix,
    [string]$Version,
    [string]$Archive,
    [switch]$Yes,
    [switch]$Uninstall,
    [switch]$Update,
    [switch]$Check,
    [switch]$Win7,
    [string]$Mirror,
    [string]$Sdk
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$UpstreamReleasesUrl = "https://github.com/HuxerUI/HuxerUI/releases"
$DefaultReleasesUrl = $UpstreamReleasesUrl
$ExplicitVersion = [bool]$Version
$ExplicitMirror = $PSBoundParameters.ContainsKey("Mirror")

function Fail([string]$Message) {
    throw "HuxerUI installer: $Message"
}

function Enable-Tls12 {
    try {
        $Protocol = [Net.ServicePointManager]::SecurityProtocol
        if ([int]$Protocol -ne 0 -and -not ($Protocol -band [Net.SecurityProtocolType]::Tls12)) {
            [Net.ServicePointManager]::SecurityProtocol = $Protocol -bor [Net.SecurityProtocolType]::Tls12
        }
    } catch {
        # Ignore on runtimes that manage TLS exclusively outside ServicePointManager.
    }
}

function Invoke-SdkDownload([string]$Uri, [string]$OutFile) {
    Enable-Tls12
    $PreviousProgressPreference = $ProgressPreference
    $ProgressPreference = "SilentlyContinue"
    try {
        Invoke-WebRequest -Uri $Uri -OutFile $OutFile -UseBasicParsing
    } finally {
        $ProgressPreference = $PreviousProgressPreference
    }
}

# Compute SHA-256 directly via .NET rather than Get-FileHash, which is a script function in
# Microsoft.PowerShell.Utility.psm1 and can fail when powershell.exe inherits a PowerShell 7+ PSModulePath.
function Get-FileSha256([string]$Path) {
    $FullPath = Get-AbsolutePath $Path
    $HasherType = "System.Security.Cryptography.SHA256CryptoServiceProvider" -as [type]
    $Hasher = if ($HasherType) {
        [System.Activator]::CreateInstance($HasherType)
    } else {
        [System.Security.Cryptography.SHA256]::Create()
    }
    try {
        $Stream = [System.IO.File]::OpenRead($FullPath)
        try {
            return ([System.BitConverter]::ToString($Hasher.ComputeHash($Stream)) -replace "-", "")
        } finally {
            $Stream.Dispose()
        }
    } finally {
        $Hasher.Dispose()
    }
}

function Get-AbsolutePath([string]$Path) {
    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $Path))
}

function Normalize-DirectoryPath([string]$Path) {
    $Full = Get-AbsolutePath $Path
    $Root = [System.IO.Path]::GetPathRoot($Full)
    if ($Full.Equals($Root, [System.StringComparison]::OrdinalIgnoreCase)) {
        return $Full
    }
    return $Full.TrimEnd('\', '/')
}

function Assert-SafeSdkLinks([string]$Root) {
    if (Test-SdkLink $Root) {
        Fail "SDK directory must not be a link: $Root"
    }
    $Link = Get-ChildItem -LiteralPath $Root -Recurse -Force -ErrorAction SilentlyContinue |
        Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint } |
        Select-Object -First 1
    if ($Link) {
        Fail "SDK contains an unsafe symbolic link: $($Link.FullName)"
    }
}

function Unblock-SdkFiles([string]$Root) {
    if (Get-Command Unblock-File -ErrorAction SilentlyContinue) {
        Get-ChildItem -LiteralPath $Root -Recurse -File -Force -ErrorAction SilentlyContinue |
            Unblock-File -ErrorAction SilentlyContinue
    }
}

function Test-HuxerUISdk([string]$Root) {
    return (Test-Path -LiteralPath (Join-Path $Root "bin/huxerui.exe") -PathType Leaf) -and
        (Test-Path -LiteralPath (Join-Path $Root "include/huxerui/huxerui.h") -PathType Leaf) -and
        (Test-Path -LiteralPath (Join-Path $Root "lib/cmake/HuxerUI/HuxerUIConfig.cmake") -PathType Leaf) -and
        (Test-Path -LiteralPath (Join-Path $Root "share/huxerui/resources/huxerui/resources.bin") -PathType Leaf)
}

# Preserve the installed SDK variant (windows vs windows-win7) across updates and version switches unless -Win7 overrides it.
function Get-SdkPackagePlatform([string]$Root) {
    $VariantPath = Join-Path $Root "share/huxerui/sdk-variant.txt"
    if (Test-Path -LiteralPath $VariantPath -PathType Leaf) {
        $Variant = (Get-Content -LiteralPath $VariantPath -TotalCount 1).Trim()
        if ($Variant -match '^windows-win7-') {
            return "windows-win7"
        }
    }
    return "windows"
}

function Resolve-SdkReleasesUrl([string]$Value, [string]$SourceName) {
    $Trimmed = if ($null -eq $Value) { "" } else { $Value.Trim() }
    if ($Trimmed -ieq "default") {
        return $UpstreamReleasesUrl
    }
    while ($Trimmed.Length -gt "https://".Length -and $Trimmed.EndsWith("/")) {
        $Trimmed = $Trimmed.Substring(0, $Trimmed.Length - 1)
    }
    if ($Trimmed -cnotmatch '^https://[A-Za-z0-9]([A-Za-z0-9.-]*[A-Za-z0-9])?(:[0-9]{1,5})?(/[A-Za-z0-9._~-]+)*$') {
        Fail "invalid SDK mirror in ${SourceName}: $Value (expected an HTTPS releases URL or 'default')"
    }
    $Rest = $Trimmed.Substring("https://".Length)
    $SlashIndex = $Rest.IndexOf("/")
    $Authority = if ($SlashIndex -ge 0) { $Rest.Substring(0, $SlashIndex) } else { $Rest }
    $ColonIndex = $Authority.IndexOf(":")
    if ($ColonIndex -ge 0) {
        $PortValue = 0
        if (-not [int]::TryParse($Authority.Substring($ColonIndex + 1), [ref]$PortValue) -or
            $PortValue -lt 1 -or $PortValue -gt 65535) {
            Fail "invalid SDK mirror port in ${SourceName}: $Value"
        }
    }
    if ($SlashIndex -ge 0) {
        foreach ($Segment in $Rest.Substring($SlashIndex + 1).Split("/")) {
            if ($Segment -eq "." -or $Segment -eq "..") {
                Fail "invalid SDK mirror path in ${SourceName}: $Value"
            }
        }
    }
    return $Trimmed
}

function Get-PersistedSdkMirror([string]$Root) {
    if (-not $Root) {
        return ""
    }
    $MirrorPath = Join-Path $Root "share/huxerui/sdk-mirror.txt"
    if (-not (Test-Path -LiteralPath $MirrorPath)) {
        return ""
    }
    if ((Test-SdkLink $MirrorPath) -or -not (Test-Path -LiteralPath $MirrorPath -PathType Leaf)) {
        Fail "SDK mirror configuration must be a regular file: $MirrorPath"
    }
    $Raw = Get-Content -LiteralPath $MirrorPath -TotalCount 1
    if ($null -eq $Raw -or [string]::IsNullOrWhiteSpace($Raw)) {
        return ""
    }
    return Resolve-SdkReleasesUrl $Raw $MirrorPath
}

function Write-PersistedSdkMirror([string]$Root, [string]$MirrorUrl) {
    $ShareDir = Join-Path $Root "share/huxerui"
    $MirrorPath = Join-Path $ShareDir "sdk-mirror.txt"
    if ((Test-SdkLink $ShareDir) -or (Test-SdkLink $MirrorPath)) {
        Fail "SDK mirror configuration must not be a link: $MirrorPath"
    }
    if (-not $MirrorUrl -or $MirrorUrl -ceq $UpstreamReleasesUrl) {
        if (Test-Path -LiteralPath $MirrorPath) {
            Remove-Item -LiteralPath $MirrorPath -Force
        }
        return
    }
    New-Item -ItemType Directory -Path $ShareDir -Force | Out-Null
    [IO.File]::WriteAllText($MirrorPath, "$MirrorUrl`n", [Text.UTF8Encoding]::new($false))
}

function Format-SdkVersionLabel([string]$Root, [string]$SdkVersion) {
    if ((Get-SdkPackagePlatform $Root) -eq "windows-win7") {
        return "$SdkVersion (win7)"
    }
    return $SdkVersion
}

function Get-SdkVersion([string]$Root) {
    $PreviousHome = $env:HUXERUI_HOME
    try {
        $env:HUXERUI_HOME = $Root
        $Result = & (Join-Path $Root "bin/huxerui.exe") --version
        if ($LASTEXITCODE -ne 0 -or $Result -notmatch '^huxerui ([0-9]+\.[0-9]+\.[0-9]+)$') {
            Fail "SDK CLI cannot report its release version: $Root"
        }
        return $Matches[1]
    } finally {
        $env:HUXERUI_HOME = $PreviousHome
    }
}

function Lock-Sdk {
    if (Test-SdkLink $Prefix) {
        Fail "installation prefix must not be a link: $Prefix"
    }
    try {
        return [IO.File]::Open("$Prefix.huxerui-lock", [IO.FileMode]::CreateNew, [IO.FileAccess]::Write,
            [IO.FileShare]::None)
    } catch {
        Fail "another installer may be using this SDK; inspect $Prefix.huxerui-lock before retrying"
    }
}

function Save-ExplicitSdkMirror {
    if (-not $ExplicitMirror -or $Check) {
        return
    }
    $SdkLock = Lock-Sdk
    try {
        Write-PersistedSdkMirror $Prefix $PersistedMirrorUrl
    } finally {
        $SdkLock.Dispose()
        Remove-Item -LiteralPath "$Prefix.huxerui-lock"
    }
}

function Confirm-Action([string]$Description) {
    Write-Host $Description
    if ($Yes) {
        return
    }
    $Answer = Read-Host "Continue? [y/N]"
    if ($Answer -notmatch "^(?i:y|yes)$") {
        Fail "cancelled"
    }
}

function Assert-SafePrefix([string]$Path) {
    $Root = [System.IO.Path]::GetPathRoot($Path)
    if ([string]::IsNullOrWhiteSpace($Path) -or
        $Path.Equals($Root, [System.StringComparison]::OrdinalIgnoreCase) -or
        $Path.Equals($env:USERPROFILE, [System.StringComparison]::OrdinalIgnoreCase)) {
        Fail "unsafe installation prefix: $Path"
    }
}

function Normalize-PathEntry([string]$Entry) {
    if ([string]::IsNullOrWhiteSpace($Entry)) {
        return ""
    }
    $Normalized = $Entry.Trim()
    if ($Normalized.Length -ge 2 -and $Normalized.StartsWith('"') -and $Normalized.EndsWith('"')) {
        $Normalized = $Normalized.Substring(1, $Normalized.Length - 2).Trim()
    }
    if ([string]::IsNullOrWhiteSpace($Normalized)) {
        return ""
    }
    $Normalized = $Normalized.Replace('/', '\')
    if ($Normalized -match '^[A-Za-z]:\\+$') {
        return $Normalized.Substring(0, 3)
    }
    if ($Normalized.Length -gt 1) {
        $Normalized = $Normalized.TrimEnd('\')
    }
    return $Normalized
}

function Update-PathList(
    [string]$RawPath,
    [string[]]$RemoveBins = @(),
    [string]$AddBin = "",
    [switch]$Prepend
) {
    $RemoveSet = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    if ($RemoveBins) {
        foreach ($Bin in $RemoveBins) {
            $NormalizedBin = Normalize-PathEntry $Bin
            if ($NormalizedBin) {
                [void]$RemoveSet.Add($NormalizedBin)
            }
        }
    }
    $NormalizedAdd = Normalize-PathEntry $AddBin
    if ($NormalizedAdd) {
        [void]$RemoveSet.Add($NormalizedAdd)
    }

    $Entries = [System.Collections.Generic.List[string]]::new()
    if ($Prepend -and $NormalizedAdd) {
        $Entries.Add($NormalizedAdd)
    }
    if ($RawPath) {
        foreach ($Entry in $RawPath.Split(";", [System.StringSplitOptions]::RemoveEmptyEntries)) {
            $NormalizedEntry = Normalize-PathEntry $Entry
            if (-not $NormalizedEntry -or $RemoveSet.Contains($NormalizedEntry)) {
                continue
            }
            $Entries.Add($Entry)
        }
    }
    if (-not $Prepend -and $NormalizedAdd) {
        $Entries.Add($NormalizedAdd)
    }
    return ($Entries -join ";")
}

function Test-PathContainsBin([string]$RawPath, [string]$ExpectedBin) {
    $Target = Normalize-PathEntry $ExpectedBin
    if (-not $RawPath -or -not $Target) {
        return $false
    }
    foreach ($Entry in $RawPath.Split(";", [System.StringSplitOptions]::RemoveEmptyEntries)) {
        if ((Normalize-PathEntry $Entry).Equals($Target, [System.StringComparison]::OrdinalIgnoreCase)) {
            return $true
        }
    }
    return $false
}

function Get-RegistryEnvironmentSnapshot([Microsoft.Win32.RegistryKey]$EnvKey) {
    $NoExpand = [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames
    $HomeValue = $EnvKey.GetValue("HUXERUI_HOME", $null, $NoExpand)
    $HasHome = ($null -ne $HomeValue)
    $HomeKind = if ($HasHome) {
        $EnvKey.GetValueKind("HUXERUI_HOME")
    } else {
        [Microsoft.Win32.RegistryValueKind]::String
    }
    $PathValue = $EnvKey.GetValue("Path", $null, $NoExpand)
    $HasPath = ($null -ne $PathValue)
    $PathKind = if ($HasPath) {
        $EnvKey.GetValueKind("Path")
    } else {
        [Microsoft.Win32.RegistryValueKind]::ExpandString
    }
    return [pscustomobject]@{
        HasHome  = $HasHome
        Home     = if ($HasHome) { [string]$HomeValue } else { $null }
        HomeKind = $HomeKind
        HasPath  = $HasPath
        Path     = if ($HasPath) { [string]$PathValue } else { $null }
        PathKind = $PathKind
    }
}

function Set-RegistryPathValue([Microsoft.Win32.RegistryKey]$EnvKey, [string]$PathValue) {
    if ([string]::IsNullOrEmpty($PathValue)) {
        $EnvKey.DeleteValue("Path", $false)
    } else {
        $EnvKey.SetValue("Path", $PathValue, [Microsoft.Win32.RegistryValueKind]::ExpandString)
    }
    $EnvKey.Flush()
}

function Restore-RegistryPathValue([Microsoft.Win32.RegistryKey]$EnvKey, [pscustomobject]$Snapshot) {
    if ($Snapshot.HasPath) {
        $EnvKey.SetValue("Path", $Snapshot.Path, $Snapshot.PathKind)
    } else {
        $EnvKey.DeleteValue("Path", $false)
    }
    $EnvKey.Flush()
}

function Update-ProcessEnvironment([string]$SdkRoot, [string[]]$PreviousBins = @()) {
    $NormalizedRoot = Normalize-PathEntry $SdkRoot
    $SdkBin = Normalize-PathEntry (Join-Path $NormalizedRoot "bin")
    $RemoveBins = [System.Collections.Generic.List[string]]::new()
    if ($PreviousBins) {
        foreach ($Bin in $PreviousBins) {
            if ($Bin) {
                $RemoveBins.Add($Bin)
            }
        }
    }
    $ProcessHome = [Environment]::GetEnvironmentVariable("HUXERUI_HOME", "Process")
    if ($ProcessHome) {
        $RemoveBins.Add((Join-Path $ProcessHome "bin"))
    }
    $CurrentProcessPath = [Environment]::GetEnvironmentVariable("Path", "Process")
    $NewProcessPath = Update-PathList -RawPath $CurrentProcessPath -RemoveBins $RemoveBins.ToArray() -AddBin $SdkBin -Prepend
    [Environment]::SetEnvironmentVariable("HUXERUI_HOME", $NormalizedRoot, "Process")
    [Environment]::SetEnvironmentVariable("Path", $NewProcessPath, "Process")
}

function Remove-ProcessEnvironment([string]$SdkRoot) {
    $NormalizedRoot = Normalize-PathEntry $SdkRoot
    $SdkBin = Normalize-PathEntry (Join-Path $NormalizedRoot "bin")
    $ProcessHome = [Environment]::GetEnvironmentVariable("HUXERUI_HOME", "Process")
    if ($ProcessHome -and (Normalize-PathEntry $ProcessHome).Equals($NormalizedRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
        [Environment]::SetEnvironmentVariable("HUXERUI_HOME", $null, "Process")
    }
    $CurrentProcessPath = [Environment]::GetEnvironmentVariable("Path", "Process")
    if ($CurrentProcessPath) {
        $NewProcessPath = Update-PathList -RawPath $CurrentProcessPath -RemoveBins @($SdkBin)
        [Environment]::SetEnvironmentVariable("Path", $NewProcessPath, "Process")
    }
}

# Write Path directly with REG_EXPAND_SZ first so %VAR% entries stay intact, then update HUXERUI_HOME via .NET
# to trigger its native WM_SETTINGCHANGE broadcast without compiling helper C# code via Add-Type.
function Set-UserEnvironment([string]$SdkRoot) {
    $NormalizedRoot = Normalize-PathEntry $SdkRoot
    $SdkBin = Normalize-PathEntry (Join-Path $NormalizedRoot "bin")
    $Snapshot = $null
    $RemoveBins = [System.Collections.Generic.List[string]]::new()

    $EnvKey = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey("Environment")
    if ($null -eq $EnvKey) {
        Fail "cannot open HKCU\Environment to configure user environment variables"
    }
    try {
        $Snapshot = Get-RegistryEnvironmentSnapshot $EnvKey
        if ($Snapshot.HasHome -and $Snapshot.Home) {
            $RemoveBins.Add((Join-Path $Snapshot.Home "bin"))
            if ($Snapshot.HomeKind -eq [Microsoft.Win32.RegistryValueKind]::ExpandString) {
                $ExpandedHome = [Environment]::ExpandEnvironmentVariables($Snapshot.Home)
                if ($ExpandedHome) {
                    $RemoveBins.Add((Join-Path $ExpandedHome "bin"))
                }
            }
        }
        $NewPath = Update-PathList -RawPath $Snapshot.Path -RemoveBins $RemoveBins.ToArray() -AddBin $SdkBin
        Set-RegistryPathValue $EnvKey $NewPath
    } finally {
        $EnvKey.Dispose()
    }

    try {
        [Environment]::SetEnvironmentVariable("HUXERUI_HOME", $NormalizedRoot, "User")

        $VerifyKey = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey("Environment", $false)
        if ($null -eq $VerifyKey) {
            Fail "cannot reopen HKCU\Environment to verify user environment variables"
        }
        try {
            $Verified = Get-RegistryEnvironmentSnapshot $VerifyKey
        } finally {
            $VerifyKey.Dispose()
        }
        if (-not $Verified.HasHome -or
            -not (Normalize-PathEntry $Verified.Home).Equals($NormalizedRoot, [System.StringComparison]::OrdinalIgnoreCase) -or
            -not $Verified.HasPath -or
            -not (Test-PathContainsBin $Verified.Path $SdkBin)) {
            Fail "user environment verification failed in HKCU\Environment for $([Environment]::UserName)"
        }
    } catch {
        $OriginalError = $_
        try {
            $RollbackKey = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey("Environment")
            if ($null -ne $RollbackKey) {
                try {
                    Restore-RegistryPathValue $RollbackKey $Snapshot
                    if ($Snapshot.HasHome -and $Snapshot.HomeKind -ne [Microsoft.Win32.RegistryValueKind]::String) {
                        $RollbackKey.SetValue("HUXERUI_HOME", $Snapshot.Home, $Snapshot.HomeKind)
                        $RollbackKey.Flush()
                    }
                } finally {
                    $RollbackKey.Dispose()
                }
            }
            if (-not $Snapshot.HasHome) {
                [Environment]::SetEnvironmentVariable("HUXERUI_HOME", $null, "User")
            } elseif ($Snapshot.HomeKind -eq [Microsoft.Win32.RegistryValueKind]::String) {
                [Environment]::SetEnvironmentVariable("HUXERUI_HOME", $Snapshot.Home, "User")
            }
        } catch {
            Write-Warning "HuxerUI installer: failed to restore previous user environment: $_"
        }
        throw $OriginalError
    }

    Update-ProcessEnvironment $NormalizedRoot $RemoveBins.ToArray()
}

function Remove-UserEnvironment([string]$SdkRoot) {
    $NormalizedRoot = Normalize-PathEntry $SdkRoot
    $SdkBin = Normalize-PathEntry (Join-Path $NormalizedRoot "bin")
    $EnvKey = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey("Environment", $true)
    if ($null -eq $EnvKey) {
        Remove-ProcessEnvironment $NormalizedRoot
        return
    }
    $MatchesUserHome = $false
    try {
        $Snapshot = Get-RegistryEnvironmentSnapshot $EnvKey
        if ($Snapshot.HasHome -and
            (Normalize-PathEntry $Snapshot.Home).Equals($NormalizedRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
            $MatchesUserHome = $true
            if ($Snapshot.HasPath) {
                $NewPath = Update-PathList -RawPath $Snapshot.Path -RemoveBins @($SdkBin)
                Set-RegistryPathValue $EnvKey $NewPath
            }
        }
    } finally {
        $EnvKey.Dispose()
    }
    if ($MatchesUserHome) {
        [Environment]::SetEnvironmentVariable("HUXERUI_HOME", $null, "User")
    }
    Remove-ProcessEnvironment $NormalizedRoot
}

function Write-UserEnvironmentSummary([string]$SdkRoot, [switch]$IncludeCurrentSessionHint) {
    $NormalizedRoot = Normalize-PathEntry $SdkRoot
    $SdkBin = Normalize-PathEntry (Join-Path $NormalizedRoot "bin")
    $UserName = [Environment]::UserName
    $UserDomain = [Environment]::UserDomainName
    $Account = if ($UserDomain -and -not $UserDomain.Equals($UserName, [System.StringComparison]::OrdinalIgnoreCase)) {
        "$UserDomain\$UserName"
    } else {
        $UserName
    }
    Write-Host "Updated user environment ($Account):"
    Write-Host "  HUXERUI_HOME = $NormalizedRoot"
    Write-Host "  User Path   += $SdkBin"
    if ($IncludeCurrentSessionHint) {
        Write-Host "Current PowerShell session updated (when run directly). For other terminals or IDEs (VS Code, CLion, Windows Terminal), restart the entire application."
    } else {
        Write-Host "Restart the terminal or IDE (the entire application for VS Code, CLion, or Windows Terminal) to use the updated user environment."
    }
}

function Test-SdkLink([string]$Path) {
    $Item = Get-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
    return $Item -and ($Item.Attributes -band [IO.FileAttributes]::ReparsePoint)
}

function Assert-SdkSelection([string]$Root, [string]$ExpectedVersion) {
    if (-not (Test-HuxerUISdk $Root) -or
        -not (Test-Path -LiteralPath (Join-Path $Root "share/huxerui/tools") -PathType Container) -or
        -not (Test-Path -LiteralPath (Join-Path $Root "share/huxerui/skills/huxerui-app-development") -PathType Container)) {
        Fail "SDK directory is incomplete: $Root"
    }
    if ((Get-SdkVersion $Root) -ne $ExpectedVersion) {
        Fail "SDK version does not match $($ExpectedVersion): $Root"
    }
    $PreviousHome = $env:HUXERUI_HOME
    try {
        $env:HUXERUI_HOME = $Root
        & (Join-Path $Root "bin/huxerui.exe") sdk --help 2>&1 | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Fail "HuxerUI $ExpectedVersion does not support SDK switching"
        }
    } finally {
        $env:HUXERUI_HOME = $PreviousHome
    }
}

function Write-SdkSelection {
    Write-Host "Selected HuxerUI SDK $Version at $Prefix"
    Write-UserEnvironmentSummary $Prefix
}

function Select-Sdk {
    Assert-SdkSelection $Prefix $Version
    Write-PersistedSdkMirror $Prefix $PersistedMirrorUrl
    Set-UserEnvironment $Prefix
}

if ($Sdk -and $Sdk -notin @("list", "use", "update")) {
    Fail "invalid SDK command '$Sdk'; expected list, use, or update"
}
if ($Sdk -eq "list" -and $ExplicitMirror) {
    Fail "-Mirror cannot be combined with -Sdk list"
}
if ($Check -and -not $Update -and $Sdk -ne "update") {
    Fail "-Check requires an update"
}
if ($Update -and (-not $Prefix -or $Uninstall)) {
    Fail "-Update requires -Prefix and cannot be combined with -Uninstall"
}
if ($Sdk -and (-not $Prefix -or $Update -or $Uninstall -or $Archive)) {
    Fail "SDK management requires the current SDK prefix"
}
if ($Uninstall -and ($Version -or $Archive -or $Win7 -or $ExplicitMirror)) {
    Fail "-Uninstall cannot be combined with -Version, -Archive, -Win7, or -Mirror"
}
if ($Win7 -and $Archive) {
    Fail "-Win7 cannot be combined with -Archive"
}
if ($Version -and $Archive) {
    Fail "-Version and -Archive cannot be combined"
}
if ($ExplicitMirror -and $Archive) {
    Fail "-Mirror and -Archive cannot be combined"
}
if (-not $env:LOCALAPPDATA) {
    Fail "LOCALAPPDATA is not configured"
}
if (-not $Prefix) {
    $Prefix = Join-Path $env:LOCALAPPDATA "HuxerUI"
}
$Prefix = Normalize-DirectoryPath $Prefix
Assert-SafePrefix $Prefix

if ($Sdk) {
    if (-not (Test-HuxerUISdk $Prefix)) {
        Fail "SDK management requires an installed SDK: $Prefix"
    }
    $CurrentPrefix = $Prefix
    $CurrentVersion = Get-SdkVersion $CurrentPrefix
    $OriginalPrefix = $CurrentPrefix
    $VersionsDirectory = Split-Path -Parent $CurrentPrefix
    if ($VersionsDirectory.EndsWith("-versions", [StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path -Leaf $CurrentPrefix) -eq $CurrentVersion) {
        $OriginalPrefix = $VersionsDirectory.Substring(0, $VersionsDirectory.Length - "-versions".Length)
    } else {
        $VersionsDirectory = "$OriginalPrefix-versions"
    }
    if (Test-SdkLink $VersionsDirectory) {
        Fail "SDK versions directory must not be a link: $VersionsDirectory"
    }
    if ($Sdk -eq "list") {
        $DefaultPrefix = [Environment]::GetEnvironmentVariable("HUXERUI_HOME", "User")
        Write-Host "Installed HuxerUI SDKs (* default):"
        if (Test-HuxerUISdk $OriginalPrefix) {
            $Marker = if ($OriginalPrefix -eq $DefaultPrefix) { "*" } else { " " }
            $VersionLabel = Format-SdkVersionLabel $OriginalPrefix (Get-SdkVersion $OriginalPrefix)
            Write-Host ("{0} {1,-17} {2}" -f $Marker, $VersionLabel, $OriginalPrefix)
        }
        if (Test-Path -LiteralPath $VersionsDirectory -PathType Container) {
            Get-ChildItem -LiteralPath $VersionsDirectory -Directory | Where-Object {
                $_.Name -match '^\d+\.\d+\.\d+$' -and
                -not ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -and (Test-HuxerUISdk $_.FullName)
            } | ForEach-Object {
                $Marker = if ($_.FullName -eq $DefaultPrefix) { "*" } else { " " }
                $VersionLabel = Format-SdkVersionLabel $_.FullName $_.Name
                Write-Host ("{0} {1,-17} {2}" -f $Marker, $VersionLabel, $_.FullName)
            }
        }
        exit 0
    }
    if ($Sdk -eq "use" -and $Version -cnotmatch '^v?[0-9]+\.[0-9]+\.[0-9]+$') {
        Fail "expected a major.minor.patch release version"
    }
    if ($Sdk -eq "update" -and $Version) {
        Fail "SDK update selects the latest stable release; use sdk use to select a version"
    }
}

if ($Uninstall) {
    if (-not (Test-HuxerUISdk $Prefix)) {
        Fail "refusing to remove a directory that is not a HuxerUI SDK: $Prefix"
    }
    Confirm-Action "Uninstall HuxerUI SDK`n  SDK: $Prefix"
    $SdkLock = Lock-Sdk
    try {
        Remove-UserEnvironment $Prefix
        Remove-Item -LiteralPath $Prefix -Recurse -Force
    } finally {
        $SdkLock.Dispose()
        Remove-Item -LiteralPath "$Prefix.huxerui-lock"
    }
    Write-Host "HuxerUI SDK removed from $Prefix"
    exit 0
}

$Architecture = $(if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }).ToLowerInvariant()

if ($Architecture -notin @("amd64", "x64", "x86_64")) {
    Fail "Windows SDK archives currently support x86_64 hosts only"
}

$HostArchitecture = "x86_64"
$PackagePlatform = if ($Win7) { "windows-win7" } else { "windows" }
$CurrentPackagePlatform = "windows"

if ($Update) {
    if (-not (Test-HuxerUISdk $Prefix)) {
        Fail "-Update requires an installed HuxerUI SDK: $Prefix"
    }
    if (Test-Path -LiteralPath (Join-Path $Prefix "CMakeLists.txt")) {
        Fail "refusing to update a source checkout"
    }
    $CurrentVersion = Get-SdkVersion $Prefix
    $CurrentPackagePlatform = Get-SdkPackagePlatform $Prefix
    if (-not $Win7) {
        $PackagePlatform = $CurrentPackagePlatform
    }
} elseif ($Sdk) {
    $CurrentPackagePlatform = Get-SdkPackagePlatform $CurrentPrefix
    if (-not $Win7) {
        $PackagePlatform = $CurrentPackagePlatform
    }
}

$LocalSdkDir = $null
$InPlaceInstall = $false
if (-not $Uninstall -and -not $Update -and -not $Sdk -and -not $Archive -and -not $ExplicitVersion -and -not $Win7 -and $PSScriptRoot) {
    $CandidateDir = Normalize-DirectoryPath $PSScriptRoot
    if ((Test-HuxerUISdk $CandidateDir) -and -not (Test-Path -LiteralPath (Join-Path $CandidateDir "CMakeLists.txt"))) {
        $LocalSdkDir = $CandidateDir
    }
}

$DefaultMirrorUrl = Resolve-SdkReleasesUrl $DefaultReleasesUrl "DefaultReleasesUrl"
$ExistingMirror = ""
if (-not $ExplicitMirror) {
    if ($Sdk) {
        $ExistingMirror = Get-PersistedSdkMirror $CurrentPrefix
    } elseif ((Test-Path -LiteralPath $Prefix) -and (Test-HuxerUISdk $Prefix)) {
        $ExistingMirror = Get-PersistedSdkMirror $Prefix
    }
    if (-not $ExistingMirror -and $LocalSdkDir) {
        $ExistingMirror = Get-PersistedSdkMirror $LocalSdkDir
    }
}

if ($ExplicitMirror) {
    $ReleasesUrl = Resolve-SdkReleasesUrl $Mirror "-Mirror"
} elseif (-not [string]::IsNullOrEmpty($env:HUXERUI_MIRROR)) {
    $ReleasesUrl = Resolve-SdkReleasesUrl $env:HUXERUI_MIRROR "HUXERUI_MIRROR"
} elseif ($ExistingMirror) {
    $ReleasesUrl = $ExistingMirror
} else {
    $ReleasesUrl = $DefaultMirrorUrl
}
$PersistedMirrorUrl = if ($ExplicitMirror) {
    $ReleasesUrl
} elseif ($ExistingMirror) {
    $ExistingMirror
} else {
    $DefaultMirrorUrl
}

if ($LocalSdkDir) {
    if (-not (Test-Path -LiteralPath (Join-Path $LocalSdkDir "share/huxerui/tools/windows/$HostArchitecture") -PathType Container)) {
        Fail "SDK directory does not match this host (windows-$HostArchitecture): $LocalSdkDir"
    }
    if ((Test-Path -LiteralPath $Prefix) -and -not (Test-HuxerUISdk $Prefix)) {
        Fail "installation prefix exists but is not a HuxerUI SDK: $Prefix (choose another directory with -Prefix <path>)"
    }
    $NormalizedPrefix = Normalize-DirectoryPath $Prefix
    if ($NormalizedPrefix.Equals($LocalSdkDir, [StringComparison]::OrdinalIgnoreCase)) {
        $InPlaceInstall = $true
    } elseif ($NormalizedPrefix.StartsWith("$LocalSdkDir\", [StringComparison]::OrdinalIgnoreCase)) {
        Fail "installation prefix cannot be inside the source SDK directory: $Prefix"
    } elseif ($LocalSdkDir.StartsWith("$NormalizedPrefix\", [StringComparison]::OrdinalIgnoreCase)) {
        Fail "installation prefix cannot contain the source SDK directory: $Prefix"
    }

    if ($InPlaceInstall) {
        Confirm-Action "Register HuxerUI SDK in place`n  SDK: $Prefix"
        Assert-SafeSdkLinks $Prefix
        Unblock-SdkFiles $Prefix
        Get-SdkVersion $Prefix | Out-Null
        $SdkLock = Lock-Sdk
        try {
            Write-PersistedSdkMirror $Prefix $PersistedMirrorUrl
            Set-UserEnvironment $Prefix
        } finally {
            $SdkLock.Dispose()
            Remove-Item -LiteralPath "$Prefix.huxerui-lock"
        }
        Write-Host "HuxerUI SDK installed at $Prefix"
        Write-UserEnvironmentSummary $Prefix -IncludeCurrentSessionHint
        exit 0
    }
    Confirm-Action "Install HuxerUI SDK`n  Source: $LocalSdkDir`n  SDK: $Prefix"
} else {
    $ReleaseTag = $null
    if (-not $Archive) {
        if (-not $Version) {
            Enable-Tls12
            $PreviousProgressPreference = $ProgressPreference
            $ProgressPreference = "SilentlyContinue"
            try {
                $Response = (Invoke-WebRequest -Uri "$ReleasesUrl/latest" -Method Head -UseBasicParsing).BaseResponse
                $ReleaseUri = if ($Response -is [System.Net.HttpWebResponse]) {
                    $Response.ResponseUri
                } else {
                    $Response.RequestMessage.RequestUri
                }
            } catch {
                Fail "failed to resolve the latest HuxerUI release: $_"
            } finally {
                $ProgressPreference = $PreviousProgressPreference
            }

            if (-not $ReleaseUri -or $ReleaseUri.Scheme -ne "https" -or
                $ReleaseUri.AbsolutePath.TrimEnd('/') -cnotmatch '/tag/(v[0-9A-Za-z._-]+)$') {
                Fail "latest HuxerUI release did not redirect to a valid tag: $ReleaseUri"
            }
            $ReleaseTag = $Matches[1]
            $Version = $ReleaseTag.Substring(1)
        } else {
            $Version = $Version.TrimStart("v")
            $ReleaseTag = "v$Version"
        }
        if ($Version -notmatch "^[0-9A-Za-z._-]+$") {
            Fail "invalid version: $Version"
        }

        $ArchiveName = "huxerui-sdk-$Version-$PackagePlatform-$HostArchitecture.zip"
        $ArchiveSource = "$ReleasesUrl/download/$ReleaseTag/$ArchiveName"
        $ArchiveDisplay = $ArchiveSource
    } else {
        $Archive = Get-AbsolutePath $Archive
        if (-not (Test-Path -LiteralPath $Archive -PathType Leaf)) {
            Fail "archive does not exist: $Archive"
        }
        $ArchiveName = Split-Path -Leaf $Archive
        $ArchiveDisplay = $Archive
    }

    if ($ArchiveName -notmatch "^huxerui-sdk-.+-(windows(?:-win7)?)-x86_64\.zip$") {
        Fail "archive does not match this host: $ArchiveName"
    }
    $PackagePlatform = $Matches[1]
    if ((Test-Path -LiteralPath $Prefix) -and -not (Test-HuxerUISdk $Prefix)) {
        Fail "installation prefix exists but is not a HuxerUI SDK: $Prefix (choose another directory with -Prefix <path>)"
    }

    if ($Update) {
        if ($ArchiveName -notmatch '^huxerui-sdk-([0-9]+\.[0-9]+\.[0-9]+)-(windows(?:-win7)?)-x86_64\.zip$') {
            Fail "expected a major.minor.patch release version"
        }
        $Version = $Matches[1]
        $PackagePlatform = $Matches[2]
        Write-Host "Update HuxerUI SDK`n  SDK: $Prefix`n  Current: $CurrentVersion ($CurrentPackagePlatform-$HostArchitecture)`n  Target: $Version ($PackagePlatform-$HostArchitecture)`n  Package: $PackagePlatform-$HostArchitecture"
        if ([version]$CurrentVersion -eq [version]$Version -and $CurrentPackagePlatform -eq $PackagePlatform) {
            Save-ExplicitSdkMirror
            Write-Host "HuxerUI SDK is already at the requested version."
            exit 0
        }
        if (-not $ExplicitVersion -and -not $Archive -and $CurrentPackagePlatform -eq $PackagePlatform -and [version]$CurrentVersion -gt [version]$Version) {
            Save-ExplicitSdkMirror
            Write-Host "The installed SDK is newer; use --version to explicitly downgrade."
            exit 0
        }
        if ($Check) {
            Write-Host "HuxerUI SDK update available."
            exit 0
        }
        Confirm-Action "The entire SDK will be replaced, including local modifications. Stop SDK builds and tools first."
    } elseif ($Sdk) {
        if ($Version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') {
            Fail "expected a major.minor.patch release version"
        }
        if ($Sdk -eq "update") {
            Write-Host "Current HuxerUI SDK: $CurrentVersion"
            Write-Host "Latest stable SDK: $Version"
            if ([version]$CurrentVersion -gt [version]$Version) {
                Save-ExplicitSdkMirror
                Write-Host "The installed SDK is newer than the latest stable release."
                exit 0
            }
            if ([version]$CurrentVersion -eq [version]$Version) {
                Save-ExplicitSdkMirror
                Write-Host "HuxerUI SDK is up to date."
                exit 0
            }
            if ($Check) {
                Write-Host "HuxerUI SDK update available."
                exit 0
            }
        }
        if ([version]$Version -lt [version]"0.4.0") {
            Fail "SDK switching starts with HuxerUI 0.4.0"
        }

        $Prefix = Join-Path $VersionsDirectory $Version
        if ($Version -eq $CurrentVersion) {
            $Prefix = $CurrentPrefix
        } elseif (-not (Test-Path -LiteralPath $Prefix) -and (Test-HuxerUISdk $OriginalPrefix) -and
            (Get-SdkVersion $OriginalPrefix) -eq $Version) {
            $Prefix = $OriginalPrefix
        }
        if (Test-SdkLink $Prefix) {
            Fail "SDK directory must not be a link: $Prefix"
        }
        if (Test-Path -LiteralPath $Prefix) {
            if ($Sdk -eq "update") {
                Confirm-Action "Switch to the installed HuxerUI SDK $Version at $Prefix"
            }
            $SdkLock = Lock-Sdk
            try {
                Select-Sdk
            } finally {
                $SdkLock.Dispose()
                Remove-Item -LiteralPath "$Prefix.huxerui-lock"
            }
            Write-SdkSelection
            exit 0
        }
        Confirm-Action "Install and select HuxerUI SDK $Version at $Prefix"
    } else {
        Confirm-Action "Install HuxerUI SDK`n  Archive: $ArchiveDisplay`n  SDK: $Prefix"
    }
}

$TemporaryDirectory = Join-Path ([System.IO.Path]::GetTempPath()) ("huxerui-sdk-" + [guid]::NewGuid())
$StagingDirectory = $null
$BackupDirectory = $null
$SdkLock = $null
New-Item -ItemType Directory -Path $TemporaryDirectory | Out-Null
try {
    if ($LocalSdkDir) {
        Assert-SafeSdkLinks $LocalSdkDir
        $Parent = Split-Path -Parent $Prefix
        New-Item -ItemType Directory -Path $Parent -Force | Out-Null
        $SdkLock = Lock-Sdk
        $StagingDirectory = Join-Path $Parent (".huxerui-install-" + [guid]::NewGuid())
        New-Item -ItemType Directory -Path $StagingDirectory | Out-Null
        Get-ChildItem -LiteralPath $LocalSdkDir -Force | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination $StagingDirectory -Recurse -Force
        }
        Unblock-SdkFiles $StagingDirectory
        if (-not (Test-HuxerUISdk $StagingDirectory)) {
            Fail "staged HuxerUI SDK is incomplete"
        }
        Get-SdkVersion $StagingDirectory | Out-Null
        Write-PersistedSdkMirror $StagingDirectory $PersistedMirrorUrl
    } else {
        if ($Update) {
            $SdkLock = Lock-Sdk
            if ((Get-SdkVersion $Prefix) -ne $CurrentVersion) {
                Fail "SDK changed during the update check; retry"
            }
        }
        if (-not $Archive) {
            $Archive = Join-Path $TemporaryDirectory $ArchiveName
            Write-Host "Downloading $ArchiveName..."
            Invoke-SdkDownload $ArchiveSource $Archive
            Invoke-SdkDownload "$ArchiveSource.sha256" "$Archive.sha256"
        }

        $ChecksumPath = "$Archive.sha256"
        if (-not (Test-Path -LiteralPath $ChecksumPath -PathType Leaf)) {
            Fail "archive checksum does not exist: $ChecksumPath"
        }
        $ChecksumParts = ((Get-Content -LiteralPath $ChecksumPath -TotalCount 1).Trim() -split "\s+")
        if ($ChecksumParts.Count -lt 2 -or $ChecksumParts[1] -ne $ArchiveName) {
            Fail "archive checksum is malformed or names a different file: $ChecksumPath"
        }
        $ActualChecksum = Get-FileSha256 $Archive
        if (-not $ActualChecksum.Equals($ChecksumParts[0], [System.StringComparison]::OrdinalIgnoreCase)) {
            Fail "archive checksum does not match: $ArchiveName"
        }

        $ExtractDirectory = Join-Path $TemporaryDirectory "extract"
        $ArchiveRoot = $ArchiveName.Substring(0, $ArchiveName.Length - ".zip".Length)
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $Zip = [IO.Compression.ZipFile]::OpenRead($Archive)
        try {
            foreach ($Entry in $Zip.Entries) {
                $Name = $Entry.FullName.Replace('\', '/')
                if (-not $Name.StartsWith("$ArchiveRoot/", [StringComparison]::Ordinal) -or
                    $Name -match '(^|/)\.\.(/|$)|:' -or
                    (($Entry.ExternalAttributes -shr 16) -band 0xF000) -eq 0xA000) {
                    Fail "archive contains an invalid path or symbolic link"
                }
            }
        } finally {
            $Zip.Dispose()
        }
        Write-Host "Extracting $ArchiveName..."
        [IO.Compression.ZipFile]::ExtractToDirectory($Archive, $ExtractDirectory)
        $ExtractedSdk = Join-Path $ExtractDirectory $ArchiveRoot
        if (-not (Test-HuxerUISdk $ExtractedSdk)) {
            Fail "archive does not contain a complete HuxerUI SDK"
        }
        if ($Update -and (Get-SdkVersion $ExtractedSdk) -ne $Version) {
            Fail "archive SDK version does not match $Version"
        }
        if ($Sdk) {
            Assert-SdkSelection $ExtractedSdk $Version
        }

        $Parent = Split-Path -Parent $Prefix
        New-Item -ItemType Directory -Path $Parent -Force | Out-Null
        if (-not $SdkLock) {
            $SdkLock = Lock-Sdk
        }
        if ($Sdk -and (Test-Path -LiteralPath $Prefix)) {
            Select-Sdk
            Write-SdkSelection
            exit 0
        }
        $StagingDirectory = Join-Path $Parent (".huxerui-install-" + [guid]::NewGuid())
        Move-Item -LiteralPath $ExtractedSdk -Destination $StagingDirectory
        Unblock-SdkFiles $StagingDirectory
        Write-PersistedSdkMirror $StagingDirectory $PersistedMirrorUrl
    }
    if (Test-Path -LiteralPath $Prefix) {
        $BackupDirectory = Join-Path $Parent (".huxerui-backup-" + [guid]::NewGuid())
        Move-Item -LiteralPath $Prefix -Destination $BackupDirectory
    }
    try {
        Move-Item -LiteralPath $StagingDirectory -Destination $Prefix
        $StagingDirectory = $null
        if ($Update) {
            if ((Get-SdkVersion $Prefix) -ne $Version) {
                Fail "installed SDK version does not match $Version"
            }
        } elseif ($Sdk) {
            Select-Sdk
        } else {
            Set-UserEnvironment $Prefix
        }
    } catch {
        Remove-Item -LiteralPath $Prefix -Recurse -Force -ErrorAction SilentlyContinue
        if ($BackupDirectory -and (Test-Path -LiteralPath $BackupDirectory)) {
            Move-Item -LiteralPath $BackupDirectory -Destination $Prefix
            $BackupDirectory = $null
        }
        throw
    }

    if ($BackupDirectory -and (Test-Path -LiteralPath $BackupDirectory)) {
        Remove-Item -LiteralPath $BackupDirectory -Recurse -Force
        $BackupDirectory = $null
    }
} finally {
    if ($SdkLock) {
        $SdkLock.Dispose()
        Remove-Item -LiteralPath "$Prefix.huxerui-lock"
    }
    if ($StagingDirectory -and (Test-Path -LiteralPath $StagingDirectory)) {
        Remove-Item -LiteralPath $StagingDirectory -Recurse -Force
    }
    if ($BackupDirectory -and (Test-Path -LiteralPath $BackupDirectory)) {
        Write-Warning "Previous HuxerUI SDK remains at $BackupDirectory"
    }
    if (Test-Path -LiteralPath $TemporaryDirectory) {
        Remove-Item -LiteralPath $TemporaryDirectory -Recurse -Force
    }
}

if ($Sdk) {
    Write-SdkSelection
} else {
    Write-Host "HuxerUI SDK installed at $Prefix"
    if (-not $Update) {
        Write-UserEnvironmentSummary $Prefix -IncludeCurrentSessionHint
    }
}
