extends Node
## GodotBridge Lua 示例的入口。
## 两个节点挂载同一个 Character.lua：验证默认值、方法调用和实例隔离。
## 任一检查失败时进程以退出码 1 结束；全部通过时打印 LUA_BASIC_PASS 并以 0 结束。

var _failures: Array[String] = []


func _ready() -> void:
	var a: Node = get_node("CharacterA")
	var b: Node = get_node("CharacterB")

	# 插件缺失时脚本方法不存在；直接调用会触发脚本错误并中断，所以先检查再调用。
	var script_ready := a.has_method("receive_hit") and a.has_method("describe") \
			and b.has_method("receive_hit") and b.has_method("describe")
	if not script_ready:
		_failures.append("Lua 脚本没有挂载到 CharacterA/CharacterB；请查看输出中的 GodotBridge 启动错误。")
		_finish()
		return

	_check(a.get("health") == 100, "CharacterA 初始 health 应为 100，实际 %s" % [a.get("health")])
	_check(b.get("health") == 100, "CharacterB 初始 health 应为 100，实际 %s" % [b.get("health")])

	a.call("receive_hit", 50)

	_check(a.get("health") == 50, "受击后 CharacterA 的 health 应为 50，实际 %s" % [a.get("health")])
	_check(b.get("health") == 100, "CharacterB 的 health 应仍为 100，实际 %s" % [b.get("health")])
	var described: Variant = a.call("describe")
	_check(described == "unnamed:50", "CharacterA.describe() 应返回 unnamed:50，实际 %s" % [described])

	print("CHARACTER_A_HEALTH_INITIAL=100")
	print("CHARACTER_B_HEALTH_INITIAL=100")
	print("CHARACTER_A_HEALTH_AFTER_HIT=%s" % [a.get("health")])
	print("CHARACTER_B_HEALTH_AFTER_HIT=%s" % [b.get("health")])
	print("CHARACTER_A_DESCRIBE=%s" % [described])
	_finish()


func _finish() -> void:
	for failure in _failures:
		push_error(failure)
	if _failures.is_empty():
		print("LUA_BASIC_PASS")
		get_tree().quit(0)
	else:
		print("LUA_BASIC_FAIL count=%d" % _failures.size())
		get_tree().quit(1)


func _check(condition: bool, message: String) -> void:
	if not condition:
		_failures.append(message)
