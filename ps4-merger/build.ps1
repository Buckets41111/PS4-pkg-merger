# Builds the PS4 package IV0000-PKGM20000_00-PKGMERGER2000000.pkg into .\out
# Needs the OpenOrbis PS4 toolchain and a clang/lld (here: the one bundled with zig).
param(
    [string]$Toolchain = "$env:LOCALAPPDATA\ps4dev\oo\OpenOrbis\PS4Toolchain",
    [string]$Zig = "$env:LOCALAPPDATA\ps4dev\zigwhl\ziglang\zig.exe"
)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$env:DOTNET_ROLL_FORWARD = 'Major' # PkgTool targets .NET Core 3.0; run it on whatever newer .NET is installed
$env:OO_PS4_TOOLCHAIN = $Toolchain # create-fself looks it up
$Title = 'PKG Merger'
$Version = '1.00'
$TitleId = 'PKGM20000'
$ContentId = 'IV0000-PKGM20000_00-PKGMERGER2000000'

function Run($exe) {
    & $exe @args
    if ($LASTEXITCODE -ne 0) { throw "$exe failed with exit code $LASTEXITCODE" }
}

$obj = 'build\ps4'
$stage = 'build\pkg'
Remove-Item -Recurse -Force $obj, $stage, out -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $obj, "$stage\sce_sys\about", "$stage\sce_module", out | Out-Null

$objects = @()
foreach ($src in 'app', 'merge', 'ui', 'main_ps4') {
    Run $Zig clang --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -Wall `
        -isysroot $Toolchain -isystem "$Toolchain\include" -c "src\$src.c" -o "$obj\$src.o"
    $objects += "$obj\$src.o"
}
Run $Zig ld.lld -m elf_x86_64 -pie --script "$Toolchain\link.x" --eh-frame-hdr -o "$obj\pkgmerger.elf" `
    "-L$Toolchain\lib" -lc -lkernel -lSceVideoOut -lScePad -lSceUserService -lSceSystemService `
    "$Toolchain\lib\crt1.o" @objects
Run "$Toolchain\bin\windows\create-fself.exe" -in "$obj\pkgmerger.elf" --out "$obj\pkgmerger.oelf" --eboot "$stage\eboot.bin" --paid 0x3800000000000011

$tool = "$Toolchain\bin\windows\PkgTool.Core.exe"
$sfo = "$stage\sce_sys\param.sfo"
Run $tool sfo_new $sfo
Run $tool sfo_setentry $sfo APP_TYPE --type Integer --maxsize 4 --value 1
Run $tool sfo_setentry $sfo APP_VER --type Utf8 --maxsize 8 --value $Version
Run $tool sfo_setentry $sfo ATTRIBUTE --type Integer --maxsize 4 --value 0
Run $tool sfo_setentry $sfo CATEGORY --type Utf8 --maxsize 4 --value gd
Run $tool sfo_setentry $sfo CONTENT_ID --type Utf8 --maxsize 48 --value $ContentId
Run $tool sfo_setentry $sfo DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
Run $tool sfo_setentry $sfo SYSTEM_VER --type Integer --maxsize 4 --value 0
Run $tool sfo_setentry $sfo TITLE --type Utf8 --maxsize 128 --value $Title
Run $tool sfo_setentry $sfo TITLE_ID --type Utf8 --maxsize 12 --value $TitleId
Run $tool sfo_setentry $sfo VERSION --type Utf8 --maxsize 8 --value $Version

Copy-Item sce_sys\icon0.png "$stage\sce_sys\"
Copy-Item sce_sys\about\right.sprx "$stage\sce_sys\about\"
Copy-Item sce_module\*.prx "$stage\sce_module\"

Push-Location $stage
try {
    Run "$Toolchain\bin\windows\create-gp4.exe" -out pkg.gp4 --content-id=$ContentId `
        --files "eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_module/libc.prx sce_module/libSceFios2.prx"
    Run $tool pkg_build pkg.gp4 "$PSScriptRoot\out"
} finally {
    Pop-Location
}
Get-ChildItem out\*.pkg | Select-Object Name, Length
