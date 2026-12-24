-- Yaw belongs to the camera. Only its initial value comes from the rat.
local function place(ctx, self)
    local s = self.state
    local center = ctx.get_position(s.rat)
    local reach = self.fields.distance * math.cos(s.pitch)
    ctx.set_position(self.entity, {
        x = center.x - math.sin(s.yaw) * reach,
        y = center.y + 0.57 + self.fields.distance * math.sin(s.pitch),
        z = center.z - math.cos(s.yaw) * reach
    })
    ctx.set_rotation(self.entity, { x = s.pitch, y = s.yaw, z = 0 })
end

return {
    fields = {
        distance = { type = "number", default = 3.9, min = 2.5, max = 6 },
        sensitivity = { type = "number", default = 0.0035, min = 0.0001, max = 0.03 }
    },
    state = { rat = { type = "entity" }, yaw = 0, pitch = 0.33 },

    on_start = function(ctx, self)
        local s = self.state
        s.rat = ctx.find_nearby(ctx.get_position(self.entity), 100, "Rat")[1]
        if not s.rat then return end
        s.yaw = ctx.get_rotation(s.rat).y
        place(ctx, self)
    end,

    on_update = function(ctx, self, dt)
        local s = self.state
        if not s.rat or not ctx.is_alive(s.rat) then return end
        local dx, dy = ctx.mouse_delta()
        s.yaw = (s.yaw + dx * self.fields.sensitivity) % (2 * math.pi)
        s.pitch = math.max(0.08, math.min(1.16, s.pitch + dy * self.fields.sensitivity))
        place(ctx, self)
    end
}
