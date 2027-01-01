"""Run the Lua example and A1–A6 in an isolated copy with freshly built DLLs."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def check_virtuals(api_path):
    # Editor and debugger callbacks are not all exercised by a normal game run.
    api = json.loads(api_path.read_text(encoding="utf-8"))
    header = (ROOT / "core/include/godotbridge/core/script_classes.hpp").read_text(encoding="utf-8")
    classes = {cls["name"]: cls for cls in api["classes"]}
    for base in ("ScriptLanguageExtension", "ScriptExtension", "ResourceFormatLoader", "ResourceFormatSaver"):
        body = header.split("public godot::" + base + " {", 1)[1].split("\n};", 1)[0]
        overrides = set(re.findall(r"\b(_\w+)\s*\([^;]*?\)\s*(?:const\s+)?override\s*;", body))
        required = {m["name"] for m in classes[base]["methods"] if m.get("is_required")}
        if required - overrides:
            raise RuntimeError(f"{base} missing overrides: {sorted(required - overrides)}")
        print(f"{base}: {len(required)} required overrides covered")


def run(godot, project, *args, marker=None, expected=(), breakpoint=None):
    print("Godot", *args, flush=True)
    env = os.environ.copy()
    env.pop("GB_LUA_BREAKPOINTS", None)
    if breakpoint:
        env["GB_LUA_BREAKPOINTS"] = breakpoint
    result = subprocess.run([godot, "--headless", "--path", project, *args],
                            env=env, input="locals\nstack\nstep\ncontinue\n" if breakpoint else None,
                            cwd=project, timeout=90, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
    print(result.stdout, flush=True)
    result.check_returncode()
    if marker and marker not in result.stdout:
        raise RuntimeError(f"Missing {marker}")
    if breakpoint:
        for token in ("[Lua] " + breakpoint, "damage = 50", "stack traceback:", "in method 'take_damage'"):
            if token not in result.stdout:
                raise RuntimeError(f"Missing debugger output {token}")
        if result.stdout.count("[Lua] res://scripts/Character.lua:") != 2:
            raise RuntimeError("Lua single-step failed")
    errors = [line for line in result.stdout.splitlines() if "ERROR:" in line or "WARNING:" in line]
    for message in expected:
        if not errors or message not in errors.pop(0):
            raise RuntimeError(f"Expected diagnostic containing {message}")
    if errors or "must be overridden" in result.stdout:
        raise RuntimeError(f"Unexpected Godot diagnostics: {errors}")


def prepare(project, core, lua):
    # Use only the example fixtures. Manually created scripts must not prefill dialog test paths.
    example = ROOT / "examples/lua"
    project.mkdir()
    for name in ("project.godot", "Main.gd", "Main.tscn"):
        shutil.copy2(example / name, project)
    shutil.copytree(example / "scripts", project / "scripts")
    shutil.copytree(example / "addons/godot_bridge", project / "addons/godot_bridge",
                    ignore=shutil.ignore_patterns("bin"))
    addon = project / "addons/godot_bridge"
    language = addon / "languages/lua"
    shutil.copy2(ROOT / "languages/lua/plugin.json", language)
    for binary, folder in [(core, addon), (lua, language)]:
        target = folder / "bin/windows-x86_64"
        target.mkdir(parents=True)
        shutil.copy2(binary, target)
    shutil.copy2(ROOT / "tests/fixtures/lua/Variants.lua", project / "scripts")
    shutil.copy2(HERE / "runtime.gd", project)
    shutil.copy2(ROOT / "tests/fixtures/lua/Api.lua", project / "scripts")
    shutil.copy2(ROOT / "tests/fixtures/lua/Checked.lua", project / "scripts")
    scripts = project / "scripts"
    shutil.copy2(ROOT / "tests/fixtures/lua/Components.lua", scripts)
    for name, source in {
        "Empty": 'local Empty = class("Empty")\nreturn Empty',
        "waves": 'return { spawn = Vector2(42, 23) }',
        "cycle": 'return require("scripts.cycle")',
        "Derived": 'local Derived = class("Derived", require("scripts.Components"))\nreturn Derived',
    }.items():
        (scripts / (name + ".lua")).write_text(source, encoding="utf-8")


def initialize(project, godot, use_import):
    # Godot 4.8 Steam can crash on --import shutdown. Keep that path independently testable.
    if use_import:
        run(godot, project, "--import", marker="language 'lua' (Bridge Lua): loaded")
    else:
        # Only instrument the isolated copy. Frame counts can expire before the first scan finishes.
        plugin = project / "addons/godot_bridge/plugin.gd"
        original = plugin.read_bytes()
        try:
            plugin.write_bytes(original + b"\n" + (HERE / "bootstrap.gd.inc").read_bytes())
            run(godot, project, "--editor", marker="BRIDGE_SCAN_READY")
        finally:
            plugin.write_bytes(original)
    extensions = (project / ".godot/extension_list.cfg").read_text(encoding="utf-8").splitlines()
    if "res://addons/godot_bridge/godot_bridge.gdextension" not in extensions:
        raise RuntimeError("Godot did not register the Bridge extension")


def check_solution(project, godot, expected):
    solution = project / "GodotBridge Lua Example.slnx"
    projects = list(project.glob("*.GodotBridge.csproj"))
    if len(projects) != 1:
        raise RuntimeError(f"Expected one SDK-style GodotBridge project, got {projects}")
    csproj = projects[0]
    reference = ET.parse(solution).find("Project")
    if reference is None or (project / reference.attrib["Path"]).resolve() != csproj.resolve():
        raise RuntimeError("Generated solution does not reference the game project")
    xml = ET.parse(csproj)
    if xml.find("./Import[@Sdk='Microsoft.NET.Sdk']") is None or xml.findtext(".//TargetFramework") != "net8.0":
        raise RuntimeError("Generated project is not an SDK-style project")
    if xml.findtext(".//{*}EnableDefaultItems") != "false":
        raise RuntimeError("Generated project must explicitly control its workspace files")
    patterns = xml.find("./ItemGroup/None").attrib["Include"].split(";")
    files = {path for pattern in patterns for path in project.glob(pattern)}
    if "**/*.cs" not in patterns or "**/*.lua" not in patterns or xml.find(".//Compile") is not None:
        raise RuntimeError("Expected C# and Lua workspace globs without compilation")
    if not all(project / path in files for path in expected):
        raise RuntimeError(f"Missing game files in {csproj}: {files}")
    if Path(xml.findtext(".//{*}RunCommand")).resolve() != godot.resolve():
        raise RuntimeError("Generated run command does not point to Godot")
    print("SOLUTION_PASS", *expected)


def test(project, godot, core, lua, use_import=False):
    prepare(project, core, lua)
    initialize(project, godot, use_import)
    if sys.platform == "win32":
        check_solution(project, godot, ["Main.gd", "Main.tscn", "scripts/Character.lua", "project.godot"])
        legacy = project / "GodotBridge Lua Example.sln"
        if legacy.exists():
            raise RuntimeError("Only .slnx should be created by default")
        config = project / "project.godot"
        with config.open("a", encoding="utf-8") as settings:
            settings.write('\n[godotbridge]\nsolution_format="both"\n')
    language = project / "addons/godot_bridge/languages/lua"
    lines = (project / "scripts/Character.lua").read_text(encoding="utf-8").splitlines()
    line = lines.index("    self.health = self.health - damage") + 1
    run(godot, project, "--quit-after", "30", marker="LUA_BASIC_PASS", breakpoint=f"res://scripts/Character.lua:{line}")
    script = ("--script", "res://runtime.gd", "--")
    run(godot, project, *script, "variants", marker="VARIANTS_PASS")
    run(godot, project, *script, "movement", marker="MOVEMENT_PASS")
    run(godot, project, *script, "components", marker="COMPONENTS_PASS")
    run(godot, project, *script, "lifecycle", marker="INTEGRATION_PASS")
    run(godot, project, *script, "diagnostics", marker="INTEGRATION_PASS",
        expected=("expected integer", "outside int32 range", "intentional failure"))

    check = project / "addons/check"
    check.mkdir()
    shutil.copy2(HERE / "editor.gd", check)
    (check / "plugin.cfg").write_text(
        '[plugin]\nname="Check"\ndescription="Inspector test"\nauthor="GodotBridge"\n'
        'version="1.0"\nscript="editor.gd"\n', encoding="utf-8")
    config = project / "project.godot"
    config.write_text(config.read_text(encoding="utf-8").replace(
        '"res://addons/godot_bridge/plugin.cfg"', '"res://addons/godot_bridge/plugin.cfg", "res://addons/check/plugin.cfg"'
    ), encoding="utf-8")
    for step in ("save", "reopen"):
        run(godot, project, "--editor", "res://Main.tscn", "--", step, marker="A2_PASS")

    # A user template with the engine placeholders; the create-script step expects it to be offered by the dialog.
    templates = project / "script_templates/Node"
    templates.mkdir(parents=True)
    (templates / "custom.lua").write_bytes(
        b"-- _CLASS_ extends _BASE_\nlocal _CLASS_ = class(\"_CLASS_\")\n\n"
        b"function _CLASS_:_ready()\nend\n\nfunction _CLASS_:_process(delta)\nend\n\nreturn _CLASS_\n")
    # The dialog refuses to overwrite files, so the step must not depend on what the example project contains.
    for name in ("new_script.lua", "plain_script.lua", "my-player 2.lua", "custom_script.lua"):
        (project / name).unlink(missing_ok=True)
    # Before the fix the editor crashed with 0xC0000005 as soon as "Create" was pressed for a Bridge script.
    run(godot, project, "--editor", "res://Main.tscn", "--", "create", marker="CREATE_PASS 4 scripts")
    if sys.platform == "win32":
        check_solution(project, godot, ["new_script.lua", "my-player 2.lua", "custom_script.lua"])
        if r"GodotBridge Lua Example.GodotBridge.csproj" not in legacy.read_text(encoding="utf-8"):
            raise RuntimeError("Missing SDK-style Visual Studio 2022 project reference")
        legacy.write_bytes(b"existing solution")
        modern = project / "GodotBridge Lua Example.slnx"
        modern.write_bytes(b"<Solution />")
    run(godot, project, "--editor", "res://Main.tscn", "--", "attached", marker="ATTACH_REOPEN_PASS")
    if sys.platform == "win32":
        for path, original in [(legacy, b"existing solution"), (modern, b"<Solution />")]:
            fallback = path.with_suffix(".GodotBridge" + path.suffix)
            if path.read_bytes() != original or not fallback.exists():
                raise RuntimeError(f"Existing solution overwritten or missing fallback: {path}")
    run(godot, project, *script, "attached", marker="INTEGRATION_PASS")

    (language / "bin/windows-x86_64" / lua.name).unlink()
    run(godot, project, *script, "missing", marker="INTEGRATION_PASS", expected=("gb_lang_lua.dll",))


if __name__ == "__main__":
    default_api = ROOT / "thirdparty/godot-cpp/gdextension/extension_api-4-8.json"
    run_root = Path.home() / "AppData/Local/GodotBridge/integration-runs"
    run_root.mkdir(parents=True, exist_ok=True)
    parser = argparse.ArgumentParser()
    parser.add_argument("godot", type=Path)
    parser.add_argument("core", type=Path)
    parser.add_argument("lua", type=Path)
    parser.add_argument("--use-import", action="store_true", help="Exercise native --import shutdown")
    parser.add_argument("--api", type=Path, default=default_api)
    args = parser.parse_args()
    check_virtuals(args.api)
    temp = TemporaryDirectory(prefix="godotbridge-", dir=run_root)
    project = Path(temp.name) / "project"
    try:
        test(project, args.godot, args.core, args.lua, args.use_import)
    finally:
        # A Windows watcher can keep an empty directory open after Godot exits.
        # Never suppress errors from Godot or failures to remove actual files.
        for attempt in range(6):
            try:
                temp.cleanup()
                break
            except PermissionError as exc:
                if getattr(exc, "winerror", None) not in (5, 32):
                    raise
                if attempt == 5:
                    root = Path(temp.name)
                    if Path(exc.filename) not in (project, root) or any(
                        entry != project or not entry.is_dir() for entry in root.rglob("*")
                    ):
                        raise
                    print(f"Cleanup deferred, empty directory held by Windows: {root}", file=sys.stderr)
                    break
                time.sleep(0.2)
