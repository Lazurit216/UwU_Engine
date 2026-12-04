return {
    fields = {
        speed = { type = "number", default = 0.75, min = 0.1, max = 4 },
        arrival = { type = "number", default = 0.14, min = 0.02, max = 0.6 }
    },
    state = { beacon = { type = "entity" } },

    on_start = function(ctx, self)
        local pos = ctx.get_position(self.entity)
        self.state.beacon = ctx.find_nearby(pos, 100, "Beacon")[1]
    end,

    on_update = function(ctx, self, dt)
        local beacon = self.state.beacon
        if not beacon or not ctx.is_alive(beacon) then return end
        local dest = ctx.get_position(beacon)
        local pos = ctx.get_position(self.entity)
        local dx, dy, dz = dest.x - pos.x, dest.y - pos.y, dest.z - pos.z
        local distance = math.sqrt(dx*dx + dy*dy + dz*dz)
        if distance <= self.fields.arrival then
            ctx.set_position(self.entity, dest)
        else
            local step = math.min(1, self.fields.speed * dt / distance)
            ctx.set_position(self.entity, { x = pos.x + dx*step, y = pos.y + dy*step, z = pos.z + dz*step })
        end
    end
}
