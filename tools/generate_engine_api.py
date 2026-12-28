"""Generate the binding inventory and Core dispatch tables from one Godot API dump."""
import json
import sys
from pathlib import Path


def generate(api):
    h = api["header"]
    if h["version_major"] != 4 or h["version_minor"] < 8:
        raise ValueError("Expected a compatible Godot 4.8+ API")
    builtins = {c["name"]: c for c in api["builtin_classes"]}
    classes = {c["name"]: c for c in api["classes"]}
    singletons = {s["name"]: s["type"] for s in api["singletons"]}
    rows, constants, enums = {}, {}, set()

    def add_enums(owner, groups):
        for group in groups:
            prefix = (owner + "." if owner else "") + group["name"]
            enums.add(prefix)
            for item in group["values"]:
                for name in (owner, prefix):
                    constants[name + "." + item["name"]] = item["value"]

    add_enums("", api["global_enums"])
    for k in api.get("global_constants", []):
        constants["." + k["name"]] = k["value"]
    for name, cls in [*classes.items(), *builtins.items()]:
        add_enums(name, cls.get("enums", []))
        for k in cls.get("constants", []):
            if name in builtins:
                rows[name, k["name"]] = ["k", [], 0, k["type"], False]
            else:
                constants[name + "." + k["name"]] = k["value"]
        for p in cls.get("members", []) + cls.get("properties", []):
            writable = name in builtins or p.get("setter")
            rows[name, p["name"]] = ["w" if writable else "r", [], 0, p["type"], False]
        for signal in cls.get("signals", []):
            rows[name, signal["name"]] = ["s", [], 0, "Signal", False]
        for method in cls.get("methods", []):
            key = method["name"]
            if method.get("is_virtual") or key in ("free", "set_script", "reference", "unreference", "init_ref"):
                continue
            args = method.get("arguments", [])
            result = method.get("return_type", method.get("return_value", {}).get("type", "void"))
            rows[name, key] = ["t" if method.get("is_static") else "m",
                               [a["type"] for a in args], sum("default_value" not in a for a in args),
                               result, method.get("is_vararg", False)]
    required = {
        ("Input", "get_vector"): (["StringName"] * 4 + ["float"], 4, "Vector2"),
        ("Input", "is_action_pressed"): (["StringName", "bool"], 1, "bool"),
        ("Node2D", "position"): ([], 0, "Vector2"),
        ("Vector2", "normalized"): ([], 0, "Vector2"),
        ("Vector2", "length"): ([], 0, "float"),
    }
    for key, signature in required.items():
        if key not in rows or tuple(rows[key][1:4]) != signature:
            raise ValueError("Incompatible engine signature " + ".".join(key))
    if "Input" not in singletons or rows["Node2D", "position"][0] != "w":
        raise ValueError("Missing Input or writable Node2D.position")
    constructors = {tuple(a["type"] for a in c.get("arguments", [])) for c in builtins["Vector2"]["constructors"]}
    if not {(), ("Vector2",), ("float", "float")} <= constructors:
        raise ValueError("Vector2 constructors changed")
    return dict(header=h, singletons=singletons, builtin_classes=api["builtin_classes"],
                classes=api["classes"], utility_functions=api["utility_functions"],
                global_enums=api["global_enums"], global_constants=api.get("global_constants", []),
                constants=constants, enums=sorted(enums),
                columns=["class", "name", "kind", "arguments", "required", "result", "vararg"],
                members=sorted([owner, key, *data] for (owner, key), data in rows.items()))


