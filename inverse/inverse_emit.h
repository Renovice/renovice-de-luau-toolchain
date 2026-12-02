// inverse_emit.h -- compiler-inverse renderer, milestone 2 (2026-11-08). Opt-in: RENOVICE_INVERSE_EMIT=1.
//
// Walks the prototype in LAYOUT order with the inverse_scan.h grammar (loops by back edge, for by
// prep/latch pair, if by its skip target, break/continue by threaded landing) and prints statements
// with the certified Emitter primitives only: emit_block (straight-line statements), cond_of
// (conditions incl. merged short-circuit chains) and for_header. Any construct the grammar cannot
// explain fails the whole prototype closed; emit_function then falls back to the production paths.
#pragma once
#include <cctype>
#include <functional>
#include <map>
#include <tuple>
#include <set>
#include <string>
#include <vector>

namespace inv {

struct EmitCtx {
    int exit = -1;     // JUMP landing here = break
    int cont = -1;     // JUMP landing here = continue
    int latch = -1;    // the loop's own back-edge instruction: emits nothing
    int escape = -1;   // break that skips the normal exhaustion assignment
    std::string escape_selector;
};

class Walker {
public:
    explicit Walker(em::Emitter& e) : E(e), ip(*e.ip), g(*e.g), n((int)e.ip->code.size()) {
        node_at.assign((size_t)n, -1);
        for (size_t b = 0; b < g.n.size(); ++b) {
            const st::Node& nd = g.n[b];
            if (!nd.reach || nd.first < 0 || nd.first >= n) continue;
            if (node_at[(size_t)nd.first] >= 0) { ok = false; why = "DUP_NODE"; }
            node_at[(size_t)nd.first] = (int)b;
        }
    }
    bool run(int depth) {
        if (!ok) return false;
        EmitCtx none;
        return seq(0, n, none, depth, -1) && !E.bad;
    }
    std::string why;
    int at = -1;

private:
    em::Emitter& E;
    const ir::IProto& ip;
    const st::Graph& g;
    const int n;
    std::vector<int> node_at;
    std::set<int> silent;      // else-skipping JUMPs: part of the if, not statements
    const bool allow_next_jump = !std::getenv("RENOVICE_INVERSE_NO_NEXT_JUMP");
    bool ok = true;
    lv::Analysis LA;
    bool la_ready = false;

    // register `r` is read on entry to the node starting at pc (bytecode liveness)
    bool live_at(int pc, int r) {
        if (!la_ready) { LA = lv::analyze(ip, g); la_ready = true; }
        if (!LA.known || !LA.converged) return true;
        if (pc < 0 || pc >= n) return false;
        const int b = node_at[(size_t)pc];
        if (b < 0 || b >= (int)LA.live_in.size()) return true;
        return LA.live_in[(size_t)b].count(r) != 0;
    }
    bool defines(int first, int last, int r) const {
        for (int q = first; q < last; ++q) {
            std::set<int> u, d;
            if (!lv::register_effects(ip, I(q), u, d)) return true;
            if (d.count(r)) return true;
        }
        return false;
    }

    bool fail(const char* w, int pc) { why = w; at = pc; return false; }
    const ir::IInsn& I(int pc) const { return ip.code[(size_t)pc]; }
    static bool uncond(const ir::IInsn& in) { return in.name == "JUMP" || in.name == "JUMPBACK"; }
    static bool forgprep(const ir::IInsn& in) { return in.name.rfind("FORGPREP", 0) == 0; }
    bool lands(int t, int e) const {
        for (int step = 0; step < 16 && e >= 0 && e < n; ++step) {
            if (e == t) return true;
            if (!uncond(I(e))) return false;
            e = I(e).target;
        }
        return e == t && t >= 0;
    }
    bool continues(int target, const EmitCtx& ctx) const {
        return lands(target, ctx.cont) ||
            (target == ctx.latch && target >= 0 && target < n && I(target).name == "JUMPBACK"
             && I(target).target == ctx.cont);
    }
    bool leaves_loop(int target, const EmitCtx& ctx) const {
        return (target == ctx.escape && ctx.escape >= 0)
            || lands(target, ctx.exit) || continues(target, ctx);
    }
    std::string ind(int d) const { return std::string((size_t)d * 2, ' '); }

    // statements covering exactly [pc, end)
    bool seq(int pc, int end, const EmitCtx& ctx, int depth, int no_loop_at, int fol = -1,
             std::map<int, int>* pending_locals = nullptr) {
        while (pc < end) {
            const int b = node_at[(size_t)pc];
            if (b < 0) {
                // unreachable code the graph dropped: skip to the next reachable node
                int q = pc + 1;
                while (q < end && node_at[(size_t)q] < 0) ++q;
                bool reachable_inside = false;
                for (size_t k = 0; k < g.n.size(); ++k)
                    if (g.n[k].reach && g.n[k].first < pc && g.n[k].last >= pc) reachable_inside = true;
                if (reachable_inside) return fail("MID_NODE", pc);
                pc = q;
                continue;
            }
            if (pending_locals && !pending_locals->empty()) {
                const st::Node& nd = g.n[(size_t)b];
                const bool is_exit_guard = nd.is_branch && !uncond(I(nd.last))
                    && nd.succ_true >= 0 && nd.succ_false >= 0
                    && (leaves_loop(g.n[(size_t)nd.succ_true].first, ctx)
                        || leaves_loop(g.n[(size_t)nd.succ_false].first, ctx));
                std::vector<int> emit_now;
                for (const auto& kv : *pending_locals) {
                    if (!is_exit_guard || nd.last >= kv.second)
                        emit_now.push_back(kv.first);
                }
                if (!emit_now.empty()) {
                    E.out += ind(depth) + "local ";
                    for (size_t idx = 0; idx < emit_now.size(); ++idx) {
                        if (idx) E.out += ", ";
                        E.out += E.R(emit_now[idx]);
                        pending_locals->erase(emit_now[idx]);
                    }
                    E.out += "\n";
                }
            }
            const int next = stmt(b, end, ctx, depth, pc == no_loop_at, fol);
            if (next < 0) return false;
            if (next > end) return fail("PAST_END", pc);
            pc = next;
        }
        return pc == end || fail("OVERRUN", pc);
    }

    // `if cond then break/continue end` / plain jump statements
    bool jump_stmt(int target, const EmitCtx& ctx, int depth, int pc, const std::string& cond) {
        if (target == ctx.escape && ctx.escape >= 0) {
            std::string statements = ctx.escape_selector.empty()
                ? std::string("break")
                : (ctx.escape_selector + " = 1; break");
            if (!cond.empty()) statements = "if " + cond + " then " + statements + " end";
            E.out += ind(depth) + statements + "\n";
            return true;
        }
        const char* word = nullptr;
        if (lands(target, ctx.exit)) word = "break";
        else if (continues(target, ctx)) word = "continue";
        if (!word) return fail("STRAY_JUMP", pc);
        if (cond.empty()) E.out += ind(depth) + word + "\n";
        else E.out += ind(depth) + "if " + cond + " then " + word + " end\n";
        return true;
    }

    int after_loop(int first, int latch, int end, const EmitCtx& parent, int depth) {
        const int next = latch + 1;
        if (!std::getenv("RENOVICE_INVERSE_LOOP_EXIT_RELAY") || next >= end
            || node_at[(size_t)next] >= 0 || I(next).name != "JUMP") return next;
        const int target = I(next).target;
        if (!leaves_loop(target, parent)) return next;
        // Branch threading can bypass the relay in stock. The rendered inner
        // break reaches its lexical successor, which still owes the outer transfer.
        const bool threaded = std::any_of(ip.code.begin() + first, ip.code.begin() + latch,
            [&](const ir::IInsn& in) { return in.branch && in.target == target; });
        if (!threaded) return next;
        return jump_stmt(target, parent, depth, next, "") ? next + 1 : -1;
    }

