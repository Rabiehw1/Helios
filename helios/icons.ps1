# Package the selected Helios emblem at each Windows size from the full-resolution lockup.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$dir = Join-Path $PSScriptRoot '../branding/helios'
$art = [Drawing.Bitmap]::FromFile((Join-Path $dir 'arcadia-helios.png'))
try {
    if ($art.Width -ne 886 -or $art.Height -ne 887) { throw 'Unexpected lockup dimensions' }
    $frames = [ordered]@{}
    foreach ($size in 16,20,24,32,40,48,64,96,128,256) {
        $bitmap = [Drawing.Bitmap]::new($size,$size,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $g = [Drawing.Graphics]::FromImage($bitmap)
        $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
        $g.DrawImage($art,[Drawing.Rectangle]::new(0,0,$size,$size),161,45,564,564,[Drawing.GraphicsUnit]::Pixel)
        $g.Dispose()
        # Drop the dark plate outside the solar mark so the icon works on a light taskbar.
        for ($y=0; $y -lt $size; $y++) {
            for ($x=0; $x -lt $size; $x++) {
                $p = $bitmap.GetPixel($x,$y)
                $alpha = [Math]::Clamp([int](($p.R-27)*3.0),0,255)
                if ($alpha -lt 255) { $bitmap.SetPixel($x,$y,[Drawing.Color]::FromArgb($alpha,$p)) }
            }
        }
        $buf = [IO.MemoryStream]::new()
        $bitmap.Save($buf,[Drawing.Imaging.ImageFormat]::Png)
        $frames[[string]$size]=$buf.ToArray()
        $buf.Dispose()
        $bitmap.Dispose()
    }
    $out = [IO.BinaryWriter]::new([IO.File]::Create((Join-Path $dir 'helios.ico')))
    try {
        $out.Write([uint16]0); $out.Write([uint16]1); $out.Write([uint16]$frames.Count)
        $offset=6+16*$frames.Count
        foreach ($size in $frames.Keys) {
            $out.Write([byte]([int]$size % 256)); $out.Write([byte]([int]$size % 256))
            $out.Write([uint16]0); $out.Write([uint16]1); $out.Write([uint16]32)
            $out.Write([int]$frames[$size].Length); $out.Write([int]$offset)
            $offset+=$frames[$size].Length
        }
        foreach ($bytes in $frames.Values) { $out.Write([byte[]]$bytes) }
    } finally { $out.Dispose() }
} finally { $art.Dispose() }
