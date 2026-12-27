# Builds A380XDisplayHost.exe with the C# compiler and the metadata that are part of Windows 10/11.
param([string]$Output = "$PSScriptRoot\A380XDisplayHost.exe")
$fw = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319"; $md = "$env:WINDIR\System32\WinMetadata"
& "$fw\csc.exe" /nologo /target:winexe /platform:x64 /optimize+ /unsafe+ /warn:3 "/out:$Output" `
  "/r:$md\Windows.Foundation.winmd" "/r:$md\Windows.Graphics.winmd" "/r:$fw\System.Runtime.dll" `
  "/r:$fw\System.Runtime.WindowsRuntime.dll" "/r:$fw\System.Runtime.InteropServices.WindowsRuntime.dll" `
  "/resource:$PSScriptRoot\version.txt" /r:System.Web.Extensions.dll /r:System.Drawing.dll "$PSScriptRoot\A380XDisplayHost.cs"
if ($LASTEXITCODE) { throw "Build failed" }
