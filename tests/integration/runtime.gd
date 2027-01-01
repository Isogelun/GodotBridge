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
		"variants":
			_variants()
		"movement":
			await _movement()
		"components":
			await _components()
		"attached":
			var scene: Node = load("res://Main.tscn").instantiate()
			scene.set_script(null)
			root.add_child(scene)
			var child = scene.get_node("LuaChild")
			var component: Node = load("res://Component.tscn").instantiate()
			_check(component.get("items") == [4, 5] and component.get("config") == {"wave": 9}
					and component.get("asset") is Gradient, "composite scene roundtrip")
			component.free()
			_check(child.get_script() is BridgeLuaScript and child.has_method(&"_ready")
					and BridgeCore.get_instance_handle(child) != 0, "Lua instance missing after editor save")
			scene.free()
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


func _components() -> void:
	var script: Script = load("res://scripts/Components.lua")
	var derived: Script = load("res://scripts/Derived.lua")
	_check(derived.get_base_script() == script and derived.get_instance_base_type() == &"Node2D", "base class")
	_check(not load("res://scripts/waves.lua").can_instantiate(), "plain module is attachable")
	var a := Node2D.new()
	var b := Node2D.new()
	a.set_script(load("res://scripts/Empty.lua"))
	_check(BridgeCore.get_instance_handle(a) != 0, "empty class failed")
	a.set_script(script)
	b.set_script(script)
	var events := []
	_check(a.has_signal("damaged") and script.get_script_signal_list()[0].args[0].name == "damage", "signal metadata")
	a.connect("damaged", func(amount, target): events.append([amount, target]))
	_check(a.call("probe") == true and events == [[3, a]], "custom signal or module loading")
	_check(a.get("items") == [3] and b.get("items") == [], "shared array")
	_check(a.get("config") == {"wave": 2} and b.get("config") == {}, "shared dictionary")
	var asset := Gradient.new()
	a.set("asset", asset)
	_check(a.get("asset") == asset and b.get("asset") == null, "resource identity")
	a.set("asset", null)
	_check(a.get("asset") == null, "clear resource")
	var timer := Timer.new()
	a.call("watch", timer, 0)
	timer.timeout.emit()
	_check(a.get("hits") == 1 and _stats().callback_connections == 1, "real Timer callback")
	a.call("unwatch", timer)
	_check(_stats().callback_connections == 0 and timer.timeout.get_connections().is_empty(), "explicit disconnect")
	a.call("watch", timer, CONNECT_ONE_SHOT)
	timer.timeout.emit()
	_check(a.get("hits") == 2 and _stats().callback_connections == 0, "one-shot count")
	a.call("watch", timer, CONNECT_REFERENCE_COUNTED)
	a.call("watch", timer, CONNECT_REFERENCE_COUNTED)
	_check(_stats().callback_connections == 1, "reference-counted duplicate")
	a.set_script(null)
	_check(timer.timeout.get_connections().is_empty(), "reference-counted disconnect")
	a.set_script(script)
	a.call("watch_function", timer)
	var stale: Callable = a.call("watch", timer, CONNECT_DEFERRED)
	timer.timeout.emit()
	_check(a.get("hits") == 10 and _stats().callback_connections == 2, "anonymous callback")
	a.set_script(null)
	_check(timer.timeout.get_connections().is_empty(), "connections survived detach")
	a.set_script(derived)
	stale.call()
	timer.timeout.emit()
	await process_frame
	_check(a.get("hits") == 0 and _stats().callback_connections == 0, "deferred callback hit replacement")
	a.call("watch", timer, 0)
	timer.timeout.emit()
	_check(a.get("hits") == 1, "inherited callback")
	timer.free()
	_check(_stats().callback_connections == 0, "freed source retained")
	await _callback_lifetimes(a, b, script)
	a.free()
	b.free()
	if failures == 0:
		print("COMPONENTS_PASS")