def utility(f):
    name = f["name"]
    if not name.isascii() or not name.isidentifier():
        raise ValueError(name)
    result = f.get("return_type", "void")
    args = [a["type"] for a in f.get("arguments", [])]
    q = json.dumps(name)
    start = f"if (key == {q}) {{\n"
    if name == "is_instance_valid":
        return start + "    if (n != 1) return GB_ERROR_INVALID_ARGUMENT;\n    result = a[0].get_validated_object() != nullptr;\n    return GB_OK;\n}\n"
    if f.get("is_vararg"):
        ret = {"String": "String", "Variant": "Variant", "void": "Variant"}[result]
        return start + f"""    if (n < {len(args)}) return GB_ERROR_INVALID_ARGUMENT;
    static auto fn = godot::internal::get_utility_function({q}, {int(f["hash"])}u);
    if (!fn) return GB_ERROR_CAPABILITY_MISSING;
    {ret} tmp;
    fn(&tmp, reinterpret_cast<GDExtensionConstVariantPtr *>(ptrs), n);
    result = tmp;
    return GB_OK;
}}
"""
    casts = {"Variant": "a[{i}]", "float": "double(a[{i}])", "int": "int64_t(a[{i}])",
             "String": "String(a[{i}])", "PackedByteArray": "PackedByteArray(a[{i}])"}
    expr = ", ".join(casts[t].format(i=i) for i, t in enumerate(args))
    tests = [f"n != {len(args)}"] + [f"!convert(a[{i}], {json.dumps(t)})" for i, t in enumerate(args)]
    assignment = "" if result == "void" else "result = "
    return start + "    if (" + " || ".join(tests) + ") return GB_ERROR_INVALID_ARGUMENT;\n" + \
        f"    {assignment}UtilityFunctions::{('type_of' if name == 'typeof' else name)}({expr});\n    return GB_OK;\n}}\n"


def main(source, destination):
    data = generate(json.loads(Path(source).read_text(encoding="utf-8")))
    out = Path(destination)
    out.mkdir(exist_ok=True, parents=True)
    lines = ["// Generated by generate_engine_api.py"]
    q = json.dumps

    def table(typ, name, entries):
        lines.append(f"static constexpr {typ} {name}[] = {{")
        lines.extend("    {" + ", ".join(entry) + "}," for entry in entries)
        lines.append("};")

    table("Member", "members", ([q(c + "." + k), q(kind), q("|".join(args)), str(required),
                                 str(len(args)), str(vararg).lower(), q(ret)]
                                for c, k, kind, args, required, ret, vararg in
                                sorted(data["members"], key=lambda r: r[0] + "." + r[1])))
    table("Constant", "constants", ([q(k), str(int(v) & ((1 << 64)-1)) + "ULL"]
                                    for k, v in sorted(data["constants"].items())))
    types = {c["name"]: [c.get("inherits", ""), -1, c.get("is_instantiable", False)]
             for c in data["classes"]}
    variant_types = next(e for e in data["global_enums"] if e["name"] == "Variant.Type")
    indices = {v["name"][5:].replace("_", "").lower(): v["value"]
               for v in variant_types["values"] if v["name"].startswith("TYPE_")}
    for cls in data["builtin_classes"]:
        key = cls["name"].lower()
        if key not in indices:
            raise ValueError("Missing Variant.Type for " + cls["name"])
        types[cls["name"]] = ["", indices[key], False]
    for group in data["enums"]:
        types.setdefault(group, ["", -2, False])
    for f in data["utility_functions"]:
        types.setdefault(f["name"], ["", -3, False])
    table("TypeInfo", "types", ([q(name), q(base), str(index), str(new).lower(),
                                 str(name in data["singletons"]).lower()]
                                for name, (base, index, new) in sorted(types.items())))
    lines.append("static GB_Status utility_call(std::string_view key, int n, Variant *a, const Variant **ptrs, Variant &result) {")
    lines.extend(utility(f) for f in data["utility_functions"])
    lines.append("return GB_ERROR_NOT_FOUND;\n}")
    (out / "engine_api.inc").write_bytes(("\n".join(lines) + "\n").encode())
    (out / "engine_api.json").write_bytes(json.dumps(data, sort_keys=True, indent=2).encode())
    print(data["header"]["version_full_name"], len(data["members"]), "generated member records")


if __name__ == "__main__":
    main(*sys.argv[1:])
