local Api = class("Api")

function Api:probe(offset)
    assert(Vector2.ZERO == Vector2() and KEY_W == 87)
    assert(offset.dot(offset) == 25)
    assert(type(Input.is_key_pressed(KEY_W)) == "boolean")
    assert(Engine.get_process_frames() >= 0)
    assert(self:get_position() == self.position)
    assert(not pcall(function() self.position = "invalid" end))
    assert(not pcall(function() Input.get_vector(123) end))
    self:translate(offset)
    return self.position + Input.get_vector("move_left", "move_right", "move_up", "move_down")
end

return Api
