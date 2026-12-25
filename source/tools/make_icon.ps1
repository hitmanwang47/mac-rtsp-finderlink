param(
    [string]$OutputPath = (Join-Path $PSScriptRoot "..\app.ico")
)

Add-Type -AssemblyName System.Drawing

function New-RoundedPath {
    param([System.Drawing.RectangleF]$Rect, [float]$Radius)
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $diameter = $Radius * 2
    $arc = New-Object System.Drawing.RectangleF($Rect.X, $Rect.Y, $diameter, $diameter)
    $path.AddArc($arc, 180, 90)
    $arc.X = $Rect.Right - $diameter
    $path.AddArc($arc, 270, 90)
    $arc.Y = $Rect.Bottom - $diameter
    $path.AddArc($arc, 0, 90)
    $arc.X = $Rect.X
    $path.AddArc($arc, 90, 90)
    $path.CloseFigure()
    return $path
}

function New-IconPng {
    param([int]$Size)
    $bitmap = New-Object System.Drawing.Bitmap($Size, $Size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $graphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $graphics.Clear([System.Drawing.Color]::Transparent)

    $scale = [single]($Size / 256.0)
    $graphics.ScaleTransform($scale, $scale)

    $background = New-RoundedPath -Rect (New-Object System.Drawing.RectangleF(8, 8, 240, 240)) -Radius 52
    $gradient = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(28, 20)),
        (New-Object System.Drawing.PointF(230, 240)),
        [System.Drawing.Color]::FromArgb(255, 14, 119, 112),
        [System.Drawing.Color]::FromArgb(255, 18, 55, 54))
    $graphics.FillPath($gradient, $background)

    $amberBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 222, 143, 49))
    $bar = New-RoundedPath -Rect (New-Object System.Drawing.RectangleF(38, 58, 11, 140)) -Radius 5.5
    $graphics.FillPath($amberBrush, $bar)

    $linePen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(235, 234, 246, 243), 15)
    $linePen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $linePen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $graphics.DrawLine($linePen, 84, 128, 164, 79)
    $graphics.DrawLine($linePen, 84, 128, 170, 178)

    $whiteBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 245, 250, 249))
    $graphics.FillEllipse($amberBrush, 62, 106, 44, 44)
    $graphics.FillEllipse($whiteBrush, 145, 60, 39, 39)
    $graphics.FillEllipse($whiteBrush, 151, 159, 39, 39)

    $graphics.Dispose()
    $stream = New-Object System.IO.MemoryStream
    $bitmap.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
    $bytes = $stream.ToArray()
    $stream.Dispose()
    $bitmap.Dispose()
    $gradient.Dispose()
    $background.Dispose()
    $bar.Dispose()
    $amberBrush.Dispose()
    $whiteBrush.Dispose()
    $linePen.Dispose()
    return ,$bytes
}

$sizes = @(256, 64, 48, 32, 16)
$frames = New-Object 'System.Collections.Generic.List[byte[]]'
foreach ($size in $sizes) {
    $frame = New-IconPng -Size $size
    $frames.Add([byte[]]$frame)
}

$outputDirectory = Split-Path -Parent $OutputPath
if (-not (Test-Path $outputDirectory)) {
    New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
}
$fileStream = [System.IO.File]::Open($OutputPath, [System.IO.FileMode]::Create)
$writer = New-Object System.IO.BinaryWriter($fileStream)
$writer.Write([uint16]0)
$writer.Write([uint16]1)
$writer.Write([uint16]$sizes.Count)

$offset = 6 + (16 * $sizes.Count)
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $size = $sizes[$i]
    $frame = $frames[$i]
    $dimension = if ($size -eq 256) { 0 } else { $size }
    $writer.Write([byte]$dimension)
    $writer.Write([byte]$dimension)
    $writer.Write([byte]0)
    $writer.Write([byte]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]32)
    $writer.Write([uint32]$frame.Length)
    $writer.Write([uint32]$offset)
    $offset += $frame.Length
}
foreach ($frame in $frames) {
    $writer.Write($frame)
}
$writer.Dispose()
$fileStream.Dispose()
Write-Output "Wrote $OutputPath"
