local pulse_radius = 1.65
local target_prefab = "Prefabs/audio_target.json"

local function show(ctx, self)
    local s = self.state
    local text = string.format("Wave %d/%d   Beacon %d HP   Hits %d",
        s.wave, self.fields.waves, math.max(0, self.fields.beacon_hp - s.damage), s.hits)
    if s.result ~= "" then text = s.result .. "   |   " .. text
    elseif self.fields.show_hint then text = text .. "   |   Space: pulse" end
    ctx.set_text(text)
end

local function spawn_wave(ctx, self, center)
    local count = self.fields.wave_size
    local spawned = 0
    for i = 1, count do
        local angle = 2 * math.pi * (i - 1) / count + self.state.wave * 0.4
        if self.fields.pattern == "Fan" then angle = angle * 0.48 end
        local radius = 3.3 + (i - 1) * 0.12
        local handle = ctx.spawn_prefab(target_prefab, {
            x = center.x + radius * math.cos(angle), y = center.y + radius * math.sin(angle), z = center.z
        })
        if handle then spawned = spawned + 1 end
    end
    if spawned > 0 then self.state.wave = self.state.wave + 1 end
    self.state.delay = 1
end

return {
    fields = {
        wave_size = { type = "integer", default = 3, min = 1, max = 8 },
        waves = { type = "integer", default = 3, min = 1, max = 8 },
        beacon_hp = { type = "integer", default = 3, min = 1, max = 12 },
        show_hint = { type = "boolean", default = true },
        pattern = { type = "enum", choices = { "Ring", "Fan" }, default = "Ring" }
    },
    state = { wave = 0, damage = 0, hits = 0, delay = 1, result = "" },

    on_start = function(ctx, self)
        show(ctx, self)
    end,

    on_update = function(ctx, self, dt)
        local s = self.state
        if s.result ~= "" then show(ctx, self) return end
        local pos = ctx.get_position(self.entity)
        local targets = ctx.find_nearby(pos, 100, "Wave target")
        if #targets == 0 then
            if s.wave >= self.fields.waves then s.result = "Victory"
            else
                s.delay = s.delay - dt
                if s.delay <= 0 then spawn_wave(ctx, self, pos) end
            end
        else
            local pulse = ctx.input_pressed("Pulse")
            for _, target in ipairs(targets) do
                local p = ctx.get_position(target)
                local dx, dy, dz = p.x - pos.x, p.y - pos.y, p.z - pos.z
                local d2 = dx*dx + dy*dy + dz*dz
                if d2 < 0.000001 then
                    ctx.play_one_shot("Audio/damage.wav", p, true)
                    ctx.destroy(target)
                    s.damage = s.damage + 1
                elseif pulse and d2 <= pulse_radius * pulse_radius then
                    ctx.play_one_shot("Audio/pulse.wav", p)
                    ctx.destroy(target)
                    s.hits = s.hits + 1
                    pulse = false
                end
            end
        end
        if s.damage >= self.fields.beacon_hp then
            s.result = "Defeat"
            for _, target in ipairs(targets) do ctx.destroy(target) end
        end
        show(ctx, self)
    end
}
