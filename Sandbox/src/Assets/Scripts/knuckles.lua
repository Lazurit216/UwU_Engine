return {
    fields = { speed = { type = "number", default = 0.92, min = 0.1, max = 5 } },
    state = { rat = { type = "entity" } },

    on_start = function(ctx, self)
        local pos = ctx.get_position(self.entity)
        local rat = ctx.find_nearby(pos, 100, "Rat")[1]
        if not rat then return end
        self.state.rat = rat
        local center = ctx.get_position(rat)
        local yaw = math.atan(center.x - pos.x, center.z - pos.z)
        ctx.set_rotation(self.entity, { x = 0, y = yaw, z = 0 })
        ctx.play_one_shot("Audio/Do_u_know_dawae.mp3", pos)
    end,

    on_update = function(ctx, self, dt)
        local rat = self.state.rat
        if not rat or not ctx.is_alive(rat) then return end
        local pos, center = ctx.get_position(self.entity), ctx.get_position(rat)
        local dx, dz = center.x - pos.x, center.z - pos.z
        local distance = math.sqrt(dx*dx + dz*dz)
        if distance == 0 then return end
        local step = math.min(1, dt * self.fields.speed / distance)
        pos.x, pos.z = pos.x + dx * step, pos.z + dz * step
        ctx.set_position(self.entity, pos)
    end
}
