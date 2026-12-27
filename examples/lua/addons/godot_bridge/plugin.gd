@tool
extends EditorPlugin

func _enter_tree() -> void:
	if not ClassDB.class_exists("BridgeCore"):
		push_error("[GodotBridge] Core GDExtension (gb_core.dll) is not loaded.")
		return
	for language: Dictionary in BridgeCore.get_languages():
		var state: String = "loaded" if language.get("loaded", false) else str(language.get("status", "unknown"))
		print("[GodotBridge] language '%s' (%s): %s" % [language.get("id"), language.get("display_name"), state])

func _exit_tree() -> void:
	pass