    int stmt(int b, int end, const EmitCtx& ctx, int depth, bool no_loop, int fol) {
        const st::Node& nd = g.n[(size_t)b];
        const int first = nd.first;
        // loop headed here: the last back edge into this node inside [first, end)
        if (!no_loop) {
            int L = -1;
            for (int p : nd.preds) {
                if (p < 0 || p >= (int)g.n.size() || !g.n[(size_t)p].reach) continue;
                const st::Node& pn = g.n[(size_t)p];
                if (pn.first < first || pn.last >= end) continue;
                const ir::IInsn& t = I(pn.last);
                if (t.name == "FORNLOOP" || t.name == "FORGLOOP") continue;
                if (!t.branch || t.target != first) continue;
                if (L < 0 || pn.last > g.n[(size_t)L].last) L = p;
            }
            if (L >= 0) {
                const int j = g.n[(size_t)L].last;
                EmitCtx in; in.exit = j + 1; in.cont = first; in.latch = j;
                if (uncond(I(j))) {
                    E.out += ind(depth) + "while true do\n";
                    // Loop-scoped captured locals: a non-return CLOSEUPVALS inside the loop
                    // closes locals declared in this loop scope. Defer their `local` declaration
                    // past leading `while`-condition exit guards so early breaks do not emit
                    // spurious CLOSEUPVALS, while preserving stock's per-iteration CLOSEUPVALS.
                    std::map<int, int> scoped_first_def;
                    if (!std::getenv("RENOVICE_NO_INVERSE_LOOP_SCOPED_CAPTURES")) {
                        int loop_close = -1;
                        for (int q = std::max(first, j - 4); q <= j; ++q) {
                            if (I(q).name == "CLOSEUPVALS" && q + 1 <= j && I(q + 1).name != "RETURN") {
                                if (loop_close < 0 || I(q).A < loop_close) loop_close = I(q).A;
                            }
                        }
                        if (loop_close >= 0) {
                            int inner_close = -1;
                            for (int q = first; q < std::max(first, j - 4); ++q) {
                                if (I(q).name == "CLOSEUPVALS" && q + 1 <= j && I(q + 1).name != "RETURN"
                                    && I(q).A > loop_close) {
                                    if (inner_close < 0 || I(q).A < inner_close) inner_close = I(q).A;
                                }
                            }
                            for (int q = first; q <= j; ++q) {
                                if (I(q).name == "CAPTURE" && I(q).A == 1 && I(q).B >= loop_close
                                    && (inner_close < 0 || I(q).B < inner_close)) {
                                    const int r = I(q).B;
                                    if (!live_at(first, r) && !live_at(j + 1, r) && !scoped_first_def.count(r)) {
                                        int fdef = q;
                                        for (int d = first; d < q; ++d) {
                                            std::set<int> u, df;
                                            if (lv::register_effects(ip, I(d), u, df) && df.count(r)) {
                                                fdef = d;
                                                break;
                                            }
                                        }
                                        scoped_first_def[r] = fdef;
                                    }
                                }
                            }
                        }
                    }
                    if (!seq(first, j + 1, in, depth + 1, first, first,
                             scoped_first_def.empty() ? nullptr : &scoped_first_def)) return -1;
                    E.out += ind(depth) + "end\n";
                    return after_loop(first, j, end, ctx, depth);
                }
                // repeat ... until: the latch's taken branch returns to the head
                const st::Node& ln = g.n[(size_t)L];
                if (ln.succ_true < 0 || g.n[(size_t)ln.succ_true].first != first)
                    return fail("REPEAT_POLARITY", j), -1;
                E.out += ind(depth) + "repeat\n";
                if (!seq(first, j + 1, in, depth + 1, first, first)) return -1;
                E.out += ind(depth) + "until " + E.cond_of(L, true) + "\n";
                return after_loop(first, j, end, ctx, depth);
            }
        }
        const int last = nd.last;
        const ir::IInsn& term = I(last);
        // for-loops: header first so the frame MOVEs are folded out of the prep block
        if (term.name == "FORNPREP" || forgprep(term)) {
            int latch = -1;
            if (term.name == "FORNPREP") {
                for (int q = last + 1; q < end; ++q)
                    if (I(q).name == "FORNLOOP" && I(q).target == last + 1 && I(q).A == term.A) { latch = q; break; }
                // the skip may land on a different but identical `return` (the compiler merges
                // jumps to equal RETURNs): same landing semantics as falling out of the loop
                auto same_return = [&](int a, int b2) {
                    if (a < 0 || b2 < 0 || a >= n || b2 >= n) return false;
                    const ir::IInsn& x = I(a); const ir::IInsn& y = I(b2);
                    return x.name == "RETURN" && y.name == "RETURN" && x.A == y.A && x.B == y.B && x.B == 1
                        && !std::getenv("RENOVICE_INVERSE_NO_RETURN_MERGE");
                };
                if (latch < 0 || !(lands(term.target, latch + 1) || same_return(term.target, latch + 1)))
                    return fail("FORN_SHAPE", last), -1;
            } else {
                latch = term.target;
                if (latch <= last || latch >= end || I(latch).name != "FORGLOOP" || I(latch).target == latch + 1)
                    return fail("FORG_SHAPE", last), -1;
            }
            std::string hdr;
            if (!E.for_header(b, hdr)) return fail("FOR_HEADER", last), -1;
            const auto mv = E.for_move_candidates.find(b);
            if (mv != E.for_move_candidates.end()) E.suppress_insns.insert(mv->second.begin(), mv->second.end());
            E.emit_block(b, depth);
            EmitCtx in; in.exit = latch + 1; in.cont = latch; in.latch = latch;
            // The early exit of an inlined search can skip the default exhaustion assignment
            // (LOADB, LOADN, LOADNIL, LOADK, or a short straight-line default block before the join).
            // Keep both assignments at their original points and guard exhaustion
            // with a dispatch-only local, as in the main loop-escape renderer.
            if (std::getenv("RENOVICE_INVERSE_EXHAUSTION_BOOL") && latch + 2 <= end
                && node_at[(size_t)(latch + 1)] >= 0) {
                int cand_esc = -1;
                const auto& ex0 = I(latch + 1);
                const bool one_const = (ex0.name == "LOADB" && ex0.C == 0)
                    || ex0.name == "LOADN" || ex0.name == "LOADNIL" || ex0.name == "LOADK";
                if (one_const && (latch + 2 == end || node_at[(size_t)(latch + 2)] >= 0)) {
                    for (int q = last + 1; q < latch; ++q) {
                        if (I(q).name == "JUMP" && I(q).target == latch + 2) {
                            cand_esc = latch + 2;
                            break;
                        }
                    }
                }
                if (cand_esc < 0) {
                    // Multi-instruction straight-line exhaustion block [latch + 1, T) (e.g. KuvaPath p52).
                    std::set<int> targets;
                    for (int q = last + 1; q < latch; ++q) {
                        if (I(q).name == "JUMP" && I(q).target > latch + 1 && I(q).target <= end)
                            targets.insert(I(q).target);
                    }
                    if (targets.size() == 1) {
                        const int T = *targets.begin();
                        if (T - (latch + 1) <= 8 && (T == end || node_at[(size_t)T] >= 0)) {
                            bool ok = true;
                            for (int p2 = latch + 1; p2 < T; ++p2) {
                                const auto& ins = I(p2);
                                if (ins.name == "JUMP" || ins.name == "JUMPBACK" || ins.name == "RETURN"
                                    || ins.name == "FORNPREP" || ins.name == "FORGPREP"
                                    || ins.name == "FORNLOOP" || ins.name == "FORGLOOP") {
                                    ok = false; break;
                                }
                                if (p2 > latch + 1 && node_at[(size_t)p2] >= 0) {
                                    const auto& pn = g.n[(size_t)node_at[(size_t)p2]];
                                    for (int pr : pn.preds) {
                                        const int pfirst = g.n[(size_t)pr].first;
                                        if (pfirst < latch + 1 || pfirst >= T) { ok = false; break; }
                                    }
                                    if (!ok) break;
                                }
                            }
                            if (ok) cand_esc = T;
                        }
                    }
                }
                bool hoist_const_escape = false;
                if (cand_esc == latch + 2 && one_const && !std::getenv("RENOVICE_NO_INVERSE_HOIST_EXHAUSTION_CONST")) {
                    const int R = ex0.A;
                    bool dead_flag_test = false;
                    if (cand_esc < n) {
                        const ir::IInsn& xt = I(cand_esc);
                        if ((xt.name == "JUMPIF" || xt.name == "JUMPIFNOT" || xt.name == "JUMPXEQKB")
                            && xt.A == R && !live_at(cand_esc + 1, R) && !live_at(xt.target, R))
                            dead_flag_test = true;
                    }
                    bool safe_hoist = dead_flag_test && !live_at(last + 1, R);
                    for (int q = last + 1; q < latch && safe_hoist; ++q) {
                        std::set<int> u, d;
                        if (!lv::register_effects(ip, I(q), u, d)) { safe_hoist = false; break; }
                        if (u.count(R)) { safe_hoist = false; break; }
                        if (d.count(R)) {
                            // Only safe if every write to R inside the loop is immediately
                            // followed by an unconditional escape jump to cand_esc.
                            if (!(q + 1 < latch && I(q + 1).name == "JUMP" && I(q + 1).target == cand_esc))
                                safe_hoist = false;
                        }
                    }
                    if (safe_hoist && node_at[(size_t)(latch + 1)] >= 0
                        && g.n[(size_t)node_at[(size_t)(latch + 1)]].first == latch + 1
                        && g.n[(size_t)node_at[(size_t)(latch + 1)]].last == latch + 1) {
                        hoist_const_escape = true;
                    }
                }
                if (cand_esc >= 0) {
                    in.escape = cand_esc;
                    if (hoist_const_escape) {
                        E.emit_block(node_at[(size_t)(latch + 1)], depth);
                    } else {
                        in.escape_selector = "__renovice_state_" + std::to_string(last);
                        E.out += ind(depth) + "local " + in.escape_selector + " = 0\n";
                    }
                }
            }
            E.out += ind(depth) + hdr + "\n";
            if (term.name == "FORNPREP") {
                if (!seq(last + 1, latch + 1, in, depth + 1, -1, latch)) return -1;
            } else {
                if (!seq(last + 1, latch, in, depth + 1, -1, latch)) return -1;
                if (node_at[(size_t)latch] < 0) return fail("FORG_LATCH_NODE", latch), -1;
                const st::Node& ln = g.n[(size_t)node_at[(size_t)latch]];
                if (ln.first != latch || ln.last != latch) return fail("FORG_LATCH_BLOCK", latch), -1;
            }
            E.out += ind(depth) + "end\n";
            if (in.escape >= 0) {
                if (!in.escape_selector.empty()) {
                    E.out += ind(depth) + "if " + in.escape_selector + " == 0 then\n";
                    if (!seq(in.exit, in.escape, ctx, depth + 1, -1)) return -1;
                    E.out += ind(depth) + "end\n";
                }
                return in.escape;
            }
            return after_loop(last + 1, latch, end, ctx, depth);
        }
        if (term.name == "FORNLOOP" || term.name == "FORGLOOP") {
            if (last != ctx.latch) return fail("STRAY_LOOP_OP", last), -1;
            E.emit_block(b, depth);
            return last + 1;
        }
        if (term.name == "LOADB" && term.C != 0 && !silent.count(last)) return fail("STRAY_LOADB_SKIP", last), -1;
        const size_t blk_mark = E.out.size();
        E.emit_block(b, depth);
        if (nd.is_return || term.name == "RETURN") return last + 1;
        if (std::getenv("RENOVICE_INVERSE_DEAD_TAIL_FALLTHROUGH") && nd.is_branch
            && nd.succ_true >= 0 && nd.succ_true == nd.succ_false
            && g.n[(size_t)nd.succ_true].first == last + 1) {
            // The block emitter already retains this evaluation when both
            // successors meet. Do not emit a second copy in if_rest.
            const std::string test = ind(depth) + "if " + E.cond_of(b, true) + " then end\n";
            if (E.out.size() - blk_mark >= test.size()
                && E.out.compare(E.out.size() - test.size(), test.size(), test) == 0)
                return last + 1;
        }
        if (nd.is_branch && !uncond(term)) {
            const int r = cond_value_stmt(b, end, depth, blk_mark);
            if (r >= 0) return r;
        }
        if (uncond(term)) {
            // A jump to the next instruction has the same successor as fallthrough.
            if (last == ctx.latch || silent.count(last)
                || (allow_next_jump && term.name == "JUMP" && term.target == last + 1))
                return last + 1;
            // A break can jump over an unreachable for latch. Emitting it as
            // fallthrough would make the compiler's new latch reachable.
            if (leaves_loop(term.target, ctx))
                return jump_stmt(term.target, ctx, depth, last, "") ? last + 1 : -1;
            // A branch arm can end in a compiler-threaded jump to its
            // inherited continuation followed by unreachable return/break relays.
            if (std::getenv("RENOVICE_INVERSE_DEAD_TAIL_FALLTHROUGH") && term.name == "JUMP"
                && term.target >= end && fol >= 0 && lands(term.target, fol)) {
                bool reachable_suffix = false;
                for (const st::Node& node : g.n)
                    if (node.reach && node.first < end && node.last > last) reachable_suffix = true;
                if (!reachable_suffix) return end;
            }
            // The final jump of a rendered region may skip a forwarding
            // instruction at its lexical successor.
            if (std::getenv("RENOVICE_INVERSE_TAIL_FALLTHROUGH") && term.name == "JUMP"
                && last + 1 == end && term.target >= end && lands(term.target, fol))
                return end;
            // a jump over unreachable code only (the inline rewrite's padding) is a fall-through
            if (term.target > last + 1 && term.target <= end) {
                bool dead = true;
                for (int q = last + 1; q < term.target && dead; ++q) {
                    if (node_at[(size_t)q] >= 0) dead = false;
                    for (size_t k = 0; k < g.n.size() && dead; ++k)
                        if (g.n[k].reach && g.n[k].first <= q && g.n[k].last >= q) dead = false;
                }
                if (dead) return last + 1;
            }
            return jump_stmt(term.target, ctx, depth, last, "") ? last + 1 : -1;
        }
        if (!nd.is_branch || nd.succ_true < 0 || nd.succ_false < 0) return last + 1;   // fall-through
        if (last == ctx.latch) return fail("COND_LATCH", last), -1;
        const int tpc = g.n[(size_t)nd.succ_true].first, fpc = g.n[(size_t)nd.succ_false].first;
        const int S = last + 1;
        // A re-inlined call can be the second arm of a short-circuit return.
        // Its result assignment is private to the final test.
        if (std::getenv("RENOVICE_INLINE_RETURN_GUARD") && term.name == "JUMPIF"
            && S + 5 <= end && tpc == S + 4 && fpc == S) {
            const auto& callee = I(S);
            const auto& call = I(S + 1);
            const auto& copy = I(S + 2);
            const auto& test = I(S + 3);
            const auto& ret = I(S + 4);
            const int right = node_at[(size_t)S], returning = node_at[(size_t)S + 4];
            if (callee.name == "GETGLOBAL" && callee.note.rfind("__renovice_proto_", 0) == 0
                && call.name == "CALL" && call.A == callee.A && call.B == 1 && call.C == 2
                && copy.name == "MOVE" && copy.B == call.A
                && test.name == "JUMPIFNOT" && test.A == copy.A && test.target == S + 5
                && ret.name == "RETURN" && ret.B == 1
                && right >= 0 && g.n[(size_t)right].last == S + 3
                && g.n[(size_t)right].preds == std::vector<int>{b}
                && returning >= 0 && g.n[(size_t)returning].preds.size() == 2
                && !live_at(S + 5, copy.A) && !live_at(S + 5, call.A)) {
                E.out += ind(depth) + "if " + E.cond_of(b, false) + " or " + callee.note
                    + "() then return end\n";
                return S + 5;
            }
        }
        // A shared bare or single-constant return can be expressed at the earlier guard.
        if (std::getenv("RENOVICE_INVERSE_SHARED_RETURN_GUARD")
            && fpc == S && tpc > S && tpc < end && (ctx.latch < 0 || tpc < ctx.latch)) {
            const st::Node& target = g.n[(size_t)nd.succ_true];
            const auto& ret = I(tpc);
            if (target.first == target.last && target.preds.size() > 1
                && ret.name == "RETURN" && ret.B == 1) {
                E.out += ind(depth) + "if " + E.cond_of(b, false) + " then return end\n";
                return S;
            }
            if (target.first == tpc && target.last == tpc + 1 && target.preds.size() > 1
                && tpc + 1 < end) {
                const auto& ret2 = I(tpc + 1);
                if (ret2.name == "RETURN" && ret2.B == 2 && ret2.A == ret.A) {
                    std::string val;
                    if (ret.name == "LOADNIL") val = "nil";
                    else if (ret.name == "LOADB" && ret.C == 0) val = ret.B ? "true" : "false";
                    else if (ret.name == "LOADN") val = std::to_string((int16_t)ret.Bx);
                    else if (ret.name == "LOADK" && (int)ret.Bx < (int)ip.consts.size())
                        val = ir::value_text(ip.consts[(size_t)ret.Bx]);
                    if (!val.empty()) {
                        E.out += ind(depth) + "if " + E.cond_of(b, false) + " then return " + val + " end\n";
                        return S;
                    }
                }
            }
        }
        // A conditional can skip a private relay to the second arm. Parse
        // the first real arm first to preserve the compiler's prototype order.
        if (std::getenv("RENOVICE_INVERSE_RELAY_IF") && S < end && I(S).name == "JUMP") {
            const int second = I(S).target;
            const int relay = node_at[(size_t)S];
            const bool taken = tpc == S + 1 && (fpc == S || fpc == second);
            const bool fallen = fpc == S + 1 && (tpc == S || tpc == second);
            if (second > S + 1 && second < end && (taken || fallen)
                && (relay < 0 || (g.n[(size_t)relay].last == S
                    && std::all_of(g.n[(size_t)relay].preds.begin(), g.n[(size_t)relay].preds.end(),
                                   [&](int pred) { return pred == b; })))) {
                const size_t mark = E.out.size();
                const std::set<int> saved = silent;
                const int next = if_rest(S + 1, second, E.cond_of(b, !taken),
                                         end, ctx, depth, fol, E.cond_of(b, taken));
                if (next >= 0) return next;
                E.out.resize(mark);
                silent = saved;
            }
        }
        int T; bool then_is_taken;
        if (fpc == S) { T = tpc; then_is_taken = false; }
        else if (tpc == S) { T = fpc; then_is_taken = true; }
        else {
            // Threaded relay to a loop break/continue: `CMPK_S ~="{" -> S+1; JUMP -> loop_exit`
            // where structur threaded succ_false through the private JUMP at S.
            if (S < end && I(S).name == "JUMP") {
                const int relay = node_at[(size_t)S];
                const bool private_relay = relay < 0 || (g.n[(size_t)relay].last == S
                    && std::all_of(g.n[(size_t)relay].preds.begin(), g.n[(size_t)relay].preds.end(),
                                   [&](int pred) { return pred == b; }));
                if (private_relay) {
                    if (tpc == S + 1 && fpc == I(S).target && leaves_loop(fpc, ctx)) {
                        silent.insert(S);
                        return jump_stmt(fpc, ctx, depth, last, E.cond_of(b, true)) ? S + 1 : -1;
                    }
                    if (fpc == S + 1 && tpc == I(S).target && leaves_loop(tpc, ctx)) {
                        silent.insert(S);
                        return jump_stmt(tpc, ctx, depth, last, E.cond_of(b, false)) ? S + 1 : -1;
                    }
                }
            }
            return fail("NO_FALLTHROUGH", last), -1;
        }
        // the skip target T: break / continue guard, or the end of the then-block
        if (leaves_loop(T, ctx))
            return jump_stmt(T, ctx, depth, last, E.cond_of(b, then_is_taken)) ? S : -1;
        const size_t mark = E.out.size();
        const std::set<int> silent_mark = silent;
        // A short-circuit operand can compute an if-expression before
        // its final comparison. Use the existing expression parser to
        // recover that private operand while preserving evaluation order.
        if (std::getenv("RENOVICE_INVERSE_GUARD_PRELUDE") && S + 3 < T && T < end && T - S <= 24) {
            const int tail = T - 1;
            const ir::IInsn& test = I(tail);
            const int skip = test.target;
            if (test.branch && !uncond(test) && skip > T && skip <= end) {
                bool diamond = false, private_operand = true;
                std::set<int> written;
                for (int q = S; q < tail && private_operand; ++q) {
                    if (I(q).name == "JUMP" && I(q).target == tail) diamond = true;
                    const int node = node_at[(size_t)q];
                    if (node >= 0) for (int pred : g.n[(size_t)node].preds) {
                        const int entry = g.n[(size_t)pred].first;
                        if ((entry < S || entry >= T) && !(pred == b && q == S)) private_operand = false;
                    }
                    std::set<int> uses, defs;
                    if (!lv::register_effects(ip, I(q), uses, defs)) private_operand = false;
                    written.insert(defs.begin(), defs.end());
                }
                for (int reg : written)
                    if (live_at(T, reg) || live_at(skip, reg)) private_operand = false;
                if (diamond && private_operand && !written.empty()) {
                    ex::CtorParser parser(ip);
                    if (const auto operand = parser.parse_guard(S, tail, *written.begin() - 1)) {
                        const std::string cond = "(" + E.cond_of(b, then_is_taken) + " or "
                            + ex::render(operand) + ")";
                        const int next = if_rest(T, skip, cond, end, ctx, depth, fol);
                        if (next >= 0) return next;
                        E.out.resize(mark);
                        silent = silent_mark;
                    }
                }
            }
        }
        const int r = if_rest(S, T, E.cond_of(b, !then_is_taken), end, ctx, depth, fol, E.cond_of(b, then_is_taken));
        if (r >= 0) return r;
        // SAME-REGISTER THREADING: a JUMPIF/JUMPIFNOT r landing on a later test of r has a known
        // outcome there, so the compiler sends it straight to that test's destination
        // (`r = a or b; if r then` -> the first test skips the second). Retry with the skip
        // ending at that later test.
        if ((term.name == "JUMPIF" || term.name == "JUMPIFNOT") && !then_is_taken) {
            const bool truthy = term.name == "JUMPIF";
            for (int e = S + 1; e < end && e < T; ++e) {
                const ir::IInsn& x = I(e);
                if ((x.name != "JUMPIF" && x.name != "JUMPIFNOT") || x.A != term.A || node_at[(size_t)e] < 0) continue;
                const int dest = (x.name == "JUMPIF") == truthy ? x.target : e + 1;
                if (dest != T) continue;
                E.out.resize(mark);
                silent = silent_mark;
                const int r3 = if_rest(S, e, E.cond_of(b, !then_is_taken), end, ctx, depth, fol);
                if (r3 >= 0) return r3;
            }
        }
        // CONDITION CHAIN: `a or b`, `a and (b or c)` ... whose later tests carry setup code
        // (calls, loads) and therefore were not merged into one graph node.
        const std::string why0 = why; const int at0 = at;
        std::vector<int> nodes{b};
        for (int k = 2; k <= 48; ++k) {
            const int np = g.n[(size_t)nodes.back()].last + 1;
            if (np >= end) break;
            const int nb = node_at[(size_t)np];
            if (nb < 0) break;
            const st::Node& c = g.n[(size_t)nb];
            if (!c.is_branch || c.succ_true < 0 || c.succ_false < 0 || !c.chain.empty() || c.branch_predicate)
                break;
            const ir::IInsn& ct = I(c.last);
            if (uncond(ct) || ct.name.rfind("FOR", 0) == 0 || ct.name == "LOADB" || ct.target <= c.last) break;
            bool clean = true;
            for (int q = c.first; q < c.last; ++q) if (I(q).branch || I(q).name == "RETURN") clean = false;
            if (!clean) break;
            nodes.push_back(nb);
            E.out.resize(mark);
            silent = silent_mark;
            const int r2 = chain_if(nodes, end, ctx, depth, fol);
            if (r2 >= 0) return r2;
        }
        // SHORT-CIRCUIT OUTER-SKIP GUARD: `if A or B then body end` where `B` is a
        // multi-statement / materialized-boolean prelude `[S, T)` whose failure exits
        // jump past `T` to `skip` (`T < skip <= end`), while `A` jumps directly to `T`.
        // Lower via a dispatch-only `__renovice_state_*` local inside `repeat ... until true`
        // so `B` runs once without duplicating calls and `if_rest(T, skip, ...)` owns the body.
        if (!std::getenv("RENOVICE_NO_INVERSE_OUTER_SKIP_GUARD") && S < T && T < end) {
            const ir::IInsn& tail = I(T - 1);
            int skip = tail.target;
            auto at_end = [&](int t) { return lands(t, end) || (fol >= 0 && lands(t, fol)); };
            if (tail.branch && !uncond(tail) && tail.name.rfind("FOR", 0) != 0 && tail.name != "LOADB") {
                if (skip > end && at_end(skip)) skip = end;
                if (skip > T && skip <= end) {
                    bool shadows_loop = false;
                    for (int q = S; q < T; ++q) {
                        const ir::IInsn& x = I(q);
                        if (x.branch && leaves_loop(x.target, ctx)) { shadows_loop = true; break; }
                    }
                    if (!shadows_loop) {
                        E.out.resize(mark);
                        silent = silent_mark;
                        const std::string sel = "__renovice_state_" + std::to_string(last);
                        EmitCtx sub;
                        sub.escape = skip;
                        sub.escape_selector = sel;
                        E.out += ind(depth) + "local " + sel + " = 0\n";
                        E.out += ind(depth) + "if " + E.cond_of(b, !then_is_taken) + " then\n";
                        E.out += ind(depth + 1) + "repeat\n";
                        if (seq(S, T, sub, depth + 2, -1, T)) {
                            E.out += ind(depth + 2) + "break\n";
                            E.out += ind(depth + 1) + "until true\n";
                            E.out += ind(depth) + "end\n";
                            const int r4 = if_rest(T, skip, sel + " == 0", end, ctx, depth, fol, sel + " ~= 0");
                            if (r4 >= 0) return r4;
                            if (std::getenv("RENOVICE_INVERSE_TRACE"))
                                std::fprintf(stderr, "INVERSE_OUTER_SKIP_BODY_FAIL pidx=%d S=%d T=%d skip=%d why=%s at=%d\n",
                                             E.pidx, S, T, skip, why.c_str(), at);
                        } else if (std::getenv("RENOVICE_INVERSE_TRACE")) {
                            std::fprintf(stderr, "INVERSE_OUTER_SKIP_PRE_FAIL pidx=%d S=%d T=%d skip=%d why=%s at=%d\n",
                                         E.pidx, S, T, skip, why.c_str(), at);
                        }
                    }
                }
            }
        }
        // ELSE-ENTRY DISPATCH: `if A and (complex_guards_with_loops) then body else else_body end`
        // where chain_if could not fold the guards into one expression because of embedded loops/statements,
        // and failed guards inside [S, T - 1) jump directly to the else block at T.
        if (!std::getenv("RENOVICE_NO_INVERSE_ELSE_ENTRY_DISPATCH") && why0 == "ELSE_ENTRY") {
            E.out.resize(mark);
            silent = silent_mark;
            const int r5 = if_rest(S, T, E.cond_of(b, !then_is_taken), end, ctx, depth, fol,
                                   E.cond_of(b, then_is_taken), true);
            if (r5 >= 0) return r5;
        }
        E.out.resize(mark);
        silent = silent_mark;
        why = why0; at = at0;
        return -1;
    }

