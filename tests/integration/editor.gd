@tool
extends EditorPlugin
## 仅在临时项目中加载。通过 Inspector 修改占位属性，第二次启动编辑器检查磁盘内容。
## 用户参数 "create"：驱动真实的“创建脚本”对话框，验证模板、文件名清理和生成的脚本。


var scan_idle_since := -1


func _process(_delta: float) -> void:
	var fs := EditorInterface.get_resource_filesystem()
	if fs.is_scanning() or EditorInterface.get_edited_scene_root() == null:
		scan_idle_since = -1
		return
	if scan_idle_since < 0:
		scan_idle_since = Time.get_ticks_msec()
	if Time.get_ticks_msec() - scan_idle_since < 500:
		return
	set_process(false)
	await _test()
	# Saving or creating a script can schedule another filesystem update.
	var idle := Time.get_ticks_msec()
	while Time.get_ticks_msec() - idle < 500:
		await get_tree().process_frame
		if fs.is_scanning():
			idle = Time.get_ticks_msec()
	get_tree().quit()


func _test() -> void:
	var args := OS.get_cmdline_user_args()
	if args.has("create"):
		await _create_scripts()
		return
	if args.has("attached"):
		var child := EditorInterface.get_edited_scene_root().get_node("LuaChild")
		var saved: Script = child.get_script()
		if saved is BridgeLuaScript and saved.resource_path == "res://new_script.lua" \
				and saved.get_script_method_list().any(func(method): return method.name == &"_ready"):
			print("ATTACH_REOPEN_PASS")
		else:
			push_error("Lua script missing after reopening scene")
		return
	var scene := EditorInterface.get_edited_scene_root()
	var a := scene.get_node("CharacterA")
	var b := scene.get_node("CharacterB")
	if args.has("save"):
		var component := Node2D.new()
		component.name = "Component"
		component.set_script(load("res://scripts/Components.lua"))
		var fields := component.get_property_list()
		if not fields.any(func(p): return p.name == "asset" and p.hint == PROPERTY_HINT_RESOURCE_TYPE):
			push_error("Missing resource picker")
		if not component.has_signal("damaged"):
			push_error("Missing editor signal")
		component.set("items", [4, 5])
		component.set("config", {"wave": 9})
		component.set("asset", Gradient.new())
		var packed := PackedScene.new()
		if packed.pack(component) != OK or ResourceSaver.save(packed, "res://Component.tscn") != OK:
			push_error("Composite scene save failed")
		component.free()
		a.set_script(null)
		a.set_script(load("res://scripts/Character.lua"))
		EditorInterface.edit_node(a)
		await get_tree().process_frame
		var inspector := EditorInterface.get_inspector()
		for field in inspector.find_children("*", "EditorProperty", true, false):
			if field.get_edited_object() != a:
				continue
			match field.get_edited_property():
				&"health":
					field.emit_changed(&"health", 73)
				&"title":
					field.emit_changed(&"title", "勇者")
		await get_tree().process_frame
		if EditorInterface.save_scene() != OK:
			push_error("A2 save failed")
			return
	var saved_component: Node = load("res://Component.tscn").instantiate()
	if saved_component.get("items") != [4, 5] or saved_component.get("config") != {"wave": 9} or not saved_component.get("asset") is Gradient:
		push_error("Composite Inspector values did not survive save/reopen")
	saved_component.free()
	var stats: Dictionary = BridgeCore.get_stats().languages.lua
	if a.get("health") != 73 or a.get("title") != "勇者" or b.get("health") != 100 or b.get("title") != "unnamed":
		push_error("A2 unexpected values: %s" % [[a.get("health"), a.get("title"), b.get("health"), b.get("title")]])
	elif stats.plugin_instances != 0 or stats.plugin_modules != 0 or scene.get_node("CounterA").get("ready_count") != 0:
		push_error("A2 game logic ran in editor")
	else:
		print("A2_PASS A=73 B=100 plugin_instances=0")


func _find_dialog() -> ConfirmationDialog:
	for node in EditorInterface.get_script_editor().find_children("*", "ConfirmationDialog", true, false):
		if node.get_class() == "ScriptCreateDialog" and node.visible:
			return node
	return null


## 对话框没有可按名称访问的子节点，按 GridContainer 的结构识别各个控件。
func _dialog_controls(dialog: ConfirmationDialog) -> Dictionary:
	var controls := {}
	var grid: Node = null
	for node in dialog.find_children("*", "GridContainer", true, false):
		if node.get_parent() is VBoxContainer and node.get_child_count() > 8:
			grid = node
	for node in grid.get_children():
		if node is OptionButton:
			controls["language"] = node
		elif node is HBoxContainer:
			for child in node.get_children():
				if child is OptionButton:
					controls["templates"] = child
				elif child is CheckBox:
					controls["use_templates"] = child
				elif child is LineEdit:
					# 路径行由 LineEdit 和一个浏览按钮组成，基类行另有两个按钮。
					if node.get_child_count() == 2:
						controls["path"] = child
					else:
						controls["parent"] = child
	return controls


