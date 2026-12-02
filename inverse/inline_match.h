// inline_match.h -- recognise -O2 inlined copies of a module's own functions (2026-11-10).
//
// Luau -O2 inlines a call to a local function: the callee's body is copied into the caller with
// its registers shifted, every `return X` becomes "X into the result register; JUMP after the
// copy" (the last one falls through), and tests on a parameter that received a constant argument
// fold away together with the dead branch. This matcher walks the callee and the caller in
// lockstep and reports the caller region [start, end), the result register, and each parameter's
// binding (a caller register or a folded constant).
//
//   derecomp inline-scan FILE    lists the matches it finds (diagnostic)
#pragma once
#include <map>
#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace inl {

// a caller register, a folded truthiness, or a constant the caller materialised (its load kept)
struct Binding { int reg = -1; int truth = -1; bool has_k = false; ir::IInsn kload; };
struct Match {
    int callee = -1, start = -1, end = -1, result = -1;
    std::vector<Binding> params;
};

class Matcher {
public:
    Matcher(const ir::IProto& caller, const ir::IProto& callee) : P(caller), H(callee) {}

    // Try a match whose callee pc 0 lines up with caller pc `s`.
    bool at(int s, Match& m) {
        best_ok = false;
        State st; st.params.assign((size_t)H.nparams, Binding());
        st.reg.clear(); st.pcmap.assign(H.code.size(), -1);
        walk(0, s, st, 0);
        if (!best_ok) return false;
        m = best; return true;
    }

private:
    const ir::IProto& P;
    const ir::IProto& H;
    struct State {
        std::map<int, int> reg;            // callee register -> caller register
        std::vector<Binding> params;
        std::vector<int> pcmap;            // callee pc -> caller pc
        int result = -1, join = -1, last_p = -1;
        std::map<int, int> upv;            // callee upvalue -> caller upvalue
        std::map<int, ir::IInsn> kreg;     // caller register -> constant load feeding a parameter
    };
    Match best; bool best_ok = false;

    const ir::IInsn& HI(int pc) const { return H.code[(size_t)pc]; }
    const ir::IInsn& PI(int pc) const { return P.code[(size_t)pc]; }
    bool is_param(int r) const { return r < H.nparams; }

    // map a callee register read; parameters bind on first read
    static bool same_load(const ir::IInsn& x, const ir::IInsn& y) {
        return x.op == y.op && x.B == y.B && x.C == y.C && x.Bx == y.Bx && x.aux == y.aux;
    }
    bool read(State& st, int hr, int pr) {
        if (is_param(hr)) {
            Binding& b = st.params[(size_t)hr];
            if (b.truth >= 0) return false;
            auto k = st.kreg.find(pr);
            if (k != st.kreg.end()) {                          // the argument was a constant
                if (b.reg >= 0) return false;
                if (!b.has_k) { b.has_k = true; b.kload = k->second; return true; }
                return same_load(b.kload, k->second);
            }
            if (b.has_k) return false;
            if (b.reg < 0) { b.reg = pr; return true; }
            return b.reg == pr;
        }
        auto it = st.reg.find(hr);
        return it != st.reg.end() && it->second == pr;
    }
    void write(State& st, int hr, int pr) { st.reg[hr] = pr; st.kreg.erase(pr); }

