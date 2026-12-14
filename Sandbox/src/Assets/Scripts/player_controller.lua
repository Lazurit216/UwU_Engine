local function control(ctx, self)
    local x, z = 0, 0
    if ctx.input_down("PlayerMoveLeft") then x = x - 1 end
    if ctx.input_down("PlayerMoveRight") then x = x + 1 end
    if ctx.input_down("PlayerMoveForward") then z = z + 1 end
    if ctx.input_down("PlayerMoveBackward") then z = z - 1 end

    if not ctx.move(self.entity, x, z) then return end
    if self.fields.face_direction and (x ~= 0 or z ~= 0) then
        local rotation = ctx.get_rotation(self.entity)
        rotation.y = math.atan(x, z)
        ctx.set_rotation(self.entity, rotation)
    end
    if ctx.input_pressed("PlayerJump") then ctx.jump(self.entity) end
end

return {
    fields = { face_direction = { type = "boolean", default = true } },
    on_start = control,
    on_update = control
}