    // one emitted line `[local ]lhs = rhs` (instruction tags stripped); false when not exactly that
    static bool parse_assign(std::string t, std::string& lhs, std::string& rhs, bool& is_local) {
        while (!t.empty() && (t.back() == '\n' || t.back() == ' ')) t.pop_back();
        if (t.find('\n') != std::string::npos) return false;
        size_t a = 0; while (a < t.size() && t[a] == ' ') ++a;
        t = t.substr(a);
        for (size_t tag; (tag = t.find(" --@")) != std::string::npos;) {
            size_t e = tag + 4; while (e < t.size() && std::isdigit((unsigned char)t[e])) ++e;
            t.erase(tag, e - tag);
        }
        is_local = t.rfind("local ", 0) == 0;
        if (is_local) t = t.substr(6);
        const size_t eq = t.find(" = ");
        if (eq == std::string::npos || eq == 0) return false;
        lhs = t.substr(0, eq); rhs = t.substr(eq + 3);
        return lhs.find_first_of(",()[]. ") == std::string::npos && !rhs.empty();
    }

    // CONDITION VALUE (inverse of Luau compileExprAndOr -> compileConditionValue): `x = <and/or
    // expression>` whose terms jump straight to the merge M with the value already in R, the last
    // term falling into M. Grammar per the compiler: and/or with onlyTruth = !and; a term with a
    // target is `R = e; JUMPIF[NOT] R -> M` or `LOADB R b; <compare> -> M`; a term without target is
    // a plain condition jumping to the enclosing else label.
    // parenthesise a term that carries its own and/or so precedence cannot regroup it
    static std::string wrap(const std::string& x) {
        if (x.find(" and ") == std::string::npos && x.find(" or ") == std::string::npos) return x;
        if (x.size() > 1 && x.front() == '(' && x.back() == ')') {
            int d = 0; bool whole = true;
            for (size_t q = 0; q < x.size(); ++q) {
                if (x[q] == '(') ++d; else if (x[q] == ')') --d;
                if (d == 0 && q + 1 < x.size()) { whole = false; break; }
            }
            if (whole) return x;
        }
        return "(" + x + ")";
    }
    // `vX = e` lines feeding the block's last line: substitute each into its single use when vX is a
    // bytecode temp dead at `after` (the operand order is the register order the compiler used)
    std::string fold_temps(const std::string& txt, int after) {
        std::vector<std::string> lines;
        for (size_t p = 0; p < txt.size();) {
            size_t e = txt.find('\n', p);
            if (e == std::string::npos) e = txt.size();
            std::string l = txt.substr(p, e - p);
            if (l.find_first_not_of(' ') != std::string::npos) lines.push_back(l);
            p = e + 1;
        }
        if (lines.size() < 2) return txt;
        std::string L, r; bool lc = false;
        if (!parse_assign(lines.back(), L, r, lc)) return txt;
        for (int q = (int)lines.size() - 2; q >= 0; --q) {
            std::string x, ex; bool xl = false;
            if (!parse_assign(lines[(size_t)q], x, ex, xl) || xl || x.size() < 2 || x[0] != 'v') return txt;
            if (x.find_first_not_of("0123456789", 1) != std::string::npos) return txt;
            if (live_at(after, std::atoi(x.c_str() + 1))) return txt;
            auto ident = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
            size_t hit = std::string::npos; int count = 0;
            for (size_t f = r.find(x); f != std::string::npos; f = r.find(x, f + 1)) {
                const bool lb = f == 0 || !ident(r[f - 1]);
                const bool rb = f + x.size() >= r.size() || !ident(r[f + x.size()]);
                if (lb && rb) { ++count; hit = f; }
            }
            if (count != 1) return txt;
            const bool simple = ex.find(' ') == std::string::npos;
            r.replace(hit, x.size(), simple ? ex : "(" + ex + ")");
        }
        return (lc ? "local " : "") + L + " = " + r + "\n";
    }
    // T re-tests r (same-register threading: the chain's jump there has a known outcome) and r is
    // dead on both of that test's successors
    bool retest(int T, int r) {
        if (T < 0 || T >= n) return false;
        const ir::IInsn& x = I(T);
        if ((x.name != "JUMPIF" && x.name != "JUMPIFNOT") || x.A != r) return false;
        return !live_at(T + 1, r) && !live_at(x.target, r);
    }
    int cvbail(int code, int b) const {
        if (std::getenv("RENOVICE_CV_TRACE"))
            std::fprintf(stderr, "CV_BAIL pidx=%d code=%d at=%d\n", E.pidx, code, g.n[(size_t)b].last);
        return -1;
    }
    ex::EP comparison_value(int first, int test, int join, int result) {
        std::set<int> written;
        for (int q = first; q < test; ++q) {
            std::set<int> uses, defs;
            if (!lv::register_effects(ip, I(q), uses, defs)) return nullptr;
            written.insert(defs.begin(), defs.end());
        }
        for (int reg : written)
            if (reg == result || live_at(join, reg)) return nullptr;
        ex::CtorParser parser(ip);
        return parser.parse_guard(first, test, written.empty() ? (int)ip.maxstack : *written.begin() - 1);
    }

