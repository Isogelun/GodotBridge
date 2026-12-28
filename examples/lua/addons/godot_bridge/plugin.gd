@tool
extends EditorPlugin

const Solution := preload("solution.gd")
const VS2026_MENU := "GodotBridge · 生成 Visual Studio 2026 (.slnx)"
const VS2022_MENU := "GodotBridge · 生成 Visual Studio 2022 (.sln)"


func _enter_tree() -> void:
	if OS.get_name() == "Windows":
		add_tool_menu_item(VS2026_MENU, Solution.generate.bind("slnx"))
		add_tool_menu_item(VS2022_MENU, Solution.generate.bind("sln"))
		EditorInterface.get_resource_filesystem().filesystem_changed.connect(_sync_solution.bind(false))
		_sync_solution.call_deferred()
	if not ClassDB.class_exists("BridgeCore"):
		push_error("[GodotBridge] Core GDExtension (gb_core.dll) is not loaded.")
		return
	for language: Dictionary in BridgeCore.get_languages():
		var state: String = "loaded" if language.get("loaded", false) else str(language.get("status", "unknown"))
		print("[GodotBridge] language '%s' (%s): %s" % [language.get("id"), language.get("display_name"), state])


func _sync_solution(refresh := true) -> void:
	if is_inside_tree() and ProjectSettings.get_setting("godotbridge/auto_generate_solution", true):
		Solution.generate(ProjectSettings.get_setting("godotbridge/solution_format", "slnx"), refresh)


func _exit_tree() -> void:
	if OS.get_name() == "Windows":
		EditorInterface.get_resource_filesystem().filesystem_changed.disconnect(_sync_solution.bind(false))
		remove_tool_menu_item(VS2026_MENU)
		remove_tool_menu_item(VS2022_MENU)
