# Builds MyDevice.hpp and writes it to a NUCLEO-H7S3L8. README.md explains it. MIT.
# FlashMyDevice.bat starts it, and ..\showcase\FlashShowcase.bat for the showcase. Nothing is written to a board before the one question below,
# and never to another kind of board.
[CmdletBinding()]
param(
    # A file this script saved earlier: written back as it is, nothing is built.
    [Parameter(Position=0)][string]$SavedFlash,
    # Whose MyDevice.hpp: this folder's, or the one of ..\showcase.
    [ValidateSet('my_device', 'showcase')][string]$Device = 'my_device',
    [switch]$BuildOnly,
    [ValidateRange(0,60000)][int]$SlowSetterMs = 0,
    [ValidateRange(2400,4000000)][int]$Baud = 115200, # below it the UART has no divider
    # A bad line, for a client to be tried on: one byte in so many is damaged. 0: none.
    [ValidateRange(0,100000000)][int]$DamageOneIn = 0,
    [string]$WorkDirectory = (Join-Path $env:LOCALAPPDATA 'telemetry-nucleo'),
    # Found by themselves; name one only when it is not.
    [string]$Programmer,
    [string]$Stm32CubeRoot,
    [string]$CobsRoot,
    [string]$ArmGccBin
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$board = 'NUCLEO-H7S3L8'
$flashStart = '0x08000000'
$flashBytes = 65536
$ramBytes = 456 * 1024
$cobsUrl = 'https://github.com/shpegun60/cobs'
$cobsRevision = 'da93b2fc21c9bf098e3784c15c39df84f882ee67'
$WorkDirectory = [IO.Path]::GetFullPath($WorkDirectory)

function Find-Newest([string[]]$Patterns) {
    foreach ($pattern in $Patterns) {
        $found = @(Get-Item -Path $pattern -ErrorAction SilentlyContinue | Sort-Object FullName -Descending)
        if ($found.Count) { return $found[0].FullName }
    }
    return $null
}

# Runs a program, keeps what it said in a file and gives it back with the exit code.
function Invoke-Tool([string]$Name, [string]$Tool, [string[]]$Arguments) {
    $log = Join-Path $WorkDirectory ($Name + '.log')
    $ErrorActionPreference = 'Continue'
    $text = (& $Tool @Arguments 2>&1 | ForEach-Object { "$_" }) -join "`n"
    $code = $LASTEXITCODE
    [IO.File]::WriteAllText($log, $text)
    return [pscustomobject]@{ Text = $text; Code = $code; Log = $log }
}

function Get-Cobs {
    $root = Join-Path $WorkDirectory ('cobs-' + $cobsRevision.Substring(0, 8))
    $git = Get-Command git -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $git) { throw 'Git was not found. Install Git for Windows (https://git-scm.com) and start this again.' }
    if (-not (Test-Path -LiteralPath $root)) {
        Write-Host "Getting the serial-frame library COBS, once, into $root"
        $new = $root + '.new'
        if (Test-Path -LiteralPath $new) { Remove-Item -LiteralPath $new -Recurse -Force }
        foreach ($step in @(@('clone', '--quiet', $cobsUrl, $new),
                @('-C', $new, 'checkout', '--quiet', $cobsRevision),
                @('-C', $new, 'submodule', 'update', '--init', 'libs/spsc'))) {
            $result = Invoke-Tool 'git' $git.Source $step
            if ($result.Code -ne 0) { throw "Git could not get COBS. Is the network there? It said:`n$($result.Text)" }
        }
        Move-Item -LiteralPath $new -Destination $root
    }
    $head = Invoke-Tool 'git' $git.Source @('-C', $root, 'rev-parse', 'HEAD')
    if ($head.Code -ne 0 -or $head.Text.Trim() -ne $cobsRevision) {
        throw "$root is not COBS $cobsRevision. Delete that folder and start this again."
    }
    return $root
}

