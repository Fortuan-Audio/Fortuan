# Installs Fortuan on Windows, without the blue window:
#   irm https://github.com/Fortuan421/Fortuan/releases/latest/download/install.ps1 | iex
# Windows stops only files a browser marked as downloads. This one is checked by its checksum instead.
# fill_lines.py writes the @...@ values for each release.
& {
  $ErrorActionPreference = 'Stop'
  $ProgressPreference = 'SilentlyContinue'   # Windows PowerShell downloads many times faster without its bar
  [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
  $from = if ($env:FORTUAN_FROM) { $env:FORTUAN_FROM } else { 'https://github.com/@REPO@/releases/download/@TAG@' }
  $file = Join-Path ([IO.Path]::GetTempPath()) 'Fortuan-Windows-Setup.exe'
  try {
    Write-Host 'Downloading Fortuan'
    Invoke-WebRequest "$from/Fortuan-Windows-Setup.exe" -OutFile $file -UseBasicParsing
    if ((Get-FileHash $file -Algorithm SHA256).Hash -ne '@SUM_WIN@') { throw 'The download is damaged. Nothing was changed.' }
    Write-Host 'Installing'
    $p = Start-Process $file -ArgumentList '/SILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-' -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "The installer ended with $($p.ExitCode)." }
    $is = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{1D1F54B1-8C46-4AAA-A85C-72A0E8ABECE4}_is1'
    Write-Host "Fortuan $($is.DisplayVersion) is installed."   # a release may carry the Windows installer of an earlier version along
    Start-Process (Join-Path $is.InstallLocation 'Fortuan Native.exe')
  } finally { Remove-Item $file -ErrorAction SilentlyContinue }
}
