-- a pit in front of you, one bite every half second, each a little deeper
local n = 0
vb.every(0.5, function()
  if n >= 6 then return end
  n = n + 1
  local x, _, z = vb.player.pos()
  local dx, _, dz = vb.player.look()
  local l = math.max(1e-4, math.sqrt(dx * dx + dz * dz))
  local px, pz = x + 2.5 * dx / l, z + 2.5 * dz / l
  local top = vb.ground(px, pz)
  print("dig", n, "ground", top, "took", vb.dig(px, top - 0.05 - 0.15 * (n - 1), pz, 3))
end)
