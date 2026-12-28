local Test = class("Test")
Test.count = export(0)

function Test:hit()
    self.count = self.count + 1
end

function Test:probe(v, list, map)
    self.position = v * 2
    assert(self.position == Vector3(2,4,6))
    assert(list[0] == 42 and map.k == "ok")
    local a = Array()
    a.append(Vector3.UP)
    assert(#a == 1 and a[0].y == 1)
    local d = Dictionary()
    d.ok = true
    local p = PackedInt32Array()
    p.append(3)
    p[0] = 8
    assert(p[0] == 8)
    assert(Color.RED.r == 1 and Vector2i(1,2).x == 1)
    assert(Transform3D().basis == Basis() and Quaternion().w == 1)
    local q = Vector4(1,2,3,4)
    q.w = 7
    assert(q.w == 7 and abs(sin(0.0)) == 0)
    assert(Node.PROCESS_MODE_INHERIT == 0 and Key.KEY_W == KEY_W)
    assert(self:get_tree().get_root() ~= nil)
    self.target = self:get_node("Target")
    assert(tostring(self.target.name) == "Target")
    local timer = Timer.new()
    self:add_child(timer)
    local cb = Callable(self, StringName("hit"))
    timer.timeout.connect(cb)
    timer.timeout.emit()
    timer.timeout.disconnect(cb)
    timer.timeout.emit()
    assert(self.count == 1)
    assert(str("ok", 42) == "ok42")
    assert(typeof(Vector3.ZERO) == TYPE_VECTOR3)
    assert(Color.from_string("red", Color.BLACK) == Color.RED)
    assert(JSON.stringify(d) ~= "")
    assert(Time.get_ticks_msec() >= 0)
    assert(Rect2(0,0,5,5).size == Vector2(5,5))
    assert(Vector3i(1,2,3).z == 3 and Vector4i(1,2,3,4).w == 4)
    assert(#PackedVector3Array() == 0 and #PackedByteArray() == 0)
    assert(#PackedFloat64Array() == 0 and #PackedVector4Array() == 0)
    assert(Plane().d == 0 and AABB().size == Vector3.ZERO)
    assert(Projection().x.x == 1 and Transform2D().origin == Vector2.ZERO)
    local res = Gradient.new()
    assert(res.get_point_count() > 0)
    return d
end

function Test:check_stale()
    local valid = is_instance_valid(self.target)
    local success = pcall(function() return self.target.name end)
    return not valid and not success
end

function Test:collect()
    self.target = nil
    collectgarbage("collect")
    collectgarbage("collect")
end

return Test
