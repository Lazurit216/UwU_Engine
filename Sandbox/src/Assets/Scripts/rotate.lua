-- Angular speeds are in radians per second, like Transform rotations.
local function advance(angle, speed, dt)
    return (angle + speed * dt + math.pi) % (2 * math.pi) - math.pi
end

return {
    fields = {
        speed_y = { type = "number", default = 0, min = -20, max = 20 },
        speed_z = { type = "number", default = 0, min = -20, max = 20 },
        bob_amplitude = { type = "number", default = 0, min = 0, max = 5 },
        bob_speed = { type = "number", default = 1.6, min = 0, max = 20 }
    },
    state = { center_y = 0, phase = 0 },

    on_start = function(ctx, self)
        local p = ctx.get_position(self.entity)
        if p then self.state.center_y = p.y end
    end,

    on_update = function(ctx, self, dt)
        local r = ctx.get_rotation(self.entity)
        if not r then return end
        local f = self.fields
        if f.speed_y ~= 0 then r.y = advance(r.y, f.speed_y, dt) end
        if f.speed_z ~= 0 then r.z = advance(r.z, f.speed_z, dt) end
        ctx.set_rotation(self.entity, r)
        if f.bob_amplitude > 0 then
            local p = ctx.get_position(self.entity)
            self.state.phase = advance(self.state.phase, f.bob_speed, dt)
            p.y = self.state.center_y + math.sin(self.state.phase) * f.bob_amplitude
            ctx.set_position(self.entity, p)
        end
    end
}
