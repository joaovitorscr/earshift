[CmdletBinding()]
param([switch]$Install)

$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $out = New-Item -ItemType Directory -Force -Path .\dist
    clang++ -std=c++20 -Wall -Wextra -fuse-ld=lld .\tests\playback.cpp -o .\dist\playback-tests.exe
    if ($LASTEXITCODE) { throw 'Playback test build failed' }
    & .\dist\playback-tests.exe
    if ($LASTEXITCODE) { throw 'Playback tests failed' }
    clang++ -std=c++20 -Wall -Wextra -fuse-ld=lld .\tests\battery.cpp -o .\dist\battery-tests.exe
    if ($LASTEXITCODE) { throw 'Battery test build failed' }
    & .\dist\battery-tests.exe
    if ($LASTEXITCODE) { throw 'Battery tests failed' }
    clang++ -std=c++20 -Wall -Wextra -fuse-ld=lld .\tests\startup.cpp -lole32 -lshell32 -luuid -o .\dist\startup-tests.exe
    if ($LASTEXITCODE) { throw 'Startup test build failed' }
    & .\dist\startup-tests.exe
    if ($LASTEXITCODE) { throw 'Startup tests failed' }
    blood test
    if ($LASTEXITCODE) { throw 'Tests failed' }
    blood check
    if ($LASTEXITCODE) { throw 'Blood check failed' }
    blood lint
    if ($LASTEXITCODE) { throw 'Blood lint failed' }
    blood build --release -o .\dist\earshift-cli.exe
    if ($LASTEXITCODE) { throw 'Blood build failed' }

    # Keep console I/O for scripts and use the Windows subsystem for the tray.
    llvm-objcopy --subsystem=windows .\dist\earshift-cli.exe .\dist\Earshift.exe
    if ($LASTEXITCODE) { throw 'Could not create the tray executable' }
    Write-Host "Built $out\Earshift.exe and $out\earshift-cli.exe"
    Compress-Archive -Path .\dist\Earshift.exe, .\dist\earshift-cli.exe, .\assets\earshift.ico, .\assets\Readme.txt -DestinationPath .\dist\Earshift-win-x64.zip -Force

    if ($Install) {
        $dest = Join-Path $env:LOCALAPPDATA 'Programs\Earshift'
        $exe = Join-Path $dest 'Earshift.exe'
        if (Get-Process -Name Earshift -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) {
            throw 'Quit Earshift from the tray before installing an update.'
        }
        New-Item -ItemType Directory -Force -Path $dest | Out-Null
        Copy-Item -Path .\dist\Earshift.exe, .\dist\earshift-cli.exe, .\assets\earshift.ico -Destination $dest
        $shell = New-Object -ComObject WScript.Shell
        $link = $shell.CreateShortcut((Join-Path ([Environment]::GetFolderPath('Programs')) 'Earshift.lnk'))
        $link.TargetPath = $exe
        $link.WorkingDirectory = $dest
        $link.IconLocation = (Join-Path $dest 'earshift.ico') + ',0'
        $link.Description = 'Connect and switch Bluetooth headphones'
        $link.Save()
        Write-Host "Installed $exe and added Earshift to Start."
    }
} finally {
    Pop-Location
}