# Gives the image to write. Everything of the last build is replaced.
function Build-Image {
    if (-not $Stm32CubeRoot) {
        # The folder CubeMX unpacks to; the package's own zip often lies beside it.
        $packages = Join-Path $env:USERPROFILE 'STM32Cube\Repository\STM32Cube_FW_H7RS_V'
        $drivers = Find-Newest @(($packages + '1.3.0\Drivers'), ($packages + '*\Drivers'))
        if ($drivers) { $script:Stm32CubeRoot = Split-Path -Parent $drivers } else {
            throw 'The STM32CubeH7RS package was not found. Install it with STM32CubeMX: Help, Manage embedded software packages, STM32H7RS.'
        }
    }
    if (-not $CobsRoot) { $script:CobsRoot = Get-Cobs }
    $output = Join-Path $WorkDirectory 'build'
    if (Test-Path -LiteralPath $output) { Remove-Item -LiteralPath $output -Recurse -Force }
    $options = @{ OutputDirectory = $output; CobsRoot = $CobsRoot; Stm32CubeRoot = $Stm32CubeRoot
        MyDevice = $true; SlowSetterMs = $SlowSetterMs; Baud = $Baud; DamageOneIn = $DamageOneIn }
    if ($Device -ne 'my_device') { $options.MyDeviceDirectory = Join-Path $PSScriptRoot "..\$Device" }
    if ($ArmGccBin) { $options.ArmGccBin = $ArmGccBin }
    # STM32CubeIDE brings its own CMake and Ninja; Build.ps1 looks elsewhere without them.
    $tools = 'C:\ST\STM32CubeIDE_*\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.'
    $cmake = Find-Newest ($tools + 'cmake.win32_*\tools\bin\cmake.exe')
    $ninja = Find-Newest ($tools + 'ninja.win32_*\tools\bin\ninja.exe')
    if ($cmake) { $options.CMake = $cmake }
    if ($ninja) { $options.Ninja = $ninja }
    $source = if ($Device -eq 'my_device') { 'MyDevice.hpp' } else { "$Device\MyDevice.hpp" }
    Write-Host "Building $source. It takes about a minute."
    $said = & (Join-Path $PSScriptRoot '..\Build.ps1') @options *>&1 | Out-String
    $receiptFile = Join-Path $output 'summary.json'
    $receipt = if (Test-Path -LiteralPath $receiptFile) { Get-Content -LiteralPath $receiptFile -Raw | ConvertFrom-Json }
    if (-not $receipt -or -not $receipt.passed) {
        $log = Join-Path $output 'build.log'
        $errors = @()
        if (Test-Path -LiteralPath $log) {
            $errors = @(Get-Content -LiteralPath $log | Where-Object { $_ -match 'error:|overflowed by|undefined reference' })
        }
        if (-not $errors.Count) { throw "The build did not start:`n$said" }
        Write-Host ''
        $errors | Select-Object -First 5 | ForEach-Object { Write-Host $_ -ForegroundColor Yellow }
        throw "It does not compile. README.md says what the usual errors mean; the compiler's whole text is in $log"
    }
    if ($receipt.size -notmatch '(?m)^\s*(\d+)\s+(\d+)\s+(\d+)\s+\d+\s+[0-9a-f]+\s') { throw 'The size of the build is not known.' }
    $flash = [int]$Matches[1] + [int]$Matches[2]
    $ram = [int]$Matches[2] + [int]$Matches[3]
    Write-Host ('Flash: {0:N0} of {1:N0} bytes, {2:N0} left for you.' -f $flash, $flashBytes, ($flashBytes - $flash))
    Write-Host ('RAM:   {0:N0} of {1:N0} bytes, {2:N0} left for you.' -f $ram, $ramBytes, ($ramBytes - $ram))
    return (Join-Path $output 'build\telemetry-nucleo-h7s3.bin')
}

# The serial number of the one ST-LINK that says it sits on this kind of board.
function Find-Board {
    $listed = Invoke-Tool 'boards' $Programmer @('-l', 'stlink-only')
    $seen = @()
    foreach ($probe in @($listed.Text -split '(?m)^ST-Link Probe \d+' | Select-Object -Skip 1)) {
        if ($probe -notmatch 'ST-LINK SN\s*:\s*(\S+)') { continue }
        $serial = $Matches[1]
        $name = if ($probe -match 'Board Name\s*:\s*(\S+)') { $Matches[1] } else { 'a board with no name' }
        $seen += [pscustomobject]@{ Serial = $serial; Name = $name }
    }
    $ours = @($seen | Where-Object { $_.Name -eq $board })
    if ($ours.Count -eq 1) { return $ours[0].Serial }
    if ($ours.Count) { throw "There are $($ours.Count) boards of the kind $board. Leave one plugged in." }
    $others = if ($seen.Count) { 'Here is ' + (($seen | ForEach-Object { $_.Name }) -join ', ') + ', which this never writes to.' }
        else { 'No ST-LINK answers. Is the cable in the ST-LINK connector of the board?' }
    throw "No $board found. $others"
}

# Every answer of the programmer has to come from the same board, whatever was asked.
function Assert-Board($Result, [string]$Serial, [string]$Doing) {
    if ($Result.Code -ne 0) { throw "$Doing failed. The programmer's text is in $($Result.Log)" }
    if ($Result.Text -notmatch ('ST-LINK SN\s*:\s*' + [regex]::Escape($Serial) + '\b') -or
        $Result.Text -notmatch ('Board\s*:\s*' + [regex]::Escape($board) + '\s') -or
        $Result.Text -notmatch 'Device ID\s*:\s*0x0?485\b' -or
        $Result.Text -notmatch 'Flash size\s*:\s*64\s*KBytes\b') {
        throw "$Doing stopped: this is not a $board with its STM32H7S3L8. See $($Result.Log)"
    }
}

