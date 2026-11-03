-- license:BSD-3-Clause
-- copyright-holders:reyco
-- MAME autoboot script (coco3h, run with -debug -debugger none): boots to BASIC,
-- then for each test program stops the CPU at an instruction boundary through
-- the debugger, quietens every interrupt source, zeroes RAM, loads the program,
-- sets the registers and traces it to its end address with the debugger's
-- `trace` command (registers + totalcycles before every instruction).
-- regen.py prepends `PROGS` and `OUTDIR` to this file.

local m = manager.machine
local dbg = m.debugger
local cpu = m.devices[":maincpu"]
local mem = cpu.spaces["program"]

local REGS = '%04X %02X %02X %02X %02X %04X %04X %04X %04X %02X %02X %04X %02X %d'
local ARGS = 'pc,a,b,e,f,x,y,u,s,dp,cc,v,md,totalcycles'
local TRACE_ACTION = '{tracelog "s ' .. REGS .. ' ",' .. ARGS .. '}'
local INITIAL = 'tracelog "S ' .. REGS .. '\\n",' .. ARGS

local log = io.open(OUTDIR .. "/runner.log", "w")
local gime_writes = {}
local gime_tap = mem:install_write_tap(0xFF90, 0xFF9F, "gime",
	function(offset, data, mask) gime_writes[offset] = data end)

local phase, idx, t0 = "boot", 0, 0

-- Accesses outside zeroed RAM while a program runs ($8000-$FDFF is BASIC/ROM,
-- $FF00-$FFEF is I/O): a flat test bus would not reproduce reads there.
local outside, taps = {}, {}
local function note(kind)
	return function(offset, data, mask)
		local key = string.format("%s %04X", kind, offset)
		outside[key] = (outside[key] or 0) + 1
	end
end
local function taps_on()
	outside = {}
	taps = {
		mem:install_read_tap(0x8000, 0xFDFF, "rd_hi", note("read")),
		mem:install_read_tap(0xFF00, 0xFFEF, "rd_io", note("read")),
		mem:install_write_tap(0x8000, 0xFDFF, "wr_hi", note("write")),
		mem:install_write_tap(0xFF00, 0xFFEF, "wr_io", note("write")),
	}
end
local function taps_off()
	for _, t in ipairs(taps) do t:remove() end
	taps = {}
end

local function bytes_of(hex)
	local out = {}
	for h in hex:gmatch("%x%x") do out[#out + 1] = tonumber(h, 16) end
	return out
end

-- Every interrupt source off: PIA0/PIA1 CA1/CB1 enables (control bit 0) and
-- their flags (data reads), GIME IRQ/FIRQ enables (writing 0 also drops the
-- lines), FD-502 DSKREG (DDEN gates INTRQ onto NMI) and WD1793 INTRQ (status read).
local function quiet_hw()
	for _, cr in ipairs({0xFF01, 0xFF03, 0xFF21, 0xFF23}) do
		mem:write_u8(cr, mem:read_u8(cr) & 0xFE)
	end
	for _, d in ipairs({0xFF00, 0xFF02, 0xFF20, 0xFF22}) do mem:read_u8(d) end
	mem:write_u8(0xFF92, 0)
	mem:write_u8(0xFF93, 0)
	mem:write_u8(0xFF40, 0)
	mem:read_u8(0xFF48)
end

local function start(p)
	quiet_hw()
	for a = 0x0000, 0x7FFF do mem:write_u8(a, 0) end
	for a = 0xFE00, 0xFEFF do mem:write_u8(a, 0) end
	local bad = 0
	for _, blk in ipairs(p.mem) do
		local bs = bytes_of(blk[2])
		for i, b in ipairs(bs) do
			local a = blk[1] + i - 1
			if a < 0xFF00 then mem:write_u8(a, b) end
			if mem:read_u8(a) ~= b then bad = bad + 1 end
		end
	end
	log:write(string.format("%s: load mismatches %d\n", p.name, bad))
	for k, v in pairs(p.regs) do cpu.state[k:upper()].value = v end
	dbg:command('trace ' .. OUTDIR .. '/' .. p.name .. '.trace,maincpu,noloop,' .. TRACE_ACTION)
	dbg:command(INITIAL)
	dbg:command(string.format('bpset %X', p.endpc))
	t0 = m.time:as_double()
	p.bad = bad
	taps_on()
	dbg:command('go')
end

local function finish(p, status)
	taps_off()
	dbg:command('trace off')
	dbg:command('bpclear')
	local f = io.open(OUTDIR .. '/' .. p.name .. '.meta', 'w')
	f:write('status ' .. status .. '\n')
	for k, n in pairs(outside) do f:write(string.format('outside %s %d\n', k, n)) end
	f:write('loadmismatch ' .. p.bad .. '\n')
	for _, c in ipairs(p.checks) do
		local t = {}
		for a = c[1], c[1] + c[2] - 1 do t[#t + 1] = string.format('%02X', mem:read_u8(a)) end
		f:write(string.format('final %04X %s\n', c[1], table.concat(t)))
	end
	f:close()
	log:write(string.format("%s: %s\n", p.name, status))
	log:flush()
end

emu.register_periodic(function()
	if phase == "boot" then
		if m.time:as_double() > 3.0 then
			phase = "wait"
			dbg:command("bpset A7D5")       -- BASIC's keyboard wait loop
		end
	elseif phase == "wait" then
		if dbg.execution_state == "stop" then
			gime_tap:remove()
			for k, v in pairs(gime_writes) do log:write(string.format("boot GIME write %04X=%02X\n", k, v)) end
			dbg:command("bpclear")
			idx = 1
			phase = "run"
			start(PROGS[idx])
		end
	elseif phase == "run" then
		local p = PROGS[idx]
		if dbg.execution_state == "stop" then
			local pc = cpu.state["PC"].value
			finish(p, pc == p.endpc and "ok" or string.format("stopped-at-%04X", pc))
			idx = idx + 1
			if idx > #PROGS then
				log:write("done\n")
				log:close()
				m:exit()
			else
				start(PROGS[idx])
			end
		elseif m.time:as_double() - t0 > 2.0 then
			dbg.execution_state = "stop"        -- runaway: recorded as stopped-at
		end
	end
end)

dbg.execution_state = "run"
