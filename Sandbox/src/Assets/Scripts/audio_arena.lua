local tau = 2 * math.pi
local spawn_radius, attack_radius, hit_radius = 9.55, 1.15, 0.66
-- The rat's origin is on the floor. Start one ball radius beyond its nose.
local enemy_y, muzzle_distance, muzzle_height = 0.5931, 0.81, 0.192

local function show(ctx, self)
    local s = self.state
    local hint = s.hp <= 0 and "DEFEAT" or "A/D turn   Mouse look   Space fire"
    ctx.set_text(string.format("HP %d/%d   Wave %d   Kills %d   |   %s",
        s.hp, self.fields.rat_hp, s.wave, s.kills, hint))
end

local function advance_wave(ctx, self, center, dt)
    local s = self.state
    if s.remaining == 0 and #s.enemies > 0 then return end
    s.delay = s.delay - dt
    if s.delay > 0 then return end
    if s.remaining == 0 then
        s.wave = s.wave + 1
        s.remaining = self.fields.wave_size
    end
    -- Stagger the voices. The first enemy of wave one is straight ahead.
    local angle = (s.wave - 1) * 0.78 + (self.fields.wave_size - s.remaining) * tau / self.fields.wave_size
    local enemy = ctx.spawn_prefab("Prefabs/audio_target.json", {
        x = center.x + spawn_radius * math.sin(angle), y = enemy_y,
        z = center.z + spawn_radius * math.cos(angle)
    })
    if enemy then
        table.insert(s.enemies, { entity = enemy, hp = 3 })
        s.remaining = s.remaining - 1
    end
    s.delay = s.remaining == 0 and 1 or 0.65
end

local function control_rat(ctx, self, center, dt)
    local rotation = ctx.get_rotation(self.entity)
    local turn = (ctx.input_down("RatTurnRight") and 1 or 0) - (ctx.input_down("RatTurnLeft") and 1 or 0)
    rotation.y = (rotation.y + turn * dt * self.fields.turn_speed) % tau
    ctx.set_rotation(self.entity, rotation)
    if not ctx.input_pressed("RatFire") then return end

    -- The FBX is Z-up. Its fixed -90 degree X rotation maps the nose to local +Z.
    local dx, dz = math.sin(rotation.y), math.cos(rotation.y)
    local pos = { x = center.x + muzzle_distance * dx, y = center.y + muzzle_height, z = center.z + muzzle_distance * dz }
    local ball = ctx.spawn_prefab("Prefabs/steel_ball.json", pos)
    if ball then
        table.insert(self.state.balls, {
            entity = ball, dx = dx, dz = dz, range = 12,
            rotation = { x = 0, y = rotation.y, z = 0 }
        })
        ctx.play_one_shot("Audio/gun_shot.mp3", pos)
    end
end

-- Earliest entry into a target circle along this frame's segment in XZ.
local function first_hit(enemies, ball, pos, step)
    local index, nearest
    for i, enemy in ipairs(enemies) do
        local x, z = enemy.pos.x - pos.x, enemy.pos.z - pos.z
        local along = x * ball.dx + z * ball.dz
        local across = x * ball.dz - z * ball.dx
        local d = hit_radius * hit_radius - across * across
        if d >= 0 then
            local half = math.sqrt(d)
            local entry = math.max(0, along - half)
            if along + half >= 0 and entry <= step and (not nearest or entry < nearest) then
                nearest, index = entry, i
            end
        end
    end
    return index
end

local function die(ctx, s, index)
    local enemy = table.remove(s.enemies, index)
    ctx.play_one_shot("Audio/undertale_damage.mp3", enemy.pos)
    ctx.destroy(enemy.entity)
end

local function update_balls(ctx, self, dt)
    local s = self.state
    for i = #s.balls, 1, -1 do
        local ball = s.balls[i]
        local pos = ctx.get_position(ball.entity)
        local step = math.min(ball.range, dt * self.fields.ball_speed)
        local hit = pos and first_hit(s.enemies, ball, pos, step)
        if hit then
            local enemy = s.enemies[hit]
            enemy.hp = enemy.hp - 1
            if enemy.hp == 0 then
                s.kills = s.kills + 1
                die(ctx, s, hit)
            else
                ctx.play_one_shot("Audio/oh_no.mp3", enemy.pos)
            end
        end
        if not pos or hit or step >= ball.range then
            if pos then ctx.destroy(ball.entity) end
            table.remove(s.balls, i)
        else
            ball.range = ball.range - step
            pos.x, pos.z = pos.x + ball.dx * step, pos.z + ball.dz * step
            ctx.set_position(ball.entity, pos)
            -- Local X stays perpendicular to the shot, even after the rat turns.
            ball.rotation.x = (ball.rotation.x + tau * self.fields.ball_spin_rps * dt) % tau
            ctx.set_rotation(ball.entity, ball.rotation)
        end
    end
end

local function resolve_attacks(ctx, s, center)
    for i = #s.enemies, 1, -1 do
        local p = s.enemies[i].pos
        local x, z = p.x - center.x, p.z - center.z
        if x*x + z*z <= attack_radius * attack_radius then
            s.hp = s.hp - 1
            ctx.play_one_shot("Audio/minecraft_damage.mp3", center, true)
            die(ctx, s, i)
            if s.hp == 0 then
                for _, other in ipairs(s.enemies) do ctx.destroy(other.entity) end
                for _, ball in ipairs(s.balls) do ctx.destroy(ball.entity) end
                s.enemies, s.balls = {}, {}
                return
            end
        end
    end
end

return {
    fields = {
        rat_hp = { type = "integer", default = 9, min = 1, max = 99 },
        wave_size = { type = "integer", default = 3, min = 1, max = 12 },
        turn_speed = { type = "number", default = 2.65, min = 0.1, max = 10 },
        ball_speed = { type = "number", default = 16, min = 1, max = 100 },
        ball_spin_rps = { type = "number", default = 5, min = 0, max = 30 }
    },
    state = { hp = 0, kills = 0, wave = 0, remaining = 0, delay = 1 },

    on_start = function(ctx, self)
        local s = self.state
        s.hp = self.fields.rat_hp
        s.enemies, s.balls = {}, {}
        show(ctx, self)
    end,

    on_update = function(ctx, self, dt)
        local s = self.state
        if s.hp <= 0 then return end
        local center = ctx.get_position(self.entity)
        if not s.enemies then
            -- Hot reload migrates scalar fields only. Restart the active wave.
            for _, tag in ipairs({ "Knuckles", "Steel ball" }) do
                for _, entity in ipairs(ctx.find_nearby(center, 100, tag)) do ctx.destroy(entity) end
            end
            s.enemies, s.balls = {}, {}
            s.remaining, s.delay = 0, 1
            s.wave = math.max(0, s.wave - 1)
        end
        for i = #s.enemies, 1, -1 do
            local enemy = s.enemies[i]
            enemy.pos = ctx.get_position(enemy.entity)
            if not enemy.pos then table.remove(s.enemies, i) end
        end
        -- A lethal hit wins a tie with an attack. Spawns become live after this callback.
        update_balls(ctx, self, dt)
        resolve_attacks(ctx, s, center)
        if s.hp > 0 then
            control_rat(ctx, self, center, dt)
            advance_wave(ctx, self, center, dt)
        end
        show(ctx, self)
    end
}
