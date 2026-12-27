extends SceneTree

var failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(condition: bool, message: String) -> void:
	if not condition:
		failures += 1
		push_error(message)


func _run() -> void:
	match OS.get_cmdline_user_args()[0]:
		"lifecycle":
			await _lifecycle()
			await process_frame
			_repeat_scenes()
		"diagnostics":
			_diagnostics()
		"missing":
			var error: String = BridgeCore.get_last_error().message
			_check(error.contains("Bridge Lua") and error.contains("gb_lang_lua.dll")
					and error.contains("Restore"), "A6 missing recovery details: " + error)
			_check(BridgeCore.get_languages().any(func(lang): return lang.id == "lua" and not lang.loaded),
					"A6 Lua should be unavailable")
			print("A6 GDScript and Core still running")
		_:
			_check(false, "Unknown test")
	if failures == 0:
		print("INTEGRATION_PASS")
	quit(0 if failures == 0 else 1)


func _lifecycle() -> void:
	var counter := load("res://scripts/Counter.lua")
	var a := Node.new()
	var b := Node.new()
	for node in [a, b]:
		node.set_script(counter)
		root.add_child(node)
		_check(node.get("ready_count") == 1, "A1 ready")
	# process_frame 在各节点 _process 之前发出，先对齐到同一帧。
	await process_frame
	var start: int = a.get("frame_count")
	_check(b.get("frame_count") == start, "A1 initial frames")
	for frame in range(1, 9):
		await process_frame
		for node in [a, b]:
			_check(node.get("ready_count") == 1 and node.get("frame_count") == start + frame,
					"A1 unexpected callback count at frame %d" % frame)
	print("A1 ready=1 frames=8 per instance")

	var old := BridgeCore.get_instance_handle(a)
	var old_callback := _guarded_call.bind(a.get_instance_id(), old)
	_check(old_callback.call(), "A4 initial callback")
	a.set_script(null)
	_check(not old_callback.call(), "A4 detached callback")
	a.set_script(counter)
	var current := BridgeCore.get_instance_handle(a)
	_check(current != old and BridgeCore.is_instance_valid("lua", current), "A4 replacement handle")
	_check(not old_callback.call() and a.get("label") == "", "A4 stale callback hit replacement")
	a.free()
	_check(not old_callback.call() and not BridgeCore.is_instance_valid("lua", current), "A4 freed handle")
	_check(b.call("set_label", "alive") == "alive", "A4 second instance")
	b.free()
	print("A4 handles=", old, " -> ", current)


func _guarded_call(owner_id: int, handle: int) -> bool:
	if not BridgeCore.is_instance_valid("lua", handle):
		return false
	return instance_from_id(owner_id).call("set_label", "called") == "called"


func _stats() -> Dictionary:
	return BridgeCore.get_stats().languages.lua


func _repeat_scenes() -> void:
	var before := _stats()
	for i in 100:
		var scene: Node = load("res://Main.tscn").instantiate()
		scene.set_script(null) # 不执行示例入口的 quit。
		root.add_child(scene)
		_check(_stats().plugin_instances == before.plugin_instances + 4, "A5 attach %d" % i)
		scene.free()
		var after := _stats()
		for key in ["instances", "script_instances", "plugin_instances", "runtime_references",
				"modules", "plugin_modules", "module_references", "callback_connections", "pending_tasks"]:
			_check(after[key] == before[key], "A5 cycle %d %s: %s -> %s" % [i, key, before[key], after[key]])
	print("A5 cycles=100 before=", before, " after=", _stats())


func _diagnostics() -> void:
	var node := Node.new()
	node.set_script(load("res://scripts/Checked.lua"))
	_check(node.call("set_value", 42) == 42, "A3 valid input")
	for args in [["set_value", ["bad"]], ["set_value", [2147483648]], ["fail", []]]:
		var count: int = _stats().errors
		_check(node.callv(args[0], args[1]) == null, "A3 expected nil on exception")
		var diag: Dictionary = BridgeCore.get_last_error().diagnostic
		_check(_stats().errors == count + 1 and diag.source == "res://scripts/Checked.lua"
				and diag.method == args[0] and diag.line > 0, "A3 diagnostic: %s" % diag)
		_check(node.get("value") == 42, "A3 invalid input changed state")
	_check(node.call("set_value", -2147483648) == -2147483648, "A3 recovery")
	node.free()
	print("A3 type, range, exception and recovery")
