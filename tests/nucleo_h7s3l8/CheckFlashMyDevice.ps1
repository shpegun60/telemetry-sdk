# Author: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
# OFFLINE controls of examples/nucleo_h7s3l8/my_device/FlashMyDevice.bat and of showcase/FlashShowcase.bat,
# which starts the same script for the other device: the programmer is
# MockHardware.cs over a file, the build is a stand-in. No board, ST-LINK, USB or COM port.
[CmdletBinding()]
param([Parameter(Mandatory = $true)][string]$ExternalOutput)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$output = [IO.Path]::GetFullPath($ExternalOutput)
if ($output -ieq $repo -or (Test-Path -LiteralPath $output) -or
    $output.StartsWith($repo.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'ExternalOutput must be a NEW directory outside the Telemetry checkout.'
}
$compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
# A space in the path, as in the folder of many an owner.
$tools = New-Item -ItemType Directory -Path (Join-Path $output 'stand in') -Force
$programmer = Join-Path $tools.FullName 'MockProgrammer.exe'
$said = & $compiler /nologo /target:exe "/out:$programmer" (Join-Path $PSScriptRoot 'MockHardware.cs') 2>&1
if ($LASTEXITCODE -ne 0) { throw "The stand-in does not compile: $said" }

# The real folder beside a stand-in of Build.ps1, which leaves what the real one leaves.
$example = Join-Path $output 'example with a space'
foreach ($folder in 'my_device', 'showcase') {
    Copy-Item -LiteralPath (Join-Path $repo "examples\nucleo_h7s3l8\$folder") -Destination (Join-Path $example $folder) -Recurse
}
[IO.File]::WriteAllText((Join-Path $example 'Build.ps1'), @'
param($OutputDirectory, $CobsRoot, $Stm32CubeRoot, $ArmGccBin, $CMake, $Ninja, [switch]$MyDevice, $MyDeviceDirectory, [int]$SlowSetterMs, [int]$Baud, [int]$DamageOneIn)
if (-not $MyDevice) { throw 'the wrong image was asked for' }
$build = (New-Item -ItemType Directory -Path (Join-Path $OutputDirectory 'build') -Force).FullName
"$SlowSetterMs $Baud $DamageOneIn $Stm32CubeRoot" | Set-Content (Join-Path $OutputDirectory 'asked.txt')
if ($MyDeviceDirectory) { (Resolve-Path (Join-Path $MyDeviceDirectory 'MyDevice.hpp')).Path | Set-Content (Join-Path $OutputDirectory 'device.txt') }
if ($env:TELEMETRY_MOCK_MODE -eq 'doesnotcompile') {
    "MyDevice.hpp:75:26: error: expected ')' before 'ts'" | Set-Content (Join-Path $OutputDirectory 'build.log')
    '{"passed":false}' | Set-Content (Join-Path $OutputDirectory 'summary.json')
    Write-Error 'build failed' -ErrorAction Continue
    exit 1
}
[IO.File]::WriteAllBytes((Join-Path $build 'telemetry-nucleo-h7s3.bin'), [byte[]](1..200))
@{ passed = $true; size = "   text    data     bss     dec     hex filename`r`n  30000     100   20000   50100    c3b4 a.elf" } |
    ConvertTo-Json | Set-Content (Join-Path $OutputDirectory 'summary.json')
'@)

$serial = '00000000000000000000009F'
$before = New-Object byte[] 65536
for ($at = 0; $at -lt $before.Length; ++$at) { $before[$at] = $at % 251 }
$other = New-Object byte[] 65536
$cases = @()

# Runs the .bat as a double-click would, with these keys typed, and gives back what happened.
function Invoke-Flash([string]$Name, [string]$Mode, [string]$Keys, [string[]]$Arguments, [string]$UserFolder, [string]$Bat = 'my_device\FlashMyDevice.bat') {
    $folder = (New-Item -ItemType Directory -Path (Join-Path $output $Name)).FullName
    $flash = Join-Path $folder 'flash.bin'
    $calls = Join-Path $folder 'calls.txt'
    [IO.File]::WriteAllBytes($flash, $before)
    [IO.File]::WriteAllText($calls, '')
    # A file, not a pipe: .NET starts a pipe with a byte order mark under code page 65001.
    [IO.File]::WriteAllText((Join-Path $folder 'keys.txt'), $Keys)
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = $env:ComSpec
    $quoted = ($Arguments + @('-Programmer', $programmer, '-WorkDirectory', (Join-Path $folder 'work')) |
        ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
    $start.Arguments = '/d /s /c ""' + (Join-Path $example $Bat) + '" ' + $quoted + ' < keys.txt"'
    $start.WorkingDirectory = $folder
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $start.EnvironmentVariables['TELEMETRY_MOCK_MODE'] = $Mode
    $start.EnvironmentVariables['TELEMETRY_MOCK_FLASH'] = $flash
    $start.EnvironmentVariables['TELEMETRY_MOCK_CALLS'] = $calls
    $start.EnvironmentVariables['TELEMETRY_MOCK_SERIAL'] = $serial
    if ($UserFolder) { $start.EnvironmentVariables['USERPROFILE'] = $UserFolder }
    $process = [Diagnostics.Process]::Start($start)
    $errors = $process.StandardError.ReadToEndAsync()
    $text = $process.StandardOutput.ReadToEndAsync()
    if (-not $process.WaitForExit(120000)) { $process.Kill(); throw "$Name did not end" }
    $all = $text.Result + $errors.Result
    [IO.File]::WriteAllText((Join-Path $folder 'said.txt'), $all)
    return [pscustomobject]@{ Name = $Name; Code = $process.ExitCode; Text = $all
        Calls = @([IO.File]::ReadAllLines($calls)); Flash = [IO.File]::ReadAllBytes($flash)
        Asked = "$(Get-Content -LiteralPath (Join-Path $folder 'work\build\asked.txt') -ErrorAction SilentlyContinue)"
        Device = "$(Get-Content -LiteralPath (Join-Path $folder 'work\build\device.txt') -ErrorAction SilentlyContinue)"
        Saved = @(Get-ChildItem -Path (Join-Path $folder 'work\saved-flash') -File -ErrorAction SilentlyContinue) }
}

function Test-Same([byte[]]$Left, [byte[]]$Right) {
    return [Convert]::ToBase64String($Left) -ceq [Convert]::ToBase64String($Right)
}

function Assert-Case($Run, [string]$What, [bool]$Holds) {
    if (-not $Holds) { throw "$($Run.Name): $What. It said:`n$($Run.Text)`nCalls:`n$($Run.Calls -join "`n")" }
}

# A refusal: an error code, its reason in words, and the flash as it was.
function Assert-Refused($Run, [string]$Reason) {
    Assert-Case $Run 'must end with 1' ($Run.Code -eq 1)
    Assert-Case $Run "must say '$Reason'" ($Run.Text -like "*$Reason*")
    Assert-Case $Run 'must not write' (-not ($Run.Calls -match ' -w '))
    Assert-Case $Run 'must leave the flash alone' (Test-Same $Run.Flash $before)
    $script:cases += $Run.Name
}

function Assert-Written($Run, [byte[]]$Image) {
    Assert-Case $Run 'must end with 0' ($Run.Code -eq 0)
    Assert-Case $Run 'must say that it is written and verified' ($Run.Text -like '*Written and verified.*')
    $written = New-Object byte[] $Image.Length
    [Array]::Copy($Run.Flash, $written, $Image.Length)
    Assert-Case $Run 'must hold the image' (Test-Same $written $Image)
    Assert-Case $Run 'must name the board in every call but the listing' (
        @($Run.Calls | Where-Object { $_ -notlike '* -l stlink-only' -and $_ -notlike "* sn=$serial *" }).Count -eq 0)
    Assert-Case $Run 'must verify and start the board' ($Run.Calls[-1] -like '* -w * 0x08000000 -v -rst')
    $script:cases += $Run.Name
}

$summary = [ordered]@{ passed = $false; hardware = $false; cases = $null }
try {
    $built = [byte[]](1..200)
    $build = @('-CobsRoot', $output, '-Stm32CubeRoot', $output)
    $image = Join-Path $output 'an earlier flash.bin'
    [IO.File]::WriteAllBytes($image, $other)

    $run = Invoke-Flash 'save-then-write' 'pass' "S`r`n" $build
    Assert-Written $run $built
    Assert-Case $run 'must save the flash first, byte for byte' (
        $run.Saved.Count -eq 1 -and (Test-Same ([IO.File]::ReadAllBytes($run.Saved[0].FullName)) $before))
    Assert-Case $run 'must say what is left' ($run.Text -match '35.436 left' -and $run.Text -match '446.844 left')
    Assert-Case $run 'must name the board and the port to choose' (
        $run.Text -like "*NUCLEO-H7S3L8, ST-LINK $serial*" -and $run.Text -like '*STLink Virtual COM Port, 115200*')

    Assert-Case $run 'must build the simple example' ($run.Device -eq '' -and $run.Text -like '*Building MyDevice.hpp.*')

    $run = Invoke-Flash 'the-showcase' 'pass' "S`r`n" $build '' 'showcase\FlashShowcase.bat'
    Assert-Written $run $built
    Assert-Case $run 'must build the showcase' ($run.Device -like '*\showcase\MyDevice.hpp' -and $run.Text -like '*Building showcase\MyDevice.hpp.*')
    $run = Invoke-Flash 'put-back-by-the-showcase' 'pass' "W`r`n" @($image) '' 'showcase\FlashShowcase.bat'
    Assert-Written $run $other

    $run = Invoke-Flash 'bad-line' 'pass' "w`r`n" ($build + @('-Baud', '9600', '-DamageOneIn', '100000'))
    Assert-Written $run $built
    Assert-Case $run 'must pass the rate and the damage on to the build' ($run.Asked -like '0 9600 100000 *')

    $run = Invoke-Flash 'write-only' 'pass' "w`r`n" ($build + @('-SlowSetterMs', '1000'))
    Assert-Written $run $built
    Assert-Case $run 'must not save' ($run.Saved.Count -eq 0 -and -not ($run.Calls -match ' -u '))
    Assert-Case $run 'must pass the wait on to the build' ($run.Asked -like '1000 115200 0 *')

    $run = Invoke-Flash 'beside-another-board' 'neighbour' "W`r`n" $build
    Assert-Written $run $built

    $run = Invoke-Flash 'put-back' 'pass' "W`r`n" @($image)
    Assert-Written $run $other

    foreach ($keys in @("`r`n", "Y`r`n", '')) {
        Assert-Refused (Invoke-Flash ('answer-' + $cases.Count) 'pass' $keys $build) 'Nothing was written'
    }
    Assert-Refused (Invoke-Flash 'other-board' 'otherboard' "W`r`n" $build) 'NUCLEO-H753ZI, which this never writes to'
    Assert-Refused (Invoke-Flash 'no-board' 'noboard' "W`r`n" $build) 'No ST-LINK answers'
    Assert-Refused (Invoke-Flash 'two-boards' 'twoboards' "W`r`n" $build) 'Leave one plugged in'
    Assert-Refused (Invoke-Flash 'other-chip' 'wrongdevice' "W`r`n" $build) 'this is not a NUCLEO-H7S3L8'
    Assert-Refused (Invoke-Flash 'other-board-when-asked' 'otherboardlate' "W`r`n" $build) 'this is not a NUCLEO-H7S3L8'
    Assert-Refused (Invoke-Flash 'saving-fails' 'readfail' "S`r`n" $build) 'Saving the flash failed'
    Assert-Refused (Invoke-Flash 'saved-short' 'shortread' "S`r`n" $build) 'not saved whole'

    $run = Invoke-Flash 'does-not-compile' 'doesnotcompile' "W`r`n" $build
    Assert-Refused $run "error: expected ')' before 'ts'"
    Assert-Case $run 'must not look for a board' ($run.Calls.Count -eq 0)
    $run = Invoke-Flash 'build-only' 'pass' '' ($build + '-BuildOnly')
    Assert-Case $run 'must build and touch nothing' ($run.Code -eq 0 -and $run.Calls.Count -eq 0)
    $cases += $run.Name

    # CubeMX leaves the package and its zip side by side.
    $user = Join-Path $output 'user folder'
    Assert-Refused (Invoke-Flash 'no-package' 'pass' "W`r`n" @('-CobsRoot', $output) $user) 'package was not found'
    $repository = Join-Path $user 'STM32Cube\Repository'
    New-Item -ItemType Directory -Path (Join-Path $repository 'STM32Cube_FW_H7RS_V1.3.0\Drivers\CMSIS') -Force | Out-Null
    [IO.File]::WriteAllText((Join-Path $repository 'stm32cube_fw_h7rs_v130.zip'), '')
    $run = Invoke-Flash 'package-beside-its-zip' 'pass' "W`r`n" @('-CobsRoot', $output) $user
    Assert-Written $run $built
    Assert-Case $run 'must take the package' ($run.Asked -like '*STM32Cube_FW_H7RS_V1.3.0')

    [IO.File]::WriteAllBytes((Join-Path $output 'small.bin'), $built)
    Assert-Refused (Invoke-Flash 'not-a-saved-flash' 'pass' "W`r`n" @((Join-Path $output 'small.bin'))) 'not a flash saved by this script'
    Assert-Refused (Invoke-Flash 'no-such-file' 'pass' "W`r`n" @((Join-Path $output 'none.bin'))) 'There is no file'

    foreach ($mode in 'flashfail', 'unverified') {
        $run = Invoke-Flash $mode $mode "W`r`n" $build
        Assert-Case $run 'must not call that a success' (
            $run.Code -eq 1 -and $run.Text -like '*Writing failed*' -and $run.Text -notlike '*Written and verified*')
        $cases += $run.Name
    }
    $summary.passed = $true
    Write-Host "FlashMyDevice controls=$($cases.Count) passed"
} finally {
    $summary.cases = $cases
    $summary | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $output 'summary.json') -Encoding utf8
}
