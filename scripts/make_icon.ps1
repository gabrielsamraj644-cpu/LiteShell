$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

$outDir = Join-Path $PSScriptRoot "..\assets"
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Path $outDir | Out-Null }
$outPath = Join-Path $outDir "liteshell.ico"

function New-RoundedRectPath([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2.0
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

function Render-IconPng([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $s = [float]$size
    $pad = $s * 0.06
    $bw = $s - ($pad * 2.0)
    $rad = $s * 0.22

    # Dark obsidian squircle base
    $basePath = New-RoundedRectPath $pad $pad $bw $bw $rad
    $topPt = New-Object System.Drawing.PointF($pad, $pad)
    $botPt = New-Object System.Drawing.PointF($pad, ($s - $pad))
    $cTop  = [System.Drawing.Color]::FromArgb(255, 26, 31, 42)
    $cBot  = [System.Drawing.Color]::FromArgb(255, 14, 17, 24)
    $bgGrad = New-Object System.Drawing.Drawing2D.LinearGradientBrush($topPt, $botPt, $cTop, $cBot)
    $g.FillPath($bgGrad, $basePath)
    $penWidth = [float][Math]::Max(1.0, $s * 0.03)
    $borderPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(165, 92, 168, 224), $penWidth)
    $g.DrawPath($borderPen, $basePath)

    # Top glowing Dynamic Notch pill
    $nw = $s * 0.44
    $nh = [float][Math]::Max(2.0, $s * 0.11)
    $nx = ($s - $nw) * 0.5
    $ny = $s * 0.17
    $notchPath = New-RoundedRectPath $nx $ny $nw $nh ($nh * 0.48)
    $notchBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(245, 82, 190, 255))
    $g.FillPath($notchBrush, $notchPath)

    # Layered translucent desktop glass cards
    $c1Path = New-RoundedRectPath ($s * 0.20) ($s * 0.38) ($s * 0.42) ($s * 0.28) ($s * 0.08)
    $c1Brush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(95, 82, 190, 255))
    $g.FillPath($c1Brush, $c1Path)

    $c2Path = New-RoundedRectPath ($s * 0.36) ($s * 0.48) ($s * 0.44) ($s * 0.26) ($s * 0.08)
    $c2Brush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(165, 130, 212, 255))
    $g.FillPath($c2Brush, $c2Path)

    # Subtle clear taskbar bar at bottom
    $tbH = [float][Math]::Max(1.5, $s * 0.065)
    $tbPath = New-RoundedRectPath ($s * 0.22) ($s * 0.80) ($s * 0.56) $tbH ($s * 0.03)
    $tbBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(180, 220, 238, 255))
    $g.FillPath($tbBrush, $tbPath)

    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $bytes = $ms.ToArray()

    $ms.Dispose(); $tbBrush.Dispose(); $tbPath.Dispose()
    $c2Brush.Dispose(); $c2Path.Dispose(); $c1Brush.Dispose(); $c1Path.Dispose()
    $notchBrush.Dispose(); $notchPath.Dispose(); $borderPen.Dispose()
    $bgGrad.Dispose(); $basePath.Dispose(); $g.Dispose(); $bmp.Dispose()
    return ,$bytes
}

$sizes = @(16, 32, 48, 256)
$pngs = @()
foreach ($sz in $sizes) { $pngs += ,(Render-IconPng $sz) }

$fs = [System.IO.File]::Create($outPath)
$bw = New-Object System.IO.BinaryWriter($fs)
# ICONDIR
$bw.Write([UInt16]0)
$bw.Write([UInt16]1)
$bw.Write([UInt16]$sizes.Count)

$offset = [UInt32](6 + 16 * $sizes.Count)
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $dim = if ($sizes[$i] -ge 256) { [byte]0 } else { [byte]$sizes[$i] }
    $len = [UInt32]$pngs[$i].Length
    $bw.Write($dim)
    $bw.Write($dim)
    $bw.Write([byte]0)
    $bw.Write([byte]0)
    $bw.Write([UInt16]1)
    $bw.Write([UInt16]32)
    $bw.Write($len)
    $bw.Write($offset)
    $offset += $len
}
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $bw.Write($pngs[$i])
}
$bw.Flush(); $bw.Dispose(); $fs.Dispose()
Write-Host "[LiteShell] Generated $outPath"
