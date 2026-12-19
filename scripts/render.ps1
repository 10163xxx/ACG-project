param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Release",

    [ValidateSet("Showcase", "Greenhouse", "Gallery", "Test")]
    [string]$Scene = "Showcase",

    [ValidateSet("UV", "Volume", "InhomogeneousVolume", "Mipmap", "MipmapNoFilter", "OBJ", "Materials")]
    [string]$Test = "UV",

    # Panel name of a feature gallery scene, with -Scene Gallery
    # (path_tracer --help lists them).
    [string]$Panel = "",

    [string]$ObjPath = "assets\tests\models\test_model.obj",

    # Final-deliverable resolution override, e.g. -Resolution 1920x1080.
    # The factory defaults stay small for quick iteration; final
    # greenhouse renders are made at 1920x1080 through this switch.
    [string]$Resolution = "",

    [switch]$Build,

    # Filter the HDR environment lookup bilinearly (path_tracer
    # --env-bilinear); off keeps the single-texel lookup the existing
    # renders were made with.
    [switch]$EnvBilinear,

    [switch]$Preview,

    [switch]$Draft
)

$ErrorActionPreference = "Stop"
if ($Preview -and $Draft) {
    throw "Preview and Draft cannot be used together."
}

if (($Preview -or $Draft) -and $Scene -ne "Greenhouse") {
    throw "Preview and Draft are currently for Greenhouse only."
}

if ($Resolution -and $Resolution -notmatch '^\d+x\d+$') {
    throw "Resolution must look like 1920x1080."
}
$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Renderer = Join-Path $ProjectRoot "build\$Config\path_tracer.exe"
$Converter = Join-Path $PSScriptRoot "convert_ppm_to_jpg.py"

if ($Build) {
    cmake --build (Join-Path $ProjectRoot "build") --config $Config
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed with exit code $LASTEXITCODE"
    }
}
if (-not (Test-Path $Renderer)) {
    throw "Renderer not found: $Renderer. Build the project first."
}

switch ($Scene) {
    "Showcase" {
        $PpmName = "showcase_scene"
        $RenderArgs = @("--scene", "showcase")
    }
    "Greenhouse" {
        $PpmName = "greenhouse_scene"
        $RenderArgs = @("--scene", "greenhouse")
    }
    "Gallery" {
        if (-not $Panel) {
            throw "-Scene Gallery needs -Panel <name>, e.g. -Panel materials."
        }
        $PpmName = "gallery_$($Panel.Replace('-', '_'))"
        $RenderArgs = @("--scene", "gallery", "--test", $Panel)
    }
    "Test" {
        switch ($Test) {
            "UV" { $TestName = "uv"; $PpmName = "uv_test" }
            "Volume" { $TestName = "volume"; $PpmName = "volume_test" }
            "InhomogeneousVolume" {
                $TestName = "inhomogeneous-volume"
                $PpmName = "inhomogeneous_volume_test"
            }
            "Mipmap" { $TestName = "mipmap"; $PpmName = "mipmap_test" }
            "MipmapNoFilter" {
                $TestName = "mipmap-no-filter"
                $PpmName = "mipmap_test_lod0"
            }
            "Materials" { $TestName = "materials"; $PpmName = "material_test" }
            "OBJ" {
                $TestName = "obj"
                $PpmName = "obj_scene"
                $ObjFullPath = Join-Path $ProjectRoot $ObjPath
                if (-not (Test-Path $ObjFullPath -PathType Leaf)) {
                    throw "OBJ file not found: $ObjFullPath"
                }
            }
        }

        $RenderArgs = @("--scene", "test", "--test", $TestName)
        if ($Test -eq "OBJ") {
            $RenderArgs += @("--obj", $ObjFullPath)
        }
    }
}

if ($Draft) {
    $RenderArgs += "--draft"
    $PpmName += "_draft"
}

if ($Preview) {
    $RenderArgs += "--preview"
    $PpmName += "_preview"
}

if ($Resolution) {
    $parts = $Resolution.Split("x")
    $RenderArgs += @("--width", $parts[0], "--height", $parts[1])
}

if ($EnvBilinear) {
    $RenderArgs += "--env-bilinear"
}

$Ppm = Join-Path $ProjectRoot "results\renders\$PpmName.ppm"
$Jpg = Join-Path $ProjectRoot "results\renders\$PpmName.jpg"

Write-Host "Configuration: $Config"
Write-Host "Scene: $Scene"
if ($Scene -eq "Test") { Write-Host "Test: $Test" }
if ($Scene -eq "Gallery") { Write-Host "Panel: $Panel" }

Push-Location $ProjectRoot
try {
    & $Renderer @RenderArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Rendering failed with exit code $LASTEXITCODE"
    }

    if (Get-Command py -ErrorAction SilentlyContinue) {
        & py -3 $Converter $Ppm $Jpg
    } elseif (Get-Command python -ErrorAction SilentlyContinue) {
        & python $Converter $Ppm $Jpg
    } else {
        throw "Python was not found. Install Python and Pillow first."
    }
    if ($LASTEXITCODE -ne 0) {
        throw "PPM-to-JPG conversion failed."
    }
} finally {
    Pop-Location
}

Write-Host "Render completed: $Jpg"
