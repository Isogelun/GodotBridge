"""Exercise regeneration, version selection, filtering and incompatible API changes."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from generate_engine_api import generate, main


source = Path(sys.argv[1])
api = json.loads(source.read_text(encoding="utf-8"))
with TemporaryDirectory() as temp:
    path = Path(temp)
    main(source, path)
    before = (path / "engine_api.inc").read_bytes()
    main(source, path)
    assert before == (path / "engine_api.inc").read_bytes()
    custom = path / "extension_api.json"
    api["builtin_classes"].reverse()
    custom.write_text(json.dumps(api), encoding="utf-8")
    main(custom, path)
    assert before == (path / "engine_api.inc").read_bytes()
    api["header"]["version_minor"] += 1
    node = next(c for c in api["classes"] if c["name"] == "Node2D")
    node["methods"].extend([
        dict(name="test_new_method", is_const=True, return_value=dict(type="float")),
        dict(name="test_dictionary_method", is_const=True, return_value=dict(type="Dictionary")),
    ])
    custom.write_text(json.dumps(api), encoding="utf-8")
    main(custom, path)
    changed = (path / "engine_api.inc").read_bytes()
    assert b"test_new_method" in changed and b"test_dictionary_method" in changed
    assert json.loads((path / "engine_api.json").read_text(encoding="utf-8"))["header"] == api["header"]
    action = next(m for c in api["classes"] if c["name"] == "Input"
                  for m in c["methods"] if m["name"] == "is_action_pressed")
    action["return_value"]["type"] = "float"
    try:
        generate(api)
    except ValueError as exc:
        assert "Input.is_action_pressed" in str(exc)
    else:
        raise AssertionError("signature change not detected")
