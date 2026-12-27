<#
.SYNOPSIS
    把构建产物部署到示例项目的 addons/godot_bridge/ 目录。

.DESCRIPTION
    复制 gb_core.dll、gb_lang_lua.dll 和 Lua 插件清单。构建目录请使用独立的新目录，
    例如 $buildDir = Join-Path $env:LOCALAPPDATA ("GodotBridge\build-checks\" + [guid]::NewGuid().ToString('N'))

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File examples\lua\deploy_bridge.ps1 -BuildDir $buildDir
#>
param(
    [Parameter(Mandatory = $true)] [string] $BuildDir,
    [string] $Configuration = 'Release'
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
$addon = Join-Path $PSScriptRoot 'addons\godot_bridge'
$bin = Join-Path $BuildDir "bin\$Configuration"

$copies = @(
    @{ Source = Join-Path $bin 'gb_core.dll'; Target = Join-Path $addon 'bin\windows-x86_64\gb_core.dll' },
    @{ Source = Join-Path $bin 'gb_lang_lua.dll'; Target = Join-Path $addon 'languages\lua\bin\windows-x86_64\gb_lang_lua.dll' },
    @{ Source = Join-Path $repo 'languages\lua\plugin.json'; Target = Join-Path $addon 'languages\lua\plugin.json' }
)

foreach ($copy in $copies) {
    if (-not (Test-Path -LiteralPath $copy.Source)) {
        throw "Missing build output '$($copy.Source)'. Build targets gb_core and gb_lang_lua in $Configuration configuration first."
    }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $copy.Target) | Out-Null
    Copy-Item -LiteralPath $copy.Source -Destination $copy.Target -Force
    Write-Host "deployed $($copy.Target)"
}
