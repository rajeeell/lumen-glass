# Copyright 2026 The Lumen Glass Authors
# SPDX-License-Identifier: Apache-2.0
#
# Draws the Lumen Glass icon and writes res/lumen-glass.ico.
# Run from the repository root:  powershell -File tools/make-icon.ps1

param([string]$Output = "res/lumen-glass.ico")

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

function New-RoundedPath([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

function New-IconBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $s = $size / 256.0
    $inset = [Math]::Max(0.5, 10 * $s)
    $box = $size - 2 * $inset
    $radius = 60 * $s
    $shape = New-RoundedPath $inset $inset $box $box $radius

    # Glass body: a cool blue gradient.
    $body = New-Object System.Drawing.Drawing2D.LinearGradientBrush (
        (New-Object System.Drawing.PointF 0, 0), (New-Object System.Drawing.PointF $size, $size),
        [System.Drawing.Color]::FromArgb(255, 120, 205, 255), [System.Drawing.Color]::FromArgb(255, 52, 92, 235))
    $g.FillPath($body, $shape)

    # A soft lens in the middle, like light gathering in thick glass.
    $lens = New-Object System.Drawing.Drawing2D.GraphicsPath
    $lr = 70 * $s
    $lens.AddEllipse(($size / 2) - $lr, ($size / 2) - $lr + 8 * $s, 2 * $lr, 2 * $lr)
    $lensBrush = New-Object System.Drawing.Drawing2D.PathGradientBrush $lens
    $lensBrush.CenterColor = [System.Drawing.Color]::FromArgb(150, 255, 255, 255)
    $lensBrush.SurroundColors = @([System.Drawing.Color]::FromArgb(0, 255, 255, 255))
    $g.FillPath($lensBrush, $lens)

    # Top sheen.
    $g.SetClip($shape)
    $sheen = New-Object System.Drawing.Drawing2D.LinearGradientBrush (
        (New-Object System.Drawing.PointF 0, $inset), (New-Object System.Drawing.PointF 0, ($size * 0.55)),
        [System.Drawing.Color]::FromArgb(110, 255, 255, 255), [System.Drawing.Color]::FromArgb(0, 255, 255, 255))
    $g.FillRectangle($sheen, 0, 0, $size, $size * 0.55)
    $g.ResetClip()

    # Bright rim, strongest at the top-left where light catches the edge.
    $rimWidth = [Math]::Max(1.0, 7 * $s)
    $rimInset = $inset + $rimWidth / 2
    $rimShape = New-RoundedPath $rimInset $rimInset ($size - 2 * $rimInset) ($size - 2 * $rimInset) ([Math]::Max(1, $radius - $rimWidth / 2))
    $rimBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush (
        (New-Object System.Drawing.PointF 0, 0), (New-Object System.Drawing.PointF $size, $size),
        [System.Drawing.Color]::FromArgb(235, 255, 255, 255), [System.Drawing.Color]::FromArgb(70, 255, 255, 255))
    $rim = New-Object System.Drawing.Pen $rimBrush, $rimWidth
    $g.DrawPath($rim, $rimShape)

    $g.Dispose()
    return $bmp
}

function Get-DibBytes([System.Drawing.Bitmap]$bmp) {
    # 32-bit DIB: BITMAPINFOHEADER, bottom-up BGRA pixels, then a 1-bit AND mask.
    $size = $bmp.Width
    $ms = New-Object System.IO.MemoryStream
    $w = New-Object System.IO.BinaryWriter $ms
    $w.Write([int]40); $w.Write([int]$size); $w.Write([int]($size * 2))
    $w.Write([int16]1); $w.Write([int16]32); $w.Write([int]0)
    $w.Write([int]($size * $size * 4)); $w.Write([int]0); $w.Write([int]0); $w.Write([int]0); $w.Write([int]0)
    for ($y = $size - 1; $y -ge 0; $y--) {
        for ($x = 0; $x -lt $size; $x++) {
            $c = $bmp.GetPixel($x, $y)
            $w.Write([byte]$c.B); $w.Write([byte]$c.G); $w.Write([byte]$c.R); $w.Write([byte]$c.A)
        }
    }
    $maskStride = [int]([Math]::Ceiling($size / 32.0) * 4)
    for ($y = $size - 1; $y -ge 0; $y--) {
        $row = New-Object byte[] $maskStride
        for ($x = 0; $x -lt $size; $x++) {
            if ($bmp.GetPixel($x, $y).A -eq 0) { $row[[int][Math]::Floor($x / 8)] = $row[[int][Math]::Floor($x / 8)] -bor (0x80 -shr ($x % 8)) }
        }
        $w.Write($row)
    }
    $w.Flush()
    # The comma stops PowerShell from unrolling the array into single objects.
    return , $ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$images = foreach ($size in $sizes) {
    $bmp = New-IconBitmap $size
    if ($size -eq 256) {
        $ms = New-Object System.IO.MemoryStream
        $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $bytes = $ms.ToArray()
    } else {
        $bytes = Get-DibBytes $bmp
    }
    $bmp.Dispose()
    [pscustomobject]@{ Size = $size; Bytes = [byte[]]$bytes }
}

$out = New-Object System.IO.MemoryStream
$w = New-Object System.IO.BinaryWriter $out
$w.Write([int16]0); $w.Write([int16]1); $w.Write([int16]$images.Count)
$offset = 6 + 16 * $images.Count
foreach ($img in $images) {
    $dim = if ($img.Size -ge 256) { 0 } else { $img.Size }
    $w.Write([byte]$dim); $w.Write([byte]$dim); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([int16]1); $w.Write([int16]32); $w.Write([int]$img.Bytes.Length); $w.Write([int]$offset)
    $offset += $img.Bytes.Length
}
foreach ($img in $images) { $w.Write([byte[]]$img.Bytes) }
$w.Flush()
$path = Join-Path (Get-Location) $Output
[System.IO.File]::WriteAllBytes($path, $out.ToArray())
Write-Output "Wrote $path ($($out.Length) bytes, sizes: $($sizes -join ', '))"