func _callback_lifetimes(a: Node, b: Node, script: Script) -> void:
	var timer := Timer.new()
	a.set_script(script)
	var alias: Callable = a.call("watch_alias", timer)
	var other: Callable = b.call("target_callback", a)
	other.call()
	_check(a.get("hits") == 1 and b.get("hits") == 0, "callback target identity")
	timer.timeout.emit()
	a.set_script(null)
	a.set_script(script)
	await process_frame
	await process_frame
	_check(a.get("hits") == 0 and timer.timeout.get_connections().is_empty(), "queued alias hit new script")
	alias.call()
	other.call()
	_check(a.get("hits") == 0, "saved alias hit new script")

	var keep: Callable = a.call("closure", timer, 0)
	timer.timeout.disconnect(keep)
	_check(a.call("closure_alive") == true, "external Callable lost closure")
	keep.call()
	_check(a.get("hits") == 1, "external Callable failed after disconnect")
	keep = Callable()
	await process_frame
	await process_frame
	_check(a.call("closure_alive") == false, "external Callable retained after release")

	a.call("closure", timer, CONNECT_ONE_SHOT | CONNECT_DEFERRED)
	_check(a.call("closure_alive") == true, "live signal lost closure")
	timer.timeout.emit()
	_check(a.call("closure_alive") == true, "deferred one-shot lost closure")
	await process_frame
	await process_frame
	_check(a.get("hits") == 2 and a.call("closure_alive") == false, "one-shot delivery or release")
	var source := Timer.new()
	a.call("watch_bound", source)
	_check(a.call("closure_alive") == true, "bound callback collected early")
	source.timeout.emit()
	source.free()
	await process_frame
	await process_frame
	_check(a.get("hits") == 5 and a.call("closure_alive") == false, "bound callback or freed source")
	var samples := []
	for i in 3:
		var kb = a.call("churn", timer, 1000)
		_check(kb is float and _stats().callback_connections == 0, "closure churn %d" % i)
		samples.append(kb)
	print("CALLBACK_GC_KIB ", samples)
	timer.free()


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


func _movement() -> void:
	for action in ["move_left", "move_right", "move_up", "move_down"]:
		if not InputMap.has_action(action):
			InputMap.add_action(action)
	var player := Node2D.new()
	player.position = Vector2(640, 360)
	player.set_script(load("res://scripts/WasdPlayer.lua"))
	root.add_child(player)
	player.set_process(false)
	player.call("_process", 0.5)
	_check(player.position == Vector2(640, 360), "idle movement")
	Input.action_press("move_right")
	player.call("_process", 0.5)
	_check(player.position.is_equal_approx(Vector2(760, 360)), "horizontal movement")
	Input.action_press("move_up")
	player.call("_process", 0.5)
	var expected := Vector2(760, 360) + Vector2(1, -1).normalized() * 120
	_check(player.position.is_equal_approx(expected), "diagonal normalization")
	Input.action_release("move_up")
	player.set_script(load("res://scripts/Api.lua"))
	var result = player.call("probe", Vector2(3, 4))
	_check(result is Vector2 and result.is_equal_approx(expected + Vector2(4, 4)), "engine call and vector roundtrip")
	Input.action_release("move_right")
	player.set_script(load("res://scripts/WasdPlayer.lua"))
	player.set_process(true)
	Input.action_press("move_down")
	var before := player.position
	await process_frame
	await process_frame
	Input.action_release("move_down")
	_check(player.position.y > before.y, "automatic process movement")
	player.free()
	if failures == 0:
		print("MOVEMENT_PASS")


func _variants() -> void:
	var owner := Node3D.new()
	var child := Node.new()
	child.name = "Target"
	owner.add_child(child)
	root.add_child(owner)
	owner.set_script(load("res://scripts/Variants.lua"))
	var value = owner.call("probe", Vector3(1, 2, 3), [42], {"k": "ok"})
	_check(value is Dictionary and value.get("ok") == true, "variant roundtrip")
	_check(owner.position.is_equal_approx(Vector3(2, 4, 6)), "native Vector3 write")
	child.free()
	_check(owner.call("check_stale") == true, "stale object access")
	owner.call("collect")
	_check(_stats().variant_handles == 0, "unreleased Variant handles after Lua GC")
	owner.free()
	if failures == 0:
		print("VARIANTS_PASS")