    static std::string render_test(const ex::EP& value, bool negate) {
        if (!negate) return ex::render(value);
        if (value->k == ex::EK::Un && value->text == "not") return ex::render(value->a);
        if (value->k == ex::EK::Bin && (value->text == "==" || value->text == "~=")) {
            auto flipped = std::make_shared<ex::Expr>(*value);
            flipped->text = value->text == "==" ? "~=" : "==";
            return ex::render(flipped);
        }
        return "not (" + ex::render(value) + ")";
    }

    int cond_value_stmt(int b, int end, int depth, size_t blk_mark) {
        if (std::getenv("RENOVICE_INVERSE_NO_CV")) return cvbail(1, b);
        std::vector<int> nodes{b};
        bool comparison_tail = false;
        int pc = g.n[(size_t)b].last + 1;
        while ((int)nodes.size() < 24) {
            if (pc >= end) return cvbail(2, b);
            const int nb = node_at[(size_t)pc];
            if (nb < 0) return cvbail(3, b);
            nodes.push_back(nb);
            const st::Node& c = g.n[(size_t)nb];
            if (!c.is_branch) break;
            const ir::IInsn& t = I(c.last);
            if (std::getenv("RENOVICE_INVERSE_COMPARE_TAIL") && c.last + 3 <= end
                && t.target == c.last + 2 && t.name != "JUMPIF" && t.name != "JUMPIFNOT"
                && I(c.last + 1).name == "LOADB" && I(c.last + 1).C == 1
                && I(c.last + 2).name == "LOADB" && I(c.last + 2).C == 0
                && I(c.last + 1).A == I(c.last + 2).A && I(c.last + 1).B != I(c.last + 2).B) {
                comparison_tail = true;
                break;
            }
            if (uncond(t) || t.name.rfind("FOR", 0) == 0 || t.name == "LOADB" || t.target <= c.last) return cvbail(4, b);
            if (c.succ_true < 0 || c.succ_false < 0 || g.n[(size_t)c.succ_false].first != c.last + 1) return cvbail(5, b);
            pc = c.last + 1;
        }
        const int k = (int)nodes.size();
        const st::Node& fin = g.n[(size_t)nodes.back()];
        if (k < 2 || (!comparison_tail && fin.is_branch) || fin.is_return) return cvbail(6, b);
        const ir::IInsn& ft = I(fin.last + (comparison_tail ? 2 : 0));
        if (ft.branch || uncond(ft) || ft.name == "RETURN" || ft.name.rfind("FOR", 0) == 0) return cvbail(7, b);
        const int M = fin.last + (comparison_tail ? 3 : 1);
        if (M > end) return cvbail(8, b);
        std::set<int> fu, fd;
        if (!lv::register_effects(ip, ft, fu, fd) || fd.size() != 1) return cvbail(9, b);
        const int R = *fd.begin();
        std::vector<int> start(k), tgt(k, -1);
        for (int i = 0; i < k; ++i) start[(size_t)i] = g.n[(size_t)nodes[(size_t)i]].first;
        auto start_of = [&](int j) { return j < k ? start[(size_t)j] : M; };
        for (int i = 0; i + 1 < k; ++i) {
            const st::Node& c = g.n[(size_t)nodes[(size_t)i]];
            const int t = g.n[(size_t)c.succ_true].first;
            bool okt = t == M;
            for (int m = i + 1; m < k; ++m) if (t == start[(size_t)m]) okt = true;
            if (!okt) return cvbail(10, b);
            tgt[(size_t)i] = t;
        }
        // the final term: its block must render as exactly `lhs = rhs`
        std::string lhs, frhs; bool loc_f = false;
        if (comparison_tail) {
            for (int q = fin.last + 1; q < M; ++q) {
                const int arm = node_at[(size_t)q];
                if (arm >= 0) for (int pred : g.n[(size_t)arm].preds)
                    if (pred != nodes.back()) return cvbail(11, b);
            }
            const auto term = comparison_value(fin.first, fin.last, M, R);
            if (!term) return cvbail(11, b);
            lhs = "v" + std::to_string(R);
            frhs = render_test(term, I(fin.last + 1).B == 0);
        } else {
            const size_t mk = E.out.size();
            E.emit_block(nodes.back(), depth);
            const std::string txt = E.out.substr(mk);
            E.out.resize(mk);
            if (!parse_assign(fold_temps(txt, M), lhs, frhs, loc_f)) {
                if (std::getenv("RENOVICE_CV_TRACE")) std::fprintf(stderr, "CV_FINAL[%s]\n", txt.c_str());
                return cvbail(11, b);
            }
        }
        // node 0 already emitted its statements: if it is a term with a target, its last line is
        // `lhs = <term>` and comes back out of the statement list
        const ir::IInsn& t0 = I(g.n[(size_t)b].last);
        const bool t0_tests_R = (t0.name == "JUMPIF" || t0.name == "JUMPIFNOT") && t0.A == R;
        std::string leaf0; bool loc0 = false; size_t line0 = std::string::npos;
        {
            const std::string blk = E.out.substr(blk_mark);
            size_t e = blk.size();
            while (e > 0 && blk[e - 1] == '\n') --e;
            const size_t ls = e ? blk.rfind('\n', e - 1) : std::string::npos;
            const size_t s0 = (ls == std::string::npos) ? 0 : ls + 1;
            std::string l2, r2; bool lc = false;
            if (e > 0 && parse_assign(blk.substr(s0, e - s0), l2, r2, lc) && l2 == lhs) {
                leaf0 = r2; loc0 = lc; line0 = blk_mark + s0;
            }
        }
        ex::EP head_compare;
        if (comparison_tail && !t0_tests_R && tgt[0] == M && leaf0.empty()) {
            const st::Node& head = g.n[(size_t)b];
            for (int q = head.first; q < head.last; ++q) {
                if (I(q).name != "LOADB" || I(q).A != R || I(q).C != 0) continue;
                head_compare = comparison_value(q + 1, head.last, M, R);
                if (head_compare) {
                    // Find the emitted initializer so the bound expression can
                    // replace it and the comparison setup as a single value.
                    const std::string literal = I(q).B == 0 ? "false" : "true";
                    for (size_t line = blk_mark; line < E.out.size();) {
                        const size_t next = E.out.find('\n', line);
                        std::string name, value; bool local = false;
                        if (parse_assign(E.out.substr(line, next - line), name, value, local)
                            && name == lhs && value == literal) {
                            leaf0 = value; loc0 = local; line0 = line;
                            break;
                        }
                        if (next == std::string::npos) break;
                        line = next + 1;
                    }
                }
                break;
            }
        }
        const bool t0_cmp = !t0_tests_R && t0.name != "JUMPIF" && t0.name != "JUMPIFNOT"
                            && (leaf0 == "true" || leaf0 == "false");
        const bool node0_leaf = t0_tests_R || t0_cmp;
        if (node0_leaf && leaf0.empty()) return cvbail(12, b);
        // later tests: their setup folds into the term / condition
        st::Graph& mg = const_cast<st::Graph&>(g);
        std::vector<std::pair<int, int>> injected;
        std::vector<int> cmpB(k, -1);
        for (int i = 1; i + 1 < k; ++i) {
            st::Node& c = mg.n[(size_t)nodes[(size_t)i]];
            const ir::IInsn& tt = I(c.last);
            int f0 = c.first;
            // A merged condition node (chain or branch_predicate) has its first test
            // before c.last; any leading setup [f0, first_test - 1] belongs to that
            // first test, not c.last, and would otherwise be dropped when cond_value_stmt
            // folds the node without calling emit_block.
            int first_test = c.last;
            for (int t : c.chain)
                if (t >= c.first && t < first_test) first_test = t;
            std::function<void(const st::PredicatePtr&)> min_pred_test = [&](const st::PredicatePtr& p) {
                if (!p) return;
                if (p->kind == st::Predicate::Test && p->test_insn >= c.first && p->test_insn < first_test)
                    first_test = p->test_insn;
                min_pred_test(p->left);
                min_pred_test(p->right);
            };
            min_pred_test(c.branch_predicate);
            if (first_test == c.last && tt.name != "JUMPIF" && tt.name != "JUMPIFNOT"
                && I(f0).name == "LOADB" && I(f0).A == R && I(f0).C == 0) {
                cmpB[(size_t)i] = I(f0).B ? 1 : 0;
                ++f0;
            }
            if (first_test > f0 && !c.chain_expr_setup.count(first_test)) {
                c.chain_expr_setup[first_test] = {f0, first_test - 1};
                injected.push_back({nodes[(size_t)i], first_test});
            }
        }
        if (t0_cmp) cmpB[0] = leaf0 == "true" ? 1 : 0;
        auto undo = [&]() { for (const auto& x : injected) mg.n[(size_t)x.first].chain_expr_setup.erase(x.second); };
        std::map<std::tuple<int, int, int, int, int>, std::pair<bool, std::string>> memo;
        // plain condition over [i, j): true <=> control reaches Lt
        std::function<bool(int, int, int, int, std::string&)> dec =
            [&](int i, int j, int Lt, int Lf, std::string& o) -> bool {
                const auto key = std::make_tuple(0, i, j, Lt, Lf);
                const auto h = memo.find(key);
                if (h != memo.end()) { o = h->second.second; return h->second.first; }
                memo[key] = {false, std::string()};
                bool ok2 = false;
                if (j - i == 1) {
                    if (i == 0 && node0_leaf) return false;
                    if (cmpB[(size_t)i] >= 0) return false;
                    const ir::IInsn& tt = I(g.n[(size_t)nodes[(size_t)i]].last);
                    if ((tt.name == "JUMPIF" || tt.name == "JUMPIFNOT") && tt.A == R) return false;
                    const int t = tgt[(size_t)i], F = start_of(i + 1);
                    if (t == Lt && F == Lf) { o = wrap(E.cond_of(nodes[(size_t)i], false)); ok2 = true; }
                    else if (t == Lf && F == Lt) { o = wrap(E.cond_of(nodes[(size_t)i], true)); ok2 = true; }
                } else {
                    for (int m = i + 1; m < j && !ok2; ++m) {
                        std::string a, c2;
                        if (dec(i, m, Lt, start_of(m), a) && dec(m, j, Lt, Lf, c2)) { o = "(" + a + " or " + c2 + ")"; ok2 = true; }
                        else if (dec(i, m, start_of(m), Lf, a) && dec(m, j, Lt, Lf, c2)) { o = "(" + a + " and " + c2 + ")"; ok2 = true; }
                    }
                }
                memo[key] = {ok2, o};
                return ok2;
            };
        // value with target over [i, j), onlyTruth ot: interesting results jump to M with R set
        std::function<bool(int, int, int, std::string&)> cvt =
            [&](int i, int j, int ot, std::string& o) -> bool {
                const auto key = std::make_tuple(1, i, j, ot, 0);
                const auto h = memo.find(key);
                if (h != memo.end()) { o = h->second.second; return h->second.first; }
                memo[key] = {false, std::string()};
                bool ok2 = false;
                if (j - i == 1) {
                    if (tgt[(size_t)i] != M) return false;
                    const int nb = nodes[(size_t)i];
                    const ir::IInsn& tt = I(g.n[(size_t)nb].last);
                    if (cmpB[(size_t)i] >= 0) {
                        if (cmpB[(size_t)i] != ot) return false;
                        o = wrap(i == 0 && head_compare ? render_test(head_compare, ot != 0)
                                                       : E.cond_of(nb, ot ? false : true));
                        ok2 = o.size() > 2;
                    } else if (tt.name == (ot ? "JUMPIF" : "JUMPIFNOT") && tt.A == R) {
                        if (i == 0) o = wrap(leaf0);
                        else {
                            const st::Node& c = g.n[(size_t)nb];
                            if (!defines(c.first, c.last, R)) return false;
                            o = E.cond_of(nb, ot ? false : true);
                        }
                        // a leading `not` is the value itself only when the setup ends in NOT -> R
                        const int pl = g.n[(size_t)nb].last - 1;
                        const bool own_not = pl >= 0 && I(pl).name == "NOT" && I(pl).A == R;
                        ok2 = !o.empty() && (o.rfind("not ", 0) != 0 || own_not);
                        if (ok2) o = wrap(o);
                    }
                } else {
                    for (int m = i + 1; m < j && !ok2; ++m) {
                        std::string a, c2;
                        // a op b where op == (ot ? and : or): a is a plain condition to the else label
                        const bool lok = ot ? dec(i, m, start_of(m), start_of(j), a) : dec(i, m, start_of(j), start_of(m), a);
                        if (lok && cvt(m, j, ot, c2)) { o = "(" + a + (ot ? " and " : " or ") + c2 + ")"; ok2 = true; break; }
                        if (cvt(i, m, ot, a) && cvt(m, j, ot, c2)) { o = "(" + a + (ot ? " or " : " and ") + c2 + ")"; ok2 = true; }
                    }
                }
                memo[key] = {ok2, o};
                return ok2;
            };
        // the right operand: the final term, or a nested value over [i, k)
        std::function<bool(int, std::string&)> pv = [&](int i, std::string& o) -> bool {
            if (i == k - 1) { o = wrap(frhs); return true; }
            for (int m2 = k - 1; m2 > i; --m2)
                for (int ot2 = 0; ot2 <= 1; ++ot2) {
                    std::string a2, b2;
                    if (cvt(i, m2, ot2, a2) && pv(m2, b2)) { o = "(" + a2 + (ot2 ? " or " : " and ") + b2 + ")"; return true; }
                }
            return false;
        };
        std::string expr;
        bool ok3 = false;
        for (int m = k - 1; m >= 1 && !ok3; --m) {
            for (int ot = 0; ot <= 1 && !ok3; ++ot) {
                std::string a, rr;
                if (cvt(0, m, ot, a) && pv(m, rr)) { expr = wrap(a) + (ot ? " or " : " and ") + rr; ok3 = true; }
            }
        }
        if (!ok3) { undo(); return cvbail(13, b); }
        if (node0_leaf) E.out.resize(line0);
        E.out += ind(depth) + ((loc0 || loc_f) ? "local " : "") + lhs + " = " + expr + "\n";
        return M;
    }