func _create_script(path: String, use_templates: bool, template_text: String) -> bool:
	EditorInterface.get_script_editor().open_script_create_dialog("Node", path)
	await get_tree().process_frame
	var dialog := _find_dialog()
	if dialog == null:
		push_error("create script dialog not found for %s" % path)
		return false
	var controls := _dialog_controls(dialog)
	if controls.size() != 5:
		push_error("create script dialog controls not found: %s" % [controls.keys()])
		return false
	var language: OptionButton = controls["language"]
	var index := -1
	var listed: Array[String] = []
	for i in language.item_count:
		listed.append(language.get_item_text(i))
		if language.get_item_text(i) == "Bridge Lua":
			index = i
	if index < 0:
		push_error("Bridge Lua is not listed in the create script dialog: %s" % [listed])
		return false
	language.select(index)
	language.item_selected.emit(index)
	# 模板列表在语言切换后的下一帧才重建。
	await get_tree().process_frame
	await get_tree().process_frame
	var toggle: CheckBox = controls["use_templates"]
	if toggle.button_pressed != use_templates:
		toggle.button_pressed = use_templates
		toggle.pressed.emit()
	var templates: OptionButton = controls["templates"]
	# ScriptCreateDialog rebuilds this list asynchronously after the toggle changes.
	for _i in 8:
		await get_tree().process_frame
	# 模板名显示为“基类: 名称”，用户模板的名称会被引擎改成首字母大写。
	if use_templates and template_text != "":
		var selected := -1
		for i in templates.item_count:
			if templates.get_item_text(i).to_lower().ends_with(": " + template_text):
				selected = i
		if selected < 0:
			push_error("template %s not listed: %s" % [template_text, templates.text])
			return false
		templates.select(selected)
	var file_path: LineEdit = controls["path"]
	file_path.text = path
	file_path.text_changed.emit(path)
	if dialog.get_ok_button().disabled:
		push_error("create button is disabled for %s" % path)
		return false
	dialog.get_ok_button().pressed.emit()
	await get_tree().process_frame
	await get_tree().process_frame
	if dialog.visible:
		push_error("create script dialog is still open for %s: %s" % [path, dialog.dialog_text])
		return false
	return true


func _check_created(path: String, expected: String, script_class: String, methods: Array) -> bool:
	if not FileAccess.file_exists(path):
		push_error("script was not created: %s" % path)
		return false
	var text := FileAccess.get_file_as_string(path)
	if text != expected:
		push_error("unexpected content in %s:\n%s" % [path, text])
		return false
	# 新建对话框持有的缓存资源会掩盖磁盘加载失败。
	var script: Script = ResourceLoader.load(path, "Script", ResourceLoader.CACHE_MODE_IGNORE)
	if script == null or not script is BridgeLuaScript:
		push_error("created script does not load as a Bridge script: %s -> %s" % [path, script])
		return false
	var names: Array = script.get_script_method_list().map(func(method): return String(method.name))
	names.sort()
	if names != methods:
		push_error("methods of %s are %s, expected %s" % [path, names, methods])
		return false
	# 编辑器中挂载脚本时创建占位实例，不运行游戏逻辑。
	var node := Node2D.new()
	node.set_script(script)
	var attached: bool = node.get_script() == script
	node.free()
	if not attached:
		push_error("created script cannot be attached in the editor: %s" % path)
		return false
	print("CREATED %s class=%s methods=%s" % [path, script_class, names])
	return true


func _create_scripts() -> void:
	await get_tree().process_frame
	const DEFAULT := "local %s = class(\"%s\")\n\nfunction %s:_ready()\nend\n\nreturn %s\n"
	# [路径, 使用模板, 选中的模板或空串, 期望的类名, 期望的方法]
	const CASES := [
		["res://new_script.lua", true, "lua node", "new_script", ["_ready"]],
		# 关闭“使用模板”时引擎传入空模板，仍然生成默认脚本。
		["res://plain_script.lua", false, "", "plain_script", ["_ready"]],
		# 文件名含连字符、空格和数字时转换成合法的 Lua 标识符。
		["res://my-player 2.lua", true, "lua node", "my_player_2", ["_ready"]],
		# 项目模板 res://script_templates/Node/custom.lua 中的占位符被替换。
		["res://custom_script.lua", true, "custom", "custom_script", ["_process", "_ready"]],
	]
	var failed := false
	for each in CASES:
		var script_class: String = each[3]
		var expected: String
		if each[2] == "custom":
			expected = "-- custom_script extends Node\nlocal custom_script = class(\"custom_script\")\n\nfunction custom_script:_ready()\nend\n\nfunction custom_script:_process(delta)\nend\n\nreturn custom_script\n\n"
		else:
			expected = DEFAULT % [script_class, script_class, script_class, script_class]
		var created: bool = await _create_script(each[0], each[1], each[2])
		var checked: bool = created and _check_created(each[0], expected, script_class, each[4])
		failed = failed or not checked
	if not failed:
		var scene := EditorInterface.get_edited_scene_root()
		# 无界面编辑器保存带 CanvasItem 的场景时会尝试读取空的缩略图纹理。
		var child := Node.new()
		child.name = "LuaChild"
		scene.add_child(child)
		child.owner = scene
		child.set_script(load("res://new_script.lua"))
		if child.get_script() == null or EditorInterface.save_scene() != OK:
			push_error("Could not save an attached Lua script")
			return
		print("CREATE_PASS %d scripts" % CASES.size())
