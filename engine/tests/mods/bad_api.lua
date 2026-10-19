-- vb.cmd refuses anything off the allow-list; a bad argument stops the mod with a clear message
print(vb.cmd("/restart"))
print(vb.cmd("/mod stop"))
print(vb.cmd("/where"))
vb.player.tp("not a number")
