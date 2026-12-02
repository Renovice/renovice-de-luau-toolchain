-- Fixture for cmp_eval_rhs_first (2026-12-02):
-- In `if flag and item.v > limit then`, Luau evaluates item.v (GETFIELD) BEFORE
-- reading the upvalue `limit` (GETUPVAL) and emits JUMPIFNOTLT limit, val.
-- Under RENOVICE_SC_EXPR_FOLD=2, reversing it to `limit < item.v` emits GETUPVAL
-- before GETFIELD (LABEL GETFIELD -> GETUPVAL).
local limit = 5
local function set_limit(x) limit = x end

local function check(items, flag)
    local out = {}
    for i = 1, #items do
        local item = items[i]
        if flag and item.v > limit then
            out[#out + 1] = "gt:" .. tostring(i)
        else
            out[#out + 1] = "le:" .. tostring(i)
        end
    end
    return table.concat(out, ",")
end

set_limit(5)
local items = { { v = 3 }, { v = 5 }, { v = 8 } }
print("A", check(items, true))
print("B", check(items, false))
