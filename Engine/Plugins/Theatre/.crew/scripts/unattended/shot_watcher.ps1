# Captures the screen whenever the agent driver drops a request file (shots\<name>.req -> shots\<name>.png). Runs until Theatre exits.
$sp = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\scripts\unattended'
$dir = Join-Path $sp 'shots'
New-Item -ItemType Directory -Force $dir | Out-Null
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
# Per-monitor DPI aware, or VirtualScreen reports scaled sizes and the capture is only the top-left part of the desktop.
Add-Type -Namespace Win32 -Name Dpi -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);'
[Win32.Dpi]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$started = $false
for ($i = 0; $i -lt 7200; $i++) {
    $running = Get-Process Theatre -ErrorAction SilentlyContinue
    if ($running) { $started = $true } elseif ($started) { break }
    foreach ($req in Get-ChildItem $dir -Filter '*.req' -ErrorAction SilentlyContinue) {
        $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
        $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($b.Left, $b.Top, 0, 0, $bmp.Size)
        $png = Join-Path $dir ($req.BaseName + '.png')
        $bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)
        $g.Dispose(); $bmp.Dispose()
        Remove-Item $req.FullName
        "captured $png"
    }
    Start-Sleep -Milliseconds 500
}