    // nodes[0] already emitted its statements; nodes[1..] contribute setup+test to the condition
    int chain_if(const std::vector<int>& nodes, int end, const EmitCtx& ctx, int depth, int fol) {
        const int k = (int)nodes.size();
        std::vector<int> start(k), tgt(k);
        const int S = g.n[(size_t)nodes.back()].last + 1;
        auto at_end = [&](int t) { return lands(t, end) || (fol >= 0 && lands(t, fol)); };
        for (int i = 0; i < k; ++i) {
            const st::Node& c = g.n[(size_t)nodes[(size_t)i]];
            start[(size_t)i] = c.first;
            tgt[(size_t)i] = g.n[(size_t)c.succ_true].first;   // branch-taken target
            if (g.n[(size_t)c.succ_false].first != c.last + 1) return -1;
        }
        // the false label: the one target that is neither the then-start nor a later test
        int T = -1;
        for (int i = 0; i < k; ++i) {
            int t = tgt[(size_t)i];
            bool inner = t == S;
            for (int m = i + 1; m < k; ++m) if (t == start[(size_t)m]) inner = true;
            if (inner) continue;
            if (t > end && at_end(t)) t = end;
            if (T < 0) T = t;
            else if (T != t) return -1;
        }
        if (T < 0) return -1;
        auto norm = [&](int t) { return (t > end && at_end(t)) ? end : t; };
        // inline the later tests' setup into their conditions (the emitter's fold substitution)
        st::Graph& mg = const_cast<st::Graph&>(g);
        std::vector<std::pair<int, int>> injected;
        for (int i = 1; i < k; ++i) {
            st::Node& c = mg.n[(size_t)nodes[(size_t)i]];
            if (c.last > c.first && !c.chain_expr_setup.count(c.last)) {
                c.chain_expr_setup[c.last] = {c.first, c.last - 1};
                injected.push_back({nodes[(size_t)i], c.last});
            }
        }
        std::map<std::tuple<int, int, int, int>, std::pair<bool, std::string>> memo;
        std::function<bool(int, int, int, int, std::string&)> dec =
            [&](int i, int j, int Lt, int Lf, std::string& outc) -> bool {
                const auto key = std::make_tuple(i, j, Lt, Lf);
                const auto hit = memo.find(key);
                if (hit != memo.end()) { outc = hit->second.second; return hit->second.first; }
                memo[key] = {false, std::string()};
                if (j - i == 1) {
                    const int t = norm(tgt[(size_t)i]);
                    const int F = i + 1 < k ? start[(size_t)i + 1] : S;
                    if (t == Lt && F == Lf) { outc = E.cond_of(nodes[(size_t)i], false); return true; }
                    if (t == Lf && F == Lt) { outc = E.cond_of(nodes[(size_t)i], true); return true; }
                    return false;
                }
                for (int m = i + 1; m < j; ++m) {
                    std::string a, c2;
                    if (dec(i, m, Lt, start[(size_t)m], a) && dec(m, j, Lt, Lf, c2)) {
                        outc = "(" + a + " or " + c2 + ")"; memo[key] = {true, outc}; return true;
                    }
                    if (dec(i, m, start[(size_t)m], Lf, a) && dec(m, j, Lt, Lf, c2)) {
                        outc = "(" + a + " and " + c2 + ")"; memo[key] = {true, outc}; return true;
                    }
                }
                return false;
            };
        auto undo = [&]() {
            for (const auto& x : injected) mg.n[(size_t)x.first].chain_expr_setup.erase(x.second);
        };
        // CONDITION VALUE (`x = a and b and (f() or g()) or false`, Luau compileConditionValue):
        // the later tests write their value into R and JUMPIF R to the merge T; the fallback is a
        // single constant load into R right after the last test.
        if (S + 1 == T && T <= end && !std::getenv("RENOVICE_INVERSE_NO_COND_VALUE")) {
            const ir::IInsn& lt = I(g.n[(size_t)nodes.back()].last);
            const ir::IInsn& fb = I(S);
            const int R = lt.A;
            std::string fbx;
            if (fb.A == R) {
                if (fb.name == "LOADB" && fb.C == 0) fbx = fb.B ? "true" : "false";
                else if (fb.name == "LOADNIL" && fb.B == 0) fbx = "nil";
                else if (fb.name == "LOADN") fbx = std::to_string((int16_t)fb.Bx);
            }
            std::function<bool(int, int, int, std::string&)> decV =
                [&](int i, int j, int Lf, std::string& outv) -> bool {
                    if (j - i == 1) {
                        const st::Node& c = g.n[(size_t)nodes[(size_t)i]];
                        const ir::IInsn& t = I(c.last);
                        const int F = i + 1 < k ? start[(size_t)i + 1] : S;
                        if (i < 1 || t.name != "JUMPIF" || t.A != R || tgt[(size_t)i] != T || F != Lf
                            || !c.chain.empty() || c.branch_predicate || !defines(c.first, c.last, R))
                            return false;
                        outv = E.cond_of(nodes[(size_t)i], false);
                        return !outv.empty() && outv.rfind("not ", 0) != 0;
                    }
                    for (int m = i + 1; m < j; ++m) {
                        std::string a, b2;
                        if (dec(i, m, start[(size_t)m], Lf, a) && decV(m, j, Lf, b2)) {
                            outv = "(" + a + " and " + b2 + ")"; return true;
                        }
                        if (decV(i, m, start[(size_t)m], a) && decV(m, j, Lf, b2)) {
                            outv = "(" + a + " or " + b2 + ")"; return true;
                        }
                    }
                    return false;
                };
            std::string v;
            if (!fbx.empty() && decV(0, k, S, v)) {
                E.out += ind(depth) + "v" + std::to_string(R) + " = " + v + " or " + fbx + "\n";
                silent.insert(S);
                return T;
            }
        }
        // a later test whose setup writes a register read after the chain is a VALUE, not a
        // condition: folding its setup into the condition would drop the assignment
        for (int i = 1; i < k; ++i) {
            const st::Node& c = g.n[(size_t)nodes[(size_t)i]];
            const ir::IInsn& t = I(c.last);
            if ((t.name == "JUMPIF" || t.name == "JUMPIFNOT") && defines(c.first, c.last, t.A)
                && (live_at(S, t.A) || (live_at(T, t.A) && !retest(T, t.A))) && !std::getenv("RENOVICE_INVERSE_NO_LIVE_GUARD")) {
                if (std::getenv("RENOVICE_CV_TRACE"))
                    std::fprintf(stderr, "LIVE_GUARD pidx=%d test=%d reg=%d S=%d T=%d liveS=%d liveT=%d\n", E.pidx, c.last, (int)t.A, S, T,
                                 live_at(S, t.A) ? 1 : 0, live_at(T, t.A) ? 1 : 0);
                undo(); return -1;
            }
        }
        if (leaves_loop(T, ctx)) {
            // `if c then break end`: c is the condition for reaching T
            std::string c;
            if (!dec(0, k, T, S, c)) { undo(); return -1; }
            if (!jump_stmt(T, ctx, depth, g.n[(size_t)nodes.back()].last, c)) { undo(); return -1; }
            return S;
        }
        std::string cond_S;
        if (!dec(0, k, S, T, cond_S)) { undo(); return -1; }
        const int r = if_rest(S, T, cond_S, end, ctx, depth, fol);
        if (r < 0) undo();
        return r;
    }