    // operands other than registers must be identical
    // constant operands compare by meaning: indices into each function's own constant table differ
    bool same_static(const ir::IInsn& a, const ir::IInsn& b) const {
        if (a.name != b.name || a.note != b.note) return false;
        if (a.name == "LOADN" || a.name == "LOADB") return a.B == b.B && a.C == b.C;
        if (a.name == "LOADK" || a.name == "LOADKX") return kval(H, a) == kval(P, b);
        // register-pair compares keep the second register in aux (checked as a register read)
        if (a.name == "JUMPIFEQ" || a.name == "JUMPIFNOTEQ" || a.name == "JUMPIFLT" || a.name == "JUMPIFLE"
            || a.name == "JUMPIFNOTLT" || a.name == "JUMPIFNOTLE") return true;
        // constant compares: the NOT flag and the constant value
        if (a.name.rfind("JUMPXEQK", 0) == 0) {
            if ((a.aux & 0x80000000u) != (b.aux & 0x80000000u)) return false;
            if (a.name == "JUMPXEQKNIL" || a.name == "JUMPXEQKB") return (a.aux & 0x7fffffffu) == (b.aux & 0x7fffffffu);
            const int ka = (int)(a.aux & 0xffffffu), kb = (int)(b.aux & 0xffffffu);
            return ka < (int)H.consts.size() && kb < (int)P.consts.size()
                && ir::value_text(H.consts[(size_t)ka]) == ir::value_text(P.consts[(size_t)kb]);
        }
        if (a.name == "GETUPVAL" || a.name == "SETUPVAL") return true;          // index mapped by walk()
        if (!a.note.empty()) return true;
        return a.aux == b.aux;
    }
    static std::string kval(const ir::IProto& ip, const ir::IInsn& in) {
        const int k = in.name == "LOADKX" ? (int)in.aux : in.B;
        return k >= 0 && k < (int)ip.consts.size() ? ir::value_text(ip.consts[(size_t)k]) : std::string("?");
    }

