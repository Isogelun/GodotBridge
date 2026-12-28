local WasdPlayer = class("WasdPlayer")

WasdPlayer.speed = export(240.0)

function WasdPlayer:_process(delta)
	local direction = Vector2(0, 0)

	if Input.is_action_pressed("move_left") then
		direction.x = direction.x - 1
	end
	if Input.is_action_pressed("move_right") then
		direction.x = direction.x + 1
	end
	if Input.is_action_pressed("move_up") then
		direction.y = direction.y - 1
	end
	if Input.is_action_pressed("move_down") then
		direction.y = direction.y + 1
	end

	if direction.length() > 0 then
		direction = direction.normalized()
		self.position = self.position + direction * self.speed * delta
	end
end

return WasdPlayer
