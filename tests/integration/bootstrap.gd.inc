# Appended only to the temporary editor plugin during initial discovery.
# The initial GDScript reload can cancel a coroutine suspended in _ready().
var scan_idle_since := -1

func _process(_delta: float) -> void:
	var fs := EditorInterface.get_resource_filesystem()
	if fs.is_scanning() or fs.get_filesystem().find_file_index("Main.tscn") < 0:
		scan_idle_since = -1
		return
	if scan_idle_since < 0:
		scan_idle_since = Time.get_ticks_msec()
	if Time.get_ticks_msec() - scan_idle_since < 500:
		return
	set_process(false)
	for language: Dictionary in BridgeCore.get_languages():
		if language.get("id") == "lua" and language.get("loaded", false):
			print("BRIDGE_SCAN_READY")
	get_tree().quit()