    // Block-scoped captured locals: if a lexical block [S, T) ends with a non-return
    // CLOSEUPVALS (either at T-1 or at T-2 before a trailing JUMP), declare its ref-captured
    // locals at the top of that block so Luau emits the matching CLOSEUPVALS on exit.
    bool emit_block_scoped_captures(int S, int T, int depth) {
        if (std::getenv("RENOVICE_NO_INVERSE_LOOP_SCOPED_CAPTURES") || T <= S) return false;
        int blk_close = -1;
        if (I(T - 1).name == "CLOSEUPVALS") blk_close = I(T - 1).A;
        else if (T - 2 >= S && uncond(I(T - 1)) && I(T - 2).name == "CLOSEUPVALS") blk_close = I(T - 2).A;
        if (blk_close < 0) return false;
        std::set<int> blk_regs;
        for (int q = S; q < T; ++q) {
            if (I(q).name == "CAPTURE" && I(q).A == 1 && I(q).B >= blk_close) {
                const int r = I(q).B;
                if (!live_at(S, r) && !live_at(T, r)) blk_regs.insert(r);
            }
        }
        if (blk_regs.empty()) return false;
        E.out += ind(depth) + "local ";
        bool first_r = true;
        for (int r : blk_regs) {
            if (!first_r) E.out += ", ";
            first_r = false;
            E.out += E.R(r);
        }
        E.out += "\n";
        return true;
    }

