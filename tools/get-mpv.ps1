# Downloads the libmpv development archive for Windows and makes an MSVC import library for it.
# Needs dumpbin and lib on PATH; tools\build-win.bat calls it when libmpv is missing.
param([Parameter(Mandatory)][string]$Target)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

# To update: both values come from https://github.com/shinchiro/mpv-winbuild-cmake/releases
# (old releases are removed there after a while).
$url = 'https://github.com/shinchiro/mpv-winbuild-cmake/releases/download/20261210/mpv-dev-x86_64-20261210-git-afd386480c.7z'
$sha256 = '9f7cb0c52e4e1297aa5ab2e33fe59273b81646a8d93b9361042d8d4c875d3af5'

New-Item -ItemType Directory -Force $Target | Out-Null
$Target = (Resolve-Path $Target).Path
$archive = Join-Path $Target 'mpv-dev.7z'
Invoke-WebRequest $url -OutFile $archive -UseBasicParsing
$actual = (Get-FileHash $archive -Algorithm SHA256).Hash
if ($actual -ne $sha256) { Remove-Item $archive; throw "Checksum mismatch: $actual" }
& "$env:SystemRoot\System32\tar.exe" -xf $archive -C $Target
if ($LASTEXITCODE) { throw 'Could not unpack the archive' }
Remove-Item $archive

$names = & dumpbin /nologo /exports (Join-Path $Target 'libmpv-2.dll') |
    Select-String '\s(mpv_\w+)$' | ForEach-Object { $_.Matches[0].Groups[1].Value }
if (-not $names) { throw 'No mpv functions found in the library' }
$def = Join-Path $Target 'mpv.def'
@('LIBRARY libmpv-2', 'EXPORTS') + $names | Set-Content $def -Encoding ascii
& lib /nologo "/def:$def" /machine:x64 "/out:$(Join-Path $Target 'mpv.lib')"
if ($LASTEXITCODE) { throw 'Could not create mpv.lib' }
