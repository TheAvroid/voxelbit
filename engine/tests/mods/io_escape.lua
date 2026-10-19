-- must FAIL: no io, os, require, load, dofile in the sandbox
print("io", io, "os", os, "require", require, "load", load, "dofile", dofile, "dump", string.dump)
local f = io.open("C:/x.txt", "w")
