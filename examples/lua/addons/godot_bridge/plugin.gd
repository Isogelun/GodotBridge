@tool
extends EditorPlugin

const Solution := preload("solution.gd")
const VS2026_MENU := "GodotBridge · 生成 Visual Studio 2026 (.slnx)"
const VS2022_MENU := "GodotBridge · 生成 Visual Studio 2022 (.sln)"

var exporter: EditorExportPlugin


class BridgeExport extends EditorExportPlugin:
	func _get_name() -> String:
		return "GodotBridge"

	func _export_begin(features: PackedStringArray, _debug: bool, _path: String, _flags: int) -> void:
		if "windows" not in features or "x86_64" not in features:
			return
		for language: Dictionary in BridgeCore.get_languages():
			if not language.get("loaded", false):
				continue
			var manifest: String = language.manifest_path
			var library: String = language.library_path
			add_file(manifest, FileAccess.get_file_as_bytes(manifest), false)
			add_shared_object(library, PackedStringArray(), library.get_base_dir().trim_prefix("res://"))


func _enter_tree() -> void:
	if OS.get_name() == "Windows":
		add_tool_menu_item(VS2026_MENU, Solution.generate.bind("slnx"))
		add_tool_menu_item(VS2022_MENU, Solution.generate.bind("sln"))
		_sync_solution.call_deferred()
	if not ClassDB.class_exists("BridgeCore"):
		push_error("[GodotBridge] Core GDExtension (gb_core.dll) is not loaded.")
		return
	exporter = BridgeExport.new()
	add_export_plugin(exporter)
	for language: Dictionary in BridgeCore.get_languages():
		var state: String = "loaded" if language.get("loaded", false) else str(language.get("status", "unknown"))
		print("[GodotBridge] language '%s' (%s): %s" % [language.get("id"), language.get("display_name"), state])


func _sync_solution() -> void:
	if is_inside_tree() and ProjectSettings.get_setting("godotbridge/auto_generate_solution", true):
		Solution.generate(ProjectSettings.get_setting("godotbridge/solution_format", "slnx"))


func _exit_tree() -> void:
	if exporter:
		remove_export_plugin(exporter)
		exporter = null
	if OS.get_name() == "Windows":
		remove_tool_menu_item(VS2026_MENU)
		remove_tool_menu_item(VS2022_MENU)