# Reads the list of devices only; no port is opened.
function Find-SerialPort([string]$Serial) {
    try {
        foreach ($port in @(Get-PnpDevice -Class Ports -PresentOnly -ErrorAction Stop)) {
            if ($port.FriendlyName -notmatch '\((COM\d+)\)$') { continue }
            $name = $Matches[1]
            $id = $port.InstanceId
            for ($depth = 0; $depth -lt 4 -and $id; ++$depth) {
                if ($id -like ('USB\VID_0483*\' + $Serial)) { return $name }
                $id = [string](Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_Parent -ErrorAction Stop).Data
            }
        }
    } catch { }
    return $null
}

try {
    New-Item -ItemType Directory -Path $WorkDirectory -Force | Out-Null
    if ($SavedFlash) {
        if (-not (Test-Path -LiteralPath $SavedFlash -PathType Leaf)) { throw "There is no file $SavedFlash" }
        $image = (Resolve-Path -LiteralPath $SavedFlash).Path
        if ((Get-Item -LiteralPath $image).Length -ne $flashBytes) {
            throw "$image is not a flash saved by this script: that is always $flashBytes bytes."
        }
    } else {
        $image = Build-Image
    }
    if ($BuildOnly) { Write-Host "Built: $image"; exit 0 }

    if (-not $Programmer) {
        $Programmer = Find-Newest @('C:\ST\STM32Cube\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe',
            (Join-Path $env:ProgramFiles 'STMicroelectronics\STM32Cube\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe'),
            'C:\ST\STM32CubeIDE_*\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.win32_*\tools\bin\STM32_Programmer_CLI.exe')
        if (-not $Programmer) { throw 'STM32CubeProgrammer was not found. It comes with STM32CubeIDE; or name it with -Programmer.' }
    }
    $serial = Find-Board
    Assert-Board (Invoke-Tool 'identity' $Programmer @('-c', 'port=SWD', "sn=$serial", 'mode=HOTPLUG', 'freq=4000')) `
        $serial 'Asking the board who it is'
    $connection = @('-c', 'port=SWD', "sn=$serial", 'mode=UR', 'reset=HWrst', 'freq=4000')

    $folder = Join-Path $WorkDirectory 'saved-flash'
    $saved = Join-Path $folder ('flash-' + (Get-Date -Format 'yyyy-MM-dd-HHmmss') + '.bin')
    Write-Host ''
    Write-Host "Board:  $board, ST-LINK $serial"
    Write-Host "Image:  $image"
    Write-Host 'Writing it replaces what is in the flash of this board now.'
    Write-Host ''
    Write-Host '  S      save what is there now to a file, then write'
    Write-Host '  W      write without saving'
    Write-Host '  Enter  stop; the board stays as it is'
    $answer = "$(Read-Host 'Your choice')".Trim()
    if ($answer -notin 'S', 'W') { throw 'Stopped. Nothing was written.' }
    if ($answer -eq 'S') {
        New-Item -ItemType Directory -Path $folder -Force | Out-Null
        $read = Invoke-Tool 'save' $Programmer ($connection + @('-u', $flashStart, '0x10000', $saved, '-rst'))
        Assert-Board $read $serial 'Saving the flash'
        if (-not (Test-Path -LiteralPath $saved) -or (Get-Item -LiteralPath $saved).Length -ne $flashBytes) {
            throw "The flash was not saved whole, so nothing was written. See $($read.Log)"
        }
        Write-Host "Saved:  $saved"
        Write-Host 'To put it back, drop that file on FlashMyDevice.bat.'
    }
    Write-Host 'Writing and verifying ...'
    $written = Invoke-Tool 'write' $Programmer ($connection + @('-w', $image, $flashStart, '-v', '-rst'))
    if ($written.Code -ne 0 -or $written.Text -notmatch 'Download verified successfully') {
        throw "Writing failed, so the board may hold a part of the image. Start this again. The programmer's text is in $($written.Log)"
    }
    Assert-Board $written $serial 'Writing'
    Write-Host 'Written and verified. The board has started again.' -ForegroundColor Green
    if (-not $SavedFlash) {
        $port = Find-SerialPort $serial
        $port = if ($port) { $port } else { 'the port named STLink Virtual COM Port' }
        Write-Host "In the client: Serial, $port, $Baud."
    }
    exit 0
} catch {
    Write-Host ''
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
}
