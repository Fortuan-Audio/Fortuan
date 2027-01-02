# GitLab's Windows machine is Server Core: it has no avrt.dll, so our programs cannot start there (exit 0xC0000135),
# and no d3d10warp.dll, so Direct3D has nothing to draw with (found 2 Jan 2027, pipeline 3273486128). This puts both in
# place on the build machine, for the checks only: nothing here goes into the package. Every real Windows has them.
# Needs clang-cl and lld-link in PATH. A file that is there already stays.
$ErrorActionPreference = 'Stop'
$sys = "$env:windir\System32"

if (!(Test-Path "$sys\avrt.dll")) {
  # says "no" to every wish for a faster sound thread, which the app takes as an ordinary answer
  $c = "$env:TEMP\avrt.c"
  @'
__declspec(dllexport) void* __stdcall AvSetMmThreadCharacteristicsW(const void* a, unsigned long* b) { return 0; }
__declspec(dllexport) int __stdcall AvSetMmThreadPriority(void* a, int b) { return 0; }
__declspec(dllexport) int __stdcall AvRevertMmThreadCharacteristics(void* a) { return 0; }
'@ | Set-Content $c -Encoding ascii
  clang-cl /nologo /c /O2 /GS- "/Fo$env:TEMP\avrt.obj" $c
  if ($LASTEXITCODE) { Write-Host 'avrt.dll: compile failed'; exit 1 }
  lld-link /dll /noentry /nodefaultlib "/out:$sys\avrt.dll" "$env:TEMP\avrt.obj"
  if ($LASTEXITCODE) { Write-Host 'avrt.dll: link failed'; exit 1 }
  Write-Host 'avrt.dll: stand-in made'
}

if (!(Test-Path "$sys\d3d10warp.dll")) {
  # Microsoft's own package of its software graphics. Not 1.0.23: that one refuses to load where Windows has none of its own
  $v = '1.0.22'; $sum = 'afc058f4d1066edc4231a38f3ab3592b1930f7287d4ac700e6a056e0874bb0be'
  $zip = "$env:TEMP\warp.zip"
  Invoke-WebRequest -UseBasicParsing "https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.warp/$v/microsoft.direct3d.warp.$v.nupkg" -OutFile $zip
  if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sum) { Write-Host 'd3d10warp.dll: the download is not the expected file'; exit 1 }
  Expand-Archive $zip "$env:TEMP\warp" -Force
  Copy-Item "$env:TEMP\warp\build\native\bin\x64\d3d10warp.dll" $sys
  Write-Host "d3d10warp.dll: $v in place"
}
exit 0