    // Check if pc reaches ctx.latch or ctx.cont through CLOSEUPVALS / unconditional JUMPs.
    bool reaches_loop_cont(int p, const EmitCtx& ctx) const {
        for (int step = 0; step < 8 && p >= 0 && p < n; ++step) {
            if (p == ctx.latch || p == ctx.cont) return true;
            if (I(p).name == "CLOSEUPVALS") { ++p; continue; }
            if (uncond(I(p))) { p = I(p).target; continue; }
            break;
        }
        return false;
    }

    // if-statement with then-block starting at S and skip target T
    int if_rest(int S, int T, const std::string& cond_S, int end, const EmitCtx& ctx, int depth, int fol,
                const std::string& cond_T = std::string(), bool allow_else_dispatch = false) {
        // where control goes after this sequence: a skip may be threaded straight there
        auto at_end = [&](int t) { return lands(t, end) || (fol >= 0 && lands(t, fol)); };
        if (T > end && at_end(T)) T = end;
        if (T == S) {                     // empty then-block (both edges meet): `if c then end`
            E.out += ind(depth) + "if " + cond_S + " then\n" + ind(depth) + "end\n";
            return S;
        }
        if (T <= S || T > end) return fail("IF_TARGET", S - 1), -1;
        // else: a forward JUMP at T-1 that is not a break / continue
        if (T - 1 >= S) {
            const ir::IInsn& j = I(T - 1);
            int Ee = j.name == "LOADB" ? T + j.C : j.target;   // LOADB skip carries no IR target
            // `JUMP E`, or the comparison-value form `LOADB r, b, skip` (Luau's
            // `x = a < b` lowering: then-arm LOADB jumps over the else-arm LOADB)
            const bool skip = j.name == "JUMP" || (j.name == "LOADB" && j.C != 0);
            if (skip && Ee > end && at_end(Ee)) Ee = end;
            if (skip && Ee > T && Ee <= end && T - 1 != ctx.latch
                && !leaves_loop(j.target, ctx)) {
                // A failed guard inside the first arm must enter the second
                // arm. The surrounding statement can retry as a condition chain,
                // or (when chain_if fails) lower via a dispatch local.
                if (std::getenv("RENOVICE_INVERSE_RESPECT_ELSE_ENTRY") && j.name == "JUMP") {
                    int else_entry_pc = -1;
                    for (int q = S; q < T - 1; ++q) {
                        const ir::IInsn& test = I(q);
                        if (test.branch && !uncond(test) && test.target == T) {
                            else_entry_pc = q;
                            break;
                        }
                    }
                    if (else_entry_pc >= 0) {
                        if (!allow_else_dispatch)
                            return fail("ELSE_ENTRY", else_entry_pc), -1;
                        bool shadows_loop = false;
                        for (int q = S; q < T - 1; ++q) {
                            const ir::IInsn& x = I(q);
                            if (x.branch && leaves_loop(x.target, ctx)) { shadows_loop = true; break; }
                        }
                        if (shadows_loop) return fail("ELSE_ENTRY", else_entry_pc), -1;
                        silent.insert(T - 1);
                        const std::string sel = "__renovice_state_" + std::to_string(S - 1);
                        EmitCtx sub;
                        sub.escape = T;
                        sub.escape_selector = sel;
                        sub.exit = Ee;
                        const int f2 = Ee == end ? fol : Ee;
                        E.out += ind(depth) + "local " + sel + " = 0\n";
                        E.out += ind(depth) + "if " + cond_S + " then\n";
                        E.out += ind(depth + 1) + "repeat\n";
                        if (!seq(S, T, sub, depth + 2, -1, T)) return -1;
                        E.out += ind(depth + 2) + "break\n";
                        E.out += ind(depth + 1) + "until true\n";
                        E.out += ind(depth) + "else\n";
                        E.out += ind(depth + 1) + sel + " = 1\n";
                        E.out += ind(depth) + "end\n";
                        E.out += ind(depth) + "if " + sel + " == 1 then\n";
                        if (!seq(T, Ee, ctx, depth + 1, -1, f2)) return -1;
                        E.out += ind(depth) + "end\n";
                        return Ee;
                    }
                }
                // COMPARISON VALUE (`x = a < b`): both arms are one LOADB into the same register.
                // Print the boolean assignment; the if/else spelling compiles to another jump shape.
                if (j.name == "LOADB" && S == T - 1 && Ee == T + 1 && I(T).name == "LOADB" && I(T).A == j.A
                    && I(T).C == 0 && j.B != I(T).B && !std::getenv("RENOVICE_INVERSE_NO_CMP_VALUE")) {
                    const std::string& c = I(T).B ? cond_T : cond_S;    // condition reaching the true arm
                    if (!c.empty()) {
                        const bool materialized = std::getenv("RENOVICE_INVERSE_KEEP_COMPARISON_VALUES")
                            && std::getenv("RENOVICE_INVERSE_STACK_LOCALS") && Ee < n
                            && (I(Ee).name == "JUMPIF" || I(Ee).name == "JUMPIFNOT")
                            && I(Ee).A == j.A;
                        E.out += ind(depth) + "v" + std::to_string(j.A) + " = " + c
                            + (materialized ? " --@cmp-value\n" : "\n");
                        return Ee;
                    }
                }
                silent.insert(T - 1);
                E.out += ind(depth) + "if " + cond_S + " then\n";
                const int f2 = Ee == end ? fol : Ee;
                // When a then-block inside a loop has its own CLOSEUPVALS followed by a jump to the
                // enclosing loop's continue/latch, a direct `continue` inside the block merges both
                // CLOSEUPVALS into one. Wrapping in `repeat ... until true; continue` closes the
                // block's captures on `break` first, then closes the loop's captures on `continue`.
                bool did_split = false;
                if (!std::getenv("RENOVICE_NO_INVERSE_LOOP_SCOPED_CAPTURES")
                    && T - 2 >= S && I(T - 2).name == "CLOSEUPVALS" && uncond(I(T - 1))
                    && ctx.cont >= 0 && ctx.latch >= 0 && ctx.latch < n
                    && I(ctx.latch).name == "JUMPBACK"
                    && reaches_loop_cont(I(T - 1).target, ctx)) {
                    bool has_outer_break = false;
                    for (int q = S; q < T; ++q) {
                        const ir::IInsn& x = I(q);
                        if (x.branch && (lands(x.target, ctx.exit) || (ctx.escape >= 0 && x.target == ctx.escape))) {
                            has_outer_break = true;
                            break;
                        }
                    }
                    if (!has_outer_break) {
                        const size_t cap_mark = E.out.size();
                        E.out += ind(depth + 1) + "repeat\n";
                        if (emit_block_scoped_captures(S, T, depth + 2)) {
                            did_split = true;
                        } else {
                            E.out.resize(cap_mark);
                        }
                    }
                }
                if (did_split) {
                    EmitCtx sub;
                    sub.exit = ctx.latch;
                    if (!seq(S, T, sub, depth + 2, -1, f2)) return -1;
                    E.out += ind(depth + 1) + "until true\n";
                    E.out += ind(depth + 1) + "continue\n";
                } else {
                    emit_block_scoped_captures(S, T, depth + 1);
                    if (!seq(S, T, ctx, depth + 1, -1, f2)) return -1;
                }
                E.out += ind(depth) + "else\n";
                emit_block_scoped_captures(T, Ee, depth + 1);
                if (!seq(T, Ee, ctx, depth + 1, -1, f2)) return -1;
                E.out += ind(depth) + "end\n";
                return Ee;
            }
        }
        const size_t mark = E.out.size();
        const std::set<int> silent_mark = silent;
        E.out += ind(depth) + "if " + cond_S + " then\n";
        emit_block_scoped_captures(S, T, depth + 1);
        if (seq(S, T, ctx, depth + 1, -1, T == end ? fol : T)) {
            E.out += ind(depth) + "end\n";
            return T;
        }
        // IMPLICIT ELSE: Luau emits no JUMP over the else-block when the then-block ends in
        // return / break / continue, so `if c then A; return end B` and `if c then A; return else
        // B end` share a layout. They differ only in where jumps inside A that leave the if land:
        // after B. Retry with the else ending at each such landing point, nearest first.
        const ir::IInsn& tail = I(T - 1);
        const bool terminates = tail.name == "RETURN"
            || (uncond(tail) && leaves_loop(tail.target, ctx));
        if (!terminates) return -1;
        std::set<int> ends;
        for (int q = S; q < T; ++q) {
            const ir::IInsn& x = I(q);
            if (!x.branch || x.target <= T || x.name == "FORNPREP" || forgprep(x)) continue;
            if (x.target <= end) ends.insert(x.target);
            else if (at_end(x.target)) ends.insert(end);
        }
        for (int Ee : ends) {
            E.out.resize(mark);
            silent = silent_mark;
            const int f2 = Ee == end ? fol : Ee;
            E.out += ind(depth) + "if " + cond_S + " then\n";
            if (!seq(S, T, ctx, depth + 1, -1, f2)) continue;
            E.out += ind(depth) + "else\n";
            if (!seq(T, Ee, ctx, depth + 1, -1, f2)) continue;
            E.out += ind(depth) + "end\n";
            return Ee;
        }
        return -1;
    }
};

inline bool render(em::Emitter& E, int depth) {
    // RENOVICE_INVERSE_PROTOS=<i,j,..>: only these prototypes (the per-prototype selection stage)
    if (const char* only = std::getenv("RENOVICE_INVERSE_PROTOS")) {
        if (!*only) return false;
        bool listed = false;
        for (const char* c = only; *c;) {
            if (std::atoi(c) == E.pidx) { listed = true; break; }
            while (*c && *c != ',') ++c;
            if (*c == ',') ++c;
        }
        if (!listed) return false;
    }
    Walker w(E);
    const size_t before = E.out.size();
    const bool ok = w.run(depth);
    if (const char* d = std::getenv("RENOVICE_INVERSE_DUMP"))
        if (std::atoi(d) == E.pidx)
            std::fprintf(stderr, "INVERSE_DUMP pidx=%d ok=%d before=%zu after=%zu\n", E.pidx, ok ? 1 : 0,
                         before, E.out.size());
    if (!ok && std::getenv("RENOVICE_INVERSE_TRACE"))
        std::fprintf(stderr, "INVERSE_EMIT_FAIL pidx=%d why=%s at=%d\n", E.pidx, w.why.c_str(), w.at);
    return ok;
}

struct HookInstaller { HookInstaller() { em::Emitter::inverse_hook = &render; } };
static HookInstaller hook_installer;

} // namespace inv
