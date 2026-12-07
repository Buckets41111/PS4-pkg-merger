# Draws sce_sys/icon0.png (512x512): three file parts joining into one.
param([string]$Out = "$PSScriptRoot\..\sce_sys\icon0.png", [string]$Font = "$PSScriptRoot\Montserrat-Regular.ttf")
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap 512, 512
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = 'AntiAlias'
$g.TextRenderingHint = 'AntiAlias'
$bg = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.Point 0, 0), (New-Object System.Drawing.Point 512, 512), ([System.Drawing.Color]::FromArgb(30, 34, 44)), ([System.Drawing.Color]::FromArgb(14, 16, 20))
$g.FillRectangle($bg, 0, 0, 512, 512)

function RoundRect($x, $y, $w, $h, $r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $p.AddArc($x, $y, $r * 2, $r * 2, 180, 90); $p.AddArc($x + $w - $r * 2, $y, $r * 2, $r * 2, 270, 90)
    $p.AddArc($x + $w - $r * 2, $y + $h - $r * 2, $r * 2, $r * 2, 0, 90); $p.AddArc($x, $y + $h - $r * 2, $r * 2, $r * 2, 90, 90)
    $p.CloseFigure(); return $p
}
$accent = [System.Drawing.Color]::FromArgb(76, 194, 255)
$parts = @([System.Drawing.Color]::FromArgb(90, 110, 140), [System.Drawing.Color]::FromArgb(110, 140, 180), [System.Drawing.Color]::FromArgb(130, 170, 220))
for ($i = 0; $i -lt 3; $i++) {
    $brush = New-Object System.Drawing.SolidBrush $parts[$i]
    $g.FillPath($brush, (RoundRect (70 + $i * 130) 70 112 150 18))
}
$pen = New-Object System.Drawing.Pen $accent, 14
$pen.StartCap = 'Round'; $pen.EndCap = 'ArrowAnchor'
$g.DrawLine($pen, 256, 240, 256, 300)
$g.FillPath((New-Object System.Drawing.SolidBrush $accent), (RoundRect 70 316 372 70 20))

$fonts = New-Object System.Drawing.Text.PrivateFontCollection
$fonts.AddFontFile((Resolve-Path $Font))
$f = New-Object System.Drawing.Font $fonts.Families[0], 40, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
$fmt = New-Object System.Drawing.StringFormat; $fmt.Alignment = 'Center'; $fmt.LineAlignment = 'Center'
$g.DrawString(".pkg", $f, (New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(14, 16, 20))), (New-Object System.Drawing.RectangleF 70, 316, 372, 70), $fmt)
$f2 = New-Object System.Drawing.Font $fonts.Families[0], 54, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
$g.DrawString("PKG Merger", $f2, [System.Drawing.Brushes]::White, (New-Object System.Drawing.RectangleF 0, 400, 512, 90), $fmt)
New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
