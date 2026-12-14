# Opt-in only on an isolated Windows CI runner; never starts the player or a GUI.
param([Parameter(Mandatory = $true)][string]$Installer,
      [Parameter(Mandatory = $true)][string]$TestDirectory,
      [Parameter(Mandatory = $true)][string]$AppId)
$ErrorActionPreference = 'Stop'
function Assert($Condition, [string]$Message) {
    if (-not $Condition) { throw $Message }
}
function Registry([string]$Scope, [string]$Key, [string]$Name) {
    $hive = if ($Scope -eq 'all') { [Microsoft.Win32.RegistryHive]::LocalMachine } else { [Microsoft.Win32.RegistryHive]::CurrentUser }
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hive, [Microsoft.Win32.RegistryView]::Registry32)
    try {
        $entry = $base.OpenSubKey($Key)
        if (-not $entry) { return $null }
        try { return $entry.GetValue($Name) } finally { $entry.Dispose() }
    } finally { $base.Dispose() }
}
function RunSetup([string]$Arguments, [int]$Expected = 0) {
    $process = Start-Process -FilePath $Installer -ArgumentList $Arguments -PassThru -Wait
    Assert ($process.ExitCode -eq $Expected) "Setup exit $($process.ExitCode), expected $Expected"
}
function ShortcutAumid([string]$Path) {
    $folder = Split-Path -Parent $Path
    $leaf = Split-Path -Leaf $Path
    $shell = New-Object -ComObject Shell.Application
    return $shell.Namespace($folder).ParseName($leaf).ExtendedProperty('System.AppUserModel.ID')
}
function CheckShortcut([string]$Path, [string]$Expected) {
    Assert (Test-Path -LiteralPath $Path -PathType Leaf) "Missing shortcut: $Path"
    $shell = New-Object -ComObject WScript.Shell
    $target = $shell.CreateShortcut($Path).TargetPath
    Write-Output "Shortcut '$Path' targets '$target', expected '$Expected'"
    Assert (![string]::IsNullOrWhiteSpace($target)) "Empty shortcut target: $Path"
    $target = [Environment]::ExpandEnvironmentVariables($target)
    Assert (Test-Path -LiteralPath $target -PathType Leaf) "Missing shortcut target: $target"
    # TEMP can contain an 8.3 account name. Resolve both existing files through
    # Windows handles rather than comparing the spelling returned by the shell.
    $resolve = "const fs = require('node:fs'); for (const file of process.argv.slice(1)) console.log(fs.realpathSync.native(file));"
    $resolved = & node.exe -e $resolve $target $Expected
    Assert ($LASTEXITCODE -eq 0 -and $resolved.Count -eq 2 -and $resolved[0] -eq $resolved[1]) "Wrong shortcut target: '$target', expected '$Expected'"
    Assert ((ShortcutAumid $Path) -eq $AppId) "Shortcut lacks AppUserModelID: $Path"
}
function CheckScope([string]$Scope, [string]$Directory) {
    $other = if ($Scope -eq 'all') { 'current' } else { 'all' }
    Assert ((Registry $Scope 'Software\EchoMusicNext' 'InstallLocation') -eq $Directory) "Wrong install location for $Scope"
    Assert (-not (Registry $other 'Software\EchoMusicNext' 'InstallLocation')) "Registration leaked into $other"
    $key = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext'
    Assert ((Registry $Scope $key 'InstallLocation') -eq $Directory) 'Wrong uninstall registration'
    Assert ((Registry $Scope 'Software\Classes\echomusicnext\shell\open\command' '') -like "*${Directory}*") 'Wrong protocol registration'
    Assert ((Get-Content -LiteralPath (Join-Path $Directory 'install-scope.ini') -Raw) -match "Scope=$Scope") 'Wrong scope marker'
    Assert ((Get-Content -LiteralPath (Join-Path $Directory 'bin\EchoMusicNext.exe') -Raw) -eq "installer-payload-fixture`n") 'Payload differs'
    $menu = if ($Scope -eq 'all') { [Environment]::GetFolderPath('CommonPrograms') } else { [Environment]::GetFolderPath('Programs') }
    $shortcut = Join-Path $menu 'EchoMusicNext\EchoMusicNext.lnk'
    $expected = Join-Path $Directory 'bin\EchoMusicNext.exe'
    CheckShortcut $shortcut $expected
    $desktop = if ($Scope -eq 'all') { [Environment]::GetFolderPath('CommonDesktopDirectory') } else { [Environment]::GetFolderPath('Desktop') }
    $desktopShortcut = Join-Path $desktop 'EchoMusicNext.lnk'
    CheckShortcut $desktopShortcut $expected
}
function Uninstall([string]$Directory) {
    $exe = Join-Path $Directory 'Uninstall.exe'
    if (Test-Path -LiteralPath $exe) {
        Start-Process -FilePath $exe -ArgumentList '/S' -PassThru -Wait | Out-Null
        for ($i = 0; $i -lt 100 -and (Test-Path -LiteralPath $exe); $i++) { Start-Sleep -Milliseconds 100 }
        Assert (-not (Test-Path -LiteralPath $exe)) 'Uninstaller did not remove its installation'
    }
}
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
Assert ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) 'Use an isolated elevated CI runner'
foreach ($scope in @('current', 'all')) {
    Assert (-not (Registry $scope 'Software\EchoMusicNext' 'InstallLocation')) 'Refusing to modify an existing EchoMusicNext installation'
}
$current = Join-Path $TestDirectory 'Installed for current user'
$all = Join-Path $env:ProgramFiles ("EchoMusicNext installer test " + [Guid]::NewGuid().ToString('N'))
$blocked = Join-Path $TestDirectory 'Denied directory'
try {
    RunSetup "/S /allusers /currentuser /D=$current" 87
    foreach ($mode in @(@{ Scope = 'current'; Flag = 'currentuser'; Directory = $current },
                        @{ Scope = 'all'; Flag = 'allusers'; Directory = $all })) {
        RunSetup "/S /$($mode.Flag) /D=$($mode.Directory)"
        CheckScope $mode.Scope $mode.Directory
        # Production update-helper supplies /S and /D only; retain the stored scope.
        RunSetup "/S /D=$($mode.Directory)"
        CheckScope $mode.Scope $mode.Directory
        Uninstall $mode.Directory
        Assert (-not (Registry $mode.Scope 'Software\EchoMusicNext' 'InstallLocation')) 'Uninstall registration remains'
        Assert (-not (Registry $mode.Scope 'Software\Classes\echomusicnext\shell\open\command' '')) 'Protocol registration remains'
    }
    New-Item -ItemType Directory -Path $blocked | Out-Null
    & icacls.exe $blocked /deny '*S-1-1-0:(OI)(CI)(W)' | Out-Null
    Assert ($LASTEXITCODE -eq 0) 'Cannot create write-denied fixture'
    RunSetup "/S /currentuser /D=$blocked" 5
    Assert (-not (Test-Path -LiteralPath (Join-Path $blocked 'bin'))) 'Failed write created partial app files'
    Assert (-not (Registry 'current' 'Software\EchoMusicNext' 'InstallLocation')) 'Failed write created a registration'
    Write-Output 'PASS: per-user/all-user installation, scope-preserving silent upgrade, associations, shortcuts, uninstallation, conflicting flags and denied writes'
} finally {
    if (Test-Path -LiteralPath $blocked) { & icacls.exe $blocked /remove:d '*S-1-1-0' | Out-Null }
    Uninstall $current
    Uninstall $all
    if (Test-Path -LiteralPath $all) { Remove-Item -LiteralPath $all -Recurse -Force }
}