    void walk(int h, int p, State st, int depth) {
        if (best_ok || depth > 64) return;
        while (h < (int)H.code.size()) {
            if (p >= (int)P.code.size()) return;
            const int known = st.pcmap[(size_t)h];
            if (std::getenv("RENOVICE_INLINE_DBG")) std::fprintf(stderr, "INL_AT h=%d p=%d known=%d%c", h, p, known, 10);
            if (known >= 0 && known != p) return;                    // reached twice, differently
            if (known <= -2 && -2 - known != p) return;              // a branch promised another pc
            st.pcmap[(size_t)h] = p;
            const ir::IInsn& a = HI(h);
            // RETURN Rk 1: the value must already sit in the result register; then JUMP join
            // (or the region ends here)
            if (a.name == "RETURN") {
                if (a.B != 2) return;                                    // exactly one value
                auto it = st.reg.find(a.A);
                int pr = it == st.reg.end() ? (is_param(a.A) ? st.params[(size_t)a.A].reg : -1) : it->second;
                if (pr < 0) return;
                // a value in another register is copied into the result register first
                if (p < (int)P.code.size() && PI(p).name == "MOVE" && PI(p).B == pr
                    && (st.result < 0 || PI(p).A == st.result) && PI(p).A != pr) {
                    pr = PI(p).A; ++p;
                }
                if (st.result < 0) st.result = pr; else if (st.result != pr) return;
                if (h + 1 >= (int)H.code.size()) { finish(st, p); return; }
                const ir::IInsn& j = PI(p);
                if (j.name != "JUMP") { finish(st, p); return; }       // last return falls through
                if (st.join < 0) st.join = j.target; else if (st.join != j.target) return;
                ++h; ++p; continue;
            }
            const ir::IInsn& b = PI(p);
            // a test on a parameter that is not in the caller: the argument was a constant
            if (b.name != a.name && (a.name == "JUMPIF" || a.name == "JUMPIFNOT") && is_param(a.A)
                && st.params[(size_t)a.A].reg < 0) {
                for (int truth : {1, 0}) {
                    State s2 = st;
                    s2.params[(size_t)a.A].truth = truth;
                    const bool jumps = (a.name == "JUMPIF") == (truth == 1);
                    walk(jumps ? a.target : h + 1, p, s2, depth + 1);
                }
                return;
            }
            if (std::getenv("RENOVICE_INLINE_DBG"))
                std::fprintf(stderr, "INL P%d H%d h=%d %s [%s|%u|%d,%d] p=%d %s [%s|%u|%d,%d]\n", P.index, H.index, h, a.name.c_str(), a.note.c_str(), (unsigned)a.aux, a.B, a.C, p, b.name.c_str(), b.note.c_str(), (unsigned)b.aux, b.B, b.C);
            // the caller materialises a constant argument right before it is used
            if (a.name != b.name && (b.name == "LOADN" || b.name == "LOADK" || b.name == "LOADNIL"
                                     || (b.name == "LOADB" && b.C == 0))) {
                st.kreg[b.A] = b;
                ++p;
                continue;
            }
            if (!same_static(a, b)) return;
            // loop variables are written by the loop itself: map the frame (A..A+2) and variables
            if (a.name.rfind("FORGPREP", 0) == 0 || a.name == "FORNPREP")
                for (int k = 0; k < 3 + 8; ++k) write(st, a.A + k, b.A + k);
            if (a.name == "GETUPVAL" || a.name == "SETUPVAL") {
                auto it = st.upv.find(a.B);
                if (it == st.upv.end()) st.upv[a.B] = b.B; else if (it->second != b.B) return;
            }
            if (a.name == "CALL") {
                if (a.B != b.B || a.C != b.C) return;
            }
            // registers: A is a write for most loads/ops, a read for stores/tests/calls
            std::set<int> ua, da, ub, db;
            if (!lv::register_effects(H, a, ua, da) || !lv::register_effects(P, b, ub, db)) return;
            if (std::getenv("RENOVICE_INLINE_DBG")) {
                std::fprintf(stderr, "INL_REGS uses");
                for (int r : ua) std::fprintf(stderr, " %d", r);
                std::fprintf(stderr, " |");
                for (int r : ub) std::fprintf(stderr, " %d", r);
                std::fprintf(stderr, " defs");
                for (int r : da) std::fprintf(stderr, " %d", r);
                std::fprintf(stderr, " |");
                for (int r : db) std::fprintf(stderr, " %d", r);
                std::fprintf(stderr, "%c", 10);
            }
            if (ua.size() != ub.size() || da.size() != db.size()) return;
            // pair reads in register order
            auto ia = ua.begin(); auto ib = ub.begin();
            for (; ia != ua.end(); ++ia, ++ib) if (!read(st, *ia, *ib)) return;
            ia = da.begin(); ib = db.begin();
            for (; ia != da.end(); ++ia, ++ib) write(st, *ia, *ib);
            // branch targets must map consistently (forward targets are checked on arrival)
            if (a.branch && a.target >= 0) {
                if (a.target <= h) { if (st.pcmap[(size_t)a.target] != b.target) return; }
                else pending_target(st, a.target, b.target);
            }
            ++h; ++p;
        }
        finish(st, p);
    }
    void pending_target(State& st, int ht, int pt) {
        if (ht < (int)st.pcmap.size() && st.pcmap[(size_t)ht] < 0) st.pcmap[(size_t)ht] = -2 - pt;
    }
    void finish(State& st, int p) {
        if (st.result < 0) return;
        if (st.join >= 0 && st.join != p) return;
        best.start = -1; best.end = p; best.result = st.result; best.params = st.params;
        best_ok = true;
    }
};

} // namespace inl

static int cmd_inline_scan(int argc, char** argv) {
    ir_load_namebase();
    for (int a = 2; a < argc; ++a) {
        const std::string path = argv[a];
        if (path == "--u44") { g_input_profile_u44 = true; continue; }
        const std::string b = read_de_input(path);
        if (b.empty()) continue;
        de::Module m;
        try { m = de::walk(b); } catch (...) { continue; }
        const std::vector<std::string> pool = ir::parse_pool(b);
        std::vector<ir::IProto> ps;
        for (size_t i = 0; i < m.protos.size(); ++i) ps.push_back(ir_annotate(m.protos[i], (int)i, pool, g_nb));
        for (size_t p = 0; p < ps.size(); ++p) {
            if (!ps[p].ok) continue;
            for (size_t h = 0; h < ps.size(); ++h) {
                if (h == p || !ps[h].ok || ps[h].code.size() < 4) continue;
                for (int s = 0; s < (int)ps[p].code.size(); ++s) {
                    inl::Matcher mt(ps[p], ps[h]);
                    inl::Match r;
                    if (!mt.at(s, r)) continue;
                    if (r.end - s < 4) continue;
                    std::printf("INLINE proto=%zu callee=%zu region=[%d,%d) result=R%d params=", p, h, s, r.end, r.result);
                    for (const auto& b2 : r.params) {
                        if (b2.reg >= 0) std::printf("R%d ", b2.reg);
                        else if (b2.truth >= 0) std::printf("%s ", b2.truth ? "truthy" : "falsy");
                        else if (b2.has_k) std::printf("K:%s ", b2.kload.name.c_str());
                        else std::printf("? ");
                    }
                    std::printf("\n");
                    s = r.end - 1;
                }
            }
        }
    }
    return 0;
}

