local function push(ctx, entity)
    if ctx.input_pressed("PushSphere") then
        ctx.add_velocity(entity, { x = 2.8, y = 0.35, z = 1.2 })
    end
end

return {
    state = { x = 0, z = 0 },

    on_start = function(ctx, self)
        local p = ctx.get_position(self.entity)
        if not p then return end
        self.state.x, self.state.z = p.x, p.z
        push(ctx, self.entity)
    end,

    on_update = function(ctx, self)
        local p = ctx.get_position(self.entity)
        if not p then return end
        local radius = ctx.get_sphere_radius(self.entity)
        if radius > 0.0001 then
            local r = ctx.get_rotation(self.entity)
            r.x = r.x + (p.z - self.state.z) / radius
            r.z = r.z - (p.x - self.state.x) / radius
            ctx.set_rotation(self.entity, r)
        end
        self.state.x, self.state.z = p.x, p.z
        push(ctx, self.entity)
    end
}
