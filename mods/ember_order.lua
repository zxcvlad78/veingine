-- Optional example mod. Loading it explicitly adds a new skill and an AI rule.
assert(rts.api_version == 1)
rts.skill {
    id = "ember_order:ember_nova",
    points = 1, mana = 22, cooldown = 14, range = 6, radius = 2,
    target = "enemy", requires = { "cinder" },
    effects = {
        { kind = "damage", amount = 18, duration = 0, condition = "always" },
        { kind = "damage", amount = 12, duration = 0, condition = "burning" },
        { kind = "burn", amount = 7, duration = 7, condition = "always" }
    }
}
-- A lightweight scripted opponent, using the same validated commands as the player.
rts.on_tick(function(tick)
    if tick == 0 then
        for _, u in ipairs(rts.units()) do
            if u.owner == 2 then
                rts.learn(u.owner, u.id, "cinder")
                rts.learn(u.owner, u.id, "ember_order:ember_nova")
            end
        end
    end
    if tick % 5 == 0 then
        local units = rts.units()
        for _, u in ipairs(units) do
            if u.alive and u.owner == 2 then
                for _, target in ipairs(units) do
                    if target.alive and target.owner ~= u.owner and
                       math.abs(target.x-u.x)+math.abs(target.z-u.z) <= 6 then
                        rts.cast(u.owner, u.id, "ember_order:ember_nova", target.x, target.z)
                        break
                    end
                end
            end
        end
    end
end)