namespace inl {

// Module context for the rewrite (set per module by decompile_module_source).
inline std::vector<ir::IProto>& mod_protos() { static std::vector<ir::IProto> v; return v; }
inline std::map<int, int>& root_closure_reg() { static std::map<int, int> m; return m; }   // proto -> root register
inline std::set<int>& used_callees() { static std::set<int> u; return u; }                // callees a rewrite called

inline void prepare(const de::Module& m, const std::vector<std::string>& pool, int root) {
    mod_protos().clear(); root_closure_reg().clear(); used_callees().clear();
    if (!std::getenv("RENOVICE_INLINE_CALLS")) return;
    for (size_t i = 0; i < m.protos.size(); ++i) mod_protos().push_back(ir_annotate(m.protos[i], (int)i, pool, g_nb));
    const ir::IProto& r = mod_protos()[(size_t)root];
    for (size_t pc = 0; pc < r.code.size(); ++pc) {
        const ir::IInsn& in = r.code[pc];
        int sub = -1;
        if (in.op == 0x42 && in.Bx < r.consts.size() && r.consts[in.Bx].kind == ir::KKind::Closure) sub = (int)r.consts[in.Bx].sub;
        else if (in.op == 0x16 && in.Bx < r.kids.size()) sub = (int)r.kids[in.Bx];
        if (sub < 0 || root_closure_reg().count(sub)) continue;
        // an inlinable local function: its register is never written again after the closure
        bool rewritten = false;
        for (size_t q = pc + 1; q < r.code.size() && !rewritten; ++q) {
            std::set<int> u, d; if (lv::register_effects(r, r.code[q], u, d) && d.count((int)in.A)) rewritten = true;
        }
        if (!rewritten) root_closure_reg()[sub] = in.A;
    }
}

inline ir::IInsn synth(const char* name, uint8_t op, int A, int B, int C) {
    ir::IInsn x; x.name = name; x.op = op; x.A = (uint8_t)A; x.B = (uint8_t)B; x.C = (uint8_t)C; return x;
}

// Replace every matched inlined region of `ip` by a call to `__renovice_proto_<callee>`.
inline bool rewrite(ir::IProto& ip) {
    if (mod_protos().empty() || !ip.ok) return false;
    // a selection candidate restricted to some prototypes rewrites only those: elsewhere the rewrite
    // changes prototypes the gates already accept (2026-11-13: 8 fixes each broke 3-140 others)
    if (const char* only = std::getenv("RENOVICE_INVERSE_PROTOS")) {
        bool listed = false;
        for (const char* c = only; *c;) {
            if (std::atoi(c) == ip.index) { listed = true; break; }
            while (*c && *c != ',') ++c;
            if (*c == ',') ++c;
        }
        if (!listed) return false;
    }
    bool changed = false;
    for (const auto& kv : root_closure_reg()) {
        const int callee = kv.first;
        if (callee == ip.index || callee >= (int)mod_protos().size() || !mod_protos()[(size_t)callee].ok) continue;
        const ir::IProto& H = mod_protos()[(size_t)callee];
        if (H.code.size() < 4 || H.vararg) continue;
        for (int s = 0; s < (int)ip.code.size(); ++s) {
            Matcher mt(ip, H); Match r;
            if (!mt.at(s, r)) continue;
            const int n = (int)r.params.size();
            const bool guard_only = std::getenv("RENOVICE_INLINE_RETURN_GUARD") != nullptr;
            if (guard_only) {
                if (n != 0 || H.nups != 0 || s == 0 || r.end + 1 >= (int)ip.code.size())
                    continue;
                const auto& first = ip.code[(size_t)s - 1];
                const auto& last = ip.code[(size_t)r.end];
                const auto& ret = ip.code[(size_t)r.end + 1];
                if (first.name != "JUMPIF" || first.target != r.end + 1
                    || last.name != "JUMPIFNOT" || last.A != r.result
                    || last.target != r.end + 2 || ret.name != "RETURN" || ret.B != 1)
                    continue;
            }
            bool bound = true;
            for (const auto& b : r.params) if (b.reg < 0 && b.truth < 0 && !b.has_k) bound = false;
            if (!bound || r.end - s < n + 4 || ip.maxstack + n + 1 > 250) continue;
            const bool compact = guard_only || std::getenv("RENOVICE_INLINE_CTOR_COMPACT") != nullptr;
            if (compact) {
                bool private_region = true;
                for (int q = 0; q < (int)ip.code.size() && private_region; ++q) {
                    if (q >= s && q < r.end) continue;
                    const ir::IInsn& edge = ip.code[(size_t)q];
                    if (guard_only && q < s && edge.name.rfind("FASTCALL", 0) == 0
                        && edge.off + 4 + 4 * (size_t)edge.C >= ip.code[(size_t)s].off)
                        private_region = false;
                    const int target = edge.branch ? edge.target
                        : (edge.name == "LOADB" && edge.C != 0 ? q + 1 + edge.C : -1);
                    if (target > s && (target < r.end || (!edge.branch && q < s))) private_region = false;
                }
                if (!private_region) continue;
            }
            // The default keeps the region's size in code words when possible.
            // In either form, instruction targets after it are remapped.
            int W = 0;
            for (int q = s; q < r.end; ++q) W += (ip.code[(size_t)q].wide || tc::is_de_width8(ip.code[(size_t)q].op)) ? 2 : 1;
            const bool grow = W < n + 8;            // short region: the call sequence is longer (targets are remapped by index)
            if (grow && std::getenv("RENOVICE_INLINE_NO_GROW")) continue;
            const int F = ip.maxstack;
            std::vector<ir::IInsn> seq;
            ir::IInsn g = synth("GETGLOBAL", 0x17, F, 0, 0); g.wide = true; g.aux = 0;
            g.note = "__renovice_proto_" + std::to_string(callee); seq.push_back(g);
            for (int i = 0; i < n; ++i) {
                const Binding& b = r.params[(size_t)i];
                if (b.has_k) { ir::IInsn k = b.kload; k.A = (uint8_t)(F + 1 + i); seq.push_back(k); }
                else if (b.reg >= 0) {
                    ir::IInsn arg = synth("MOVE", 0x14, F + 1 + i, b.reg, 0);
                    if (std::getenv("RENOVICE_INLINE_CTOR")) arg.note = "__renovice_inline_argument";
                    seq.push_back(arg);
                }
                else seq.push_back(synth("LOADB", 0x04, F + 1 + i, b.truth ? 1 : 0, 0));
            }
            seq.push_back(synth("CALL", 0x54, F, n + 1, 2));
            seq.push_back(synth("MOVE", 0x14, r.result, F, 0));
            int used_words = n + 5;                          // GETGLOBAL counts 2
            for (const auto& b2 : r.params) if (b2.has_k && (b2.kload.wide || tc::is_de_width8(b2.kload.op))) ++used_words;
            // fill the rest of the region's words: dead JUMPs (default; the walker renders them as
            // nothing) or, opt-in RENOVICE_INLINE_MOVE_FILLER, scratch self-MOVEs (these print as
            // `vF = vF` statements and lost IceShieldSpecter, 2026-11-13)
            const bool jump_filler = !compact && std::getenv("RENOVICE_INLINE_MOVE_FILLER") == nullptr;
            const int filler = compact ? 0 : std::max(0, W - used_words + (jump_filler ? 0 : 1));
            if (jump_filler) {
                ir::IInsn j = synth("JUMP", 0x40, 0, 0, 0); j.branch = true;
                j.Bx = (uint16_t)(int16_t)filler;            // skip the fillers: lands on r.end
                if (std::getenv("RENOVICE_INLINE_CTOR")) j.note = "__renovice_inline_padding";
                seq.push_back(j);
            }
            for (int k = 0; k < filler; ++k) {
                if (jump_filler) { ir::IInsn f2 = synth("JUMP", 0x40, 0, 0, 0); f2.branch = true; f2.Bx = 0; seq.push_back(f2); }
                else seq.push_back(synth("MOVE", 0x14, F, F, 0));
            }
            const int old_len = r.end - s, new_len = (int)seq.size(), delta = new_len - old_len;
            std::vector<ir::IInsn> code;
            for (int q = 0; q < s; ++q) code.push_back(ip.code[(size_t)q]);
            for (auto& x : seq) code.push_back(x);
            for (int q = r.end; q < (int)ip.code.size(); ++q) code.push_back(ip.code[(size_t)q]);
            for (size_t q = 0; q < code.size(); ++q) {
                code[q].idx = (int)q;
                if (code[q].branch && (int)q < s && code[q].target >= r.end) code[q].target += delta;
                else if (code[q].branch && (int)q >= s + new_len && code[q].target >= r.end) code[q].target += delta;
                else if (code[q].branch && (int)q >= s + new_len && code[q].target >= 0 && code[q].target < s) {}
            }
            // synthetic jumps: targets by index
            for (int k = 0; k < new_len; ++k) {
                ir::IInsn& x = code[(size_t)s + (size_t)k];
                if (x.name != "JUMP") continue;
                x.target = (k == new_len - filler - 1) ? s + new_len : s + k + 1;
            }
            if (guard_only || (compact && std::getenv("RENOVICE_INLINE_REPACK_BRANCHES"))) {
                // The CFG reader reserializes the IR using word offsets.
                // Moving a target index also requires moving its byte displacement.
                size_t offset = 0;
                for (auto& in : code) {
                    in.off = offset;
                    offset += in.wide ? 8 : 4;
                }
                bool offsets_valid = true;
                for (auto& in : code) {
                    if (!in.branch) continue;
                    if (in.target < 0 || in.target > (int)code.size()) {
                        offsets_valid = false;
                        break;
                    }
                    const size_t target = in.target == (int)code.size() ? offset : code[(size_t)in.target].off;
                    const auto words = (static_cast<int64_t>(target) - static_cast<int64_t>(in.off) - 4) / 4;
                    if (words < INT16_MIN || words > INT16_MAX) {
                        offsets_valid = false;
                        break;
                    }
                    in.Bx = static_cast<uint16_t>(static_cast<int16_t>(words));
                }
                if (!offsets_valid) continue;
            }
            const int end_new = s + new_len;
            if (std::getenv("RENOVICE_INLINE_TRACE")) {
                auto words = [](const std::vector<ir::IInsn>& c, int from, int to) {
                    int w = 0; for (int q = from; q < to; ++q) w += c[(size_t)q].wide ? 2 : 1; return w; };
                std::fprintf(stderr, "INLINE_WORDS W=%d old=%d new=%d%c", W, words(ip.code, s, r.end), words(code, s, s + new_len), 10);
                for (int q = s; q < r.end; ++q)
                    std::fprintf(stderr, "  old %d %s op=%d wide=%d tbl=%d%c", q, ip.code[(size_t)q].name.c_str(), ip.code[(size_t)q].op,
                                 ip.code[(size_t)q].wide ? 1 : 0, tc::is_de_width8(ip.code[(size_t)q].op) ? 1 : 0, 10);
            }
            ip.maxstack += n + 1;
            ip.code.swap(code);
            r.end = end_new;
            if (std::getenv("RENOVICE_INLINE_TRACE"))
                std::fprintf(stderr, "INLINE_REWRITE proto=%d callee=%d region=[%d,%d)%c", ip.index, callee, s, r.end, 10);
            changed = true;
            used_callees().insert(callee);
            s = r.end - 1;
        }
    }
    return changed;
}

// Read the root binding while closure placeholders still carry prototype
// identity. Register canonicalization can rename the rendered declaration.
inline std::map<int, int> rendered_root_bindings(const std::string& src) {
    auto bindings = root_closure_reg();
    if (!std::getenv("RENOVICE_INLINE_RENDERED_BINDING")) return bindings;
    for (auto& kv : bindings) {
        const std::string literal = " = function<" + std::to_string(kv.first);
        int found = -1;
        for (size_t pos = src.find(literal); pos != std::string::npos;
             pos = src.find(literal, pos + literal.size())) {
            const size_t after = pos + literal.size();
            if (after >= src.size() || (src[after] != '>' && src[after] != '|')) continue;
            const size_t newline = src.rfind('\n', pos);
            if (newline == std::string::npos || src.compare(newline + 1, 2, "  ") != 0) continue;
            size_t name = newline + 3;
            if (src.compare(name, 6, "local ") == 0) name += 6;
            if (name + 1 >= pos || src[name] != 'v') continue;
            const size_t end_digits = src.find_first_not_of("0123456789", name + 1);
            if (end_digits != pos || pos - name > 4) continue;
            if (found >= 0) { found = -1; break; }
            found = std::atoi(src.c_str() + name + 1);
        }
        if (found >= 0) kv.second = found;
    }
    return bindings;
}

// After the module text is assembled: the placeholder becomes the root local holding the closure.
inline void resolve(std::string& src, const std::map<int, int>& bindings) {
    // Luau inlines a call only through a local initialised with the function and never written
    // again (Compiler getFunctionExpr: !written && init). The root reuses its registers, so the
    // callee's closure store becomes its own declaration: `local vR = function(`. prepare()
    // guarantees that store is the register's last write, so the shadowing local holds every
    // later read. Opt-in RENOVICE_INLINE_LOCAL_DECL (a selection candidate): declaring the local
    // can also let upstream inline calls DE kept (IceShieldSpecter), so it competes, never default.
    // Luau allows 200 locals per function: each shadowing declaration adds one root local, so
    // declarations stop where the root's own local list leaves no room (ChatRedux, HudRedux)
    int room = 0;
    {
        const size_t at = src.find("\n  local v");
        if (at != std::string::npos) {
            const size_t eol = src.find('\n', at + 1);
            const std::string decl = src.substr(at, eol == std::string::npos ? std::string::npos : eol - at);
            room = 190 - (1 + (int)std::count(decl.begin(), decl.end(), ','));
        }
    }
    if (std::getenv("RENOVICE_INLINE_LOCAL_DECL"))
        for (int callee : used_callees()) {
            if (room-- <= 0) break;
            const auto it = bindings.find(callee);
            if (it == bindings.end()) continue;
            const std::string pat = "\n  v" + std::to_string(it->second) + " = function(";
            const size_t at = src.rfind(pat);
            if (at != std::string::npos) src.insert(at + 3, "local ");
        }
    for (const auto& kv : bindings) {
        const std::string ph = "__renovice_proto_" + std::to_string(kv.first);
        const std::string nm = "v" + std::to_string(kv.second);
        for (size_t at = src.find(ph); at != std::string::npos; at = src.find(ph, at + nm.size())) {
            const size_t e = at + ph.size();
            if (e < src.size() && (std::isalnum((unsigned char)src[e]) || src[e] == '_')) { at = e; continue; }
            // a direct call is written `(vR)(...)`: the compiler inlines only that form
            // (RenoviceInlineGroupedOnly), so exactly the calls DE inlined are inlined again
            const bool direct = e < src.size() && src[e] == '(';
            src.replace(at, ph.size(), direct ? "(" + nm + ")" : nm);
            if (direct) at += 2;
        }
    }
}

} // namespace inl
