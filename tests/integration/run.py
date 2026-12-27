"""Run the Lua example and A1–A6 in an isolated copy with freshly built DLLs."""

import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
from tempfile import TemporaryDirectory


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


def run(godot, project, *args, marker=None, expected=()):
    print("Godot", *args, flush=True)
    result = subprocess.run([godot, "--headless", "--path", project, *args],
                            cwd=project, timeout=90, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
    print(result.stdout, flush=True)
    result.check_returncode()
    if marker and marker not in result.stdout:
        raise RuntimeError(f"Missing {marker}")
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
    shutil.copy2(HERE / "runtime.gd", project)
    shutil.copy2(ROOT / "tests/fixtures/lua/Checked.lua", project / "scripts")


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


def test(project, godot, core, lua, use_import=False):
    prepare(project, core, lua)
    initialize(project, godot, use_import)
    language = project / "addons/godot_bridge/languages/lua"
    run(godot, project, "--quit-after", "30", marker="LUA_BASIC_PASS")
    script = ("--script", "res://runtime.gd", "--")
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

    (language / "bin/windows-x86_64" / lua.name).rename(project.parent / lua.name)
    run(godot, project, *script, "missing", marker="INTEGRATION_PASS", expected=("gb_lang_lua.dll",))


if __name__ == "__main__":
    check_virtuals(ROOT / "thirdparty/godot-cpp/gdextension/extension_api-4-8.json")
    run_root = Path.home() / "AppData/Local/GodotBridge/integration-runs"
    run_root.mkdir(parents=True, exist_ok=True)
    parser = argparse.ArgumentParser()
    parser.add_argument("godot", type=Path)
    parser.add_argument("core", type=Path)
    parser.add_argument("lua", type=Path)
    parser.add_argument("--use-import", action="store_true", help="Exercise native --import shutdown")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="godotbridge-", dir=run_root) as temp:
        test(Path(temp) / "project", args.godot, args.core, args.lua, args.use_import)
