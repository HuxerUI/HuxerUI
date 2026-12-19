$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$env:HUXERUI_HOME = $env:GITHUB_WORKSPACE
cmake -S . -B build-cli -G Ninja -DCMAKE_BUILD_TYPE=Release -DHUXERUI_BUILD_EXAMPLES=OFF -DHUXERUI_BUILD_TESTS=OFF
cmake --build build-cli --target huxerui_cli
$cli = (Resolve-Path build-cli/bin/huxerui.exe).Path
$wix = Join-Path $env:MCPP_XLINGS_OVERRIDE_XIM_WIX 'tool/tools/net6.0/any/wix.exe'
Set-Location $env:RUNNER_TEMP
& $cli create app InstallerDemo --build-system mcpp --platform windows --agent none
Set-Location InstallerDemo
Rename-Item platform/windows/package/mcpp.toml.example mcpp.toml
& $cli package windows --build-system mcpp
$bundle = Get-ChildItem dist/windows/*.exe | Select-Object -First 1
if (-not $bundle) { throw 'Missing setup executable' }
& $wix burn extract $bundle.FullName -oba ux -o chain
foreach ($file in 'installer.exe', 'mbanative.dll', 'installer.resources/huxerui/resources.bin') {
    if (-not (Test-Path "ux/$file" -PathType Leaf)) { throw "Missing bootstrapper payload $file" }
}
$msi = Get-ChildItem -Recurse -Filter '*.msi' chain | Select-Object -First 1
if (-not $msi) { throw 'Missing chained application MSI' }
$installer = New-Object -ComObject WindowsInstaller.Installer
$db = $installer.GetType().InvokeMember('OpenDatabase', 'InvokeMethod', $null, $installer, @($msi.FullName, 0))
$view = $db.GetType().InvokeMember('OpenView', 'InvokeMethod', $null, $db, @('SELECT `FileName` FROM `File`'))
$view.GetType().InvokeMember('Execute', 'InvokeMethod', $null, $view, $null)
$files = while ($row = $view.GetType().InvokeMember('Fetch', 'InvokeMethod', $null, $view, $null)) {
    $row.GetType().InvokeMember('StringData', 'GetProperty', $null, $row, @(1))
}
if (-not ($files -like '*InstallerDemo.exe') -or -not ($files -like '*resources.bin')) {
    throw 'Application or application resources missing from MSI'
}
if (($files -like '*installer.exe') -or ($files -like '*mbanative.dll')) {
    throw 'Installer payload leaked into the application MSI'
}
