-- Fixture for dead_not_before_branch (2026-12-02):
-- An inlined `return not x:busy()` inside a function whose control flow uses a
-- __renovice_state dispatcher leaves `NOT r_dst, r_src; JUMPIF r_dst` where r_dst is
-- dead at block exit in stock liveness. Without folding the dead NOT into the branch,
-- dispatcher liveness keeps the local live and cfg-identity N5 cannot fold it.
local function not_busy(a)
    return not a:busy()
end

local function run(a, mode)
    local log = {}
    local step = 0
    while true do
        step = step + 1
        if step > 4 then
            log[#log + 1] = "cap"
            break
        end
        if mode == 1 then
            if not_busy(a) then
                log[#log + 1] = "done1"
                return table.concat(log, ",")
            end
            log[#log + 1] = "wait1"
        elseif mode == 2 then
            if not_busy(a) then
                log[#log + 1] = "break2"
                break
            end
            log[#log + 1] = "wait2"
        else
            log[#log + 1] = "other"
            break
        end
    end
    log[#log + 1] = "after"
    return table.concat(log, ",")
end

local function mk(n)
    local c = 0
    return {
        busy = function()
            c = c + 1
            return c <= n
        end,
    }
end

print("M1", run(mk(2), 1))
print("M2", run(mk(1), 2))
print("M3", run(mk(0), 3))
