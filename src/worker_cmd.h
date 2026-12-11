#pragma once
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <string>
#include <vector>

// RAII virtual memory-file entry in g_mem_files (read_file() serves these directly from RAM).
struct ScopedMemFile {
    std::string key;
    ScopedMemFile(std::string k, const std::string& data) : key(std::move(k)) {
        g_mem_files[key] = data;
    }
    ScopedMemFile(std::string k, std::string&& data) : key(std::move(k)) {
        g_mem_files[key] = std::move(data);
    }
    ~ScopedMemFile() {
        g_mem_files.erase(key);
    }
};

// Capture fd 1 (stdout) into a RAM-backed DELETE_ON_CLOSE temporary file handle so any
// std::printf output from cmd_cfg_identity / cmd_const_identity / cmd_dataflow_identity is
// captured with zero pipe-buffer deadlocks and zero OneDrive disk thrashing.
struct ScopedStdoutCapture {
    int saved_fd = -1;
    int cap_fd = -1;
    bool active = false;

    ScopedStdoutCapture() {
        std::fflush(stdout);
        char tmp_dir[MAX_PATH];
        DWORD n = GetTempPathA(MAX_PATH, tmp_dir);
        if (n == 0 || n >= MAX_PATH) return;
        static uint64_t seq = 0;
        std::string tmp_path = std::string(tmp_dir) + "_drcap_"
            + std::to_string((unsigned long long)GetCurrentProcessId()) + "_"
            + std::to_string((unsigned long long)(++seq)) + ".tmp";
        HANDLE h = CreateFileA(
            tmp_path.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        cap_fd = _open_osfhandle((intptr_t)h, _O_RDWR | _O_BINARY);
        if (cap_fd < 0) {
            CloseHandle(h);
            return;
        }
        saved_fd = _dup(1);
        if (saved_fd < 0) {
            _close(cap_fd);
            cap_fd = -1;
            return;
        }
        if (_dup2(cap_fd, 1) != 0) {
            _close(saved_fd);
            _close(cap_fd);
            saved_fd = -1;
            cap_fd = -1;
            return;
        }
        active = true;
    }

    std::string finish() {
        if (!active) return {};
        std::fflush(stdout);
        _dup2(saved_fd, 1);
        _close(saved_fd);
        saved_fd = -1;
        active = false;
        std::string out;
        _lseeki64(cap_fd, 0, SEEK_SET);
        char buf[8192];
        for (;;) {
            int r = _read(cap_fd, buf, (unsigned int)sizeof(buf));
            if (r <= 0) break;
            out.append(buf, (size_t)r);
        }
        _close(cap_fd);
        cap_fd = -1;
        return out;
    }

    ~ScopedStdoutCapture() {
        if (active) {
            std::fflush(stdout);
            _dup2(saved_fd, 1);
            _close(saved_fd);
        }
        if (cap_fd >= 0) _close(cap_fd);
    }
};

// Direct CreateProcessA without cmd.exe — captures merged stdout+stderr over an anonymous pipe.
static int spawn_exe_direct(const std::string& exe_path, const std::string& args, std::string* captured_out = nullptr) {
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = wr;
    si.hStdError = wr;

    PROCESS_INFORMATION pi = {};
    std::string cmdline = "\"" + exe_path + "\" " + args;
    std::vector<char> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back('\0');

    BOOL ok = CreateProcessA(
        exe_path.c_str(),
        mutable_cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }

    std::string out;
    char buf[8192];
    DWORD got = 0;
    while (ReadFile(rd, buf, (DWORD)sizeof(buf), &got, nullptr) && got > 0) {
        if (captured_out) out.append(buf, got);
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (captured_out) *captured_out = std::move(out);
    return (int)exit_code;
}

// Pure in-memory recompile: Luau source text -> DE container bytes (U45 / U44 / U43-routed).
// Saves & restores every recompile-related global so repeated calls in one process are isolated.
static bool recompile_source_to_de_bytes(
    const std::string& source,
    const std::string& source_label,
    bool is_u45,
    std::string& out_de_body,
    std::string& err,
    bool reset_aliases = false) {

    const uint32_t saved_seed = de::active_namehash_seed;
    const bool saved_raw = de::raw_source_hashes;
    const auto saved_imports = tc::import_class_overrides;
    const auto saved_shared = sp::shared_proto_lines();
    const auto saved_aliases = reset_aliases ? de::source_aliases : std::map<uint32_t, uint32_t>{};

    struct RestoreGuard {
        uint32_t seed;
        bool raw;
        std::map<std::string, std::string> imports;
        std::map<unsigned int, int> shared;
        bool restore_aliases;
        std::map<uint32_t, uint32_t> aliases;
        ~RestoreGuard() {
            de::active_namehash_seed = seed;
            de::raw_source_hashes = raw;
            tc::import_class_overrides = std::move(imports);
            sp::shared_proto_lines() = std::move(shared);
            if (restore_aliases) de::source_aliases = std::move(aliases);
        }
    } guard{saved_seed, saved_raw, saved_imports, saved_shared, reset_aliases, saved_aliases};

    if (reset_aliases) de::source_aliases.clear();
    de::raw_source_hashes = false;
    de::active_namehash_seed = is_u45 ? de::NAMEHASH_SEED_U45 : de::NAMEHASH_SEED_U44;
    tc::import_class_overrides.clear();
    sp::shared_proto_lines().clear();

    if (source.empty()) {
        err = "empty source";
        return false;
    }

    std::set<std::string> hashed_globals, hashed_fields;
    try {
        if (de::input_profile_routing_enabled() && de::source_aliases.empty()) {
            uint32_t declared = 0;
            if (tc::parse_name_hash_seed_directive(source, declared) && declared == de::NAMEHASH_SEED_2026_06_19) {
                de::active_namehash_seed = de::NAMEHASH_SEED_2026_06_19;
            }
        }
        hashed_globals = tc::parse_hashed_global_directives(source);
        hashed_fields = tc::parse_hashed_field_directives(source);
        uint32_t declared_seed = 0;
        if (tc::parse_name_hash_seed_directive(source, declared_seed)) {
            if (declared_seed != de::active_namehash_seed) {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "source declares name-hash seed %08x but target is %08x",
                              declared_seed, de::active_namehash_seed);
                err = buf;
                return false;
            }
            if (!de::source_aliases.empty()) {
                err = "raw-hash source must not be combined with a source alias map";
                return false;
            }
            de::raw_source_hashes = true;
        }
        tc::import_class_overrides = tc::parse_import_class_directives(source);
        sp::shared_proto_lines() = sp::parse_shared_proto_markers(source);
    } catch (const std::exception& e) {
        err = std::string("source metadata error: ") + e.what();
        return false;
    }

    std::string bc = compile_luau_source(source, source_label, err);
    if (bc.empty()) {
        if (err.empty()) err = "luau compile failed";
        return false;
    }

    try {
        std::string de_body = tc::transcode(bc, hashed_globals, hashed_fields);
        if (de::active_namehash_seed == de::NAMEHASH_SEED_U45)
            de_body = de::change_build_profile_u45(de_body, true);
        else if (de::active_namehash_seed == de::NAMEHASH_SEED_U44)
            de_body = de::change_build_profile(de_body, true);
        // Offline load sanity check (same as cmd_recompile).
        (void)de::walk(de_body);
        out_de_body = std::move(de_body);
        return true;
    } catch (const std::exception& e) {
        err = std::string("transcode/walk error: ") + e.what();
        return false;
    }
}

// Run all 3 identity gates (cfg, const, dataflow) directly in-process and capture stdout.
static std::string identity_all_inproc(
    const std::string& stock_key,
    const std::string& cand_key,
    bool is_u45) {

    std::string flag = is_u45 ? "--u45" : "--u44";
    std::string a0 = "derecomp";
    std::string m_cfg = "cfg-identity";
    std::string m_con = "const-identity";
    std::string m_df = "dataflow-identity";
    std::string s_arg = stock_key;
    std::string c_arg = cand_key;

    char* argv_cfg[5] = {a0.data(), m_cfg.data(), s_arg.data(), c_arg.data(), flag.data()};
    char* argv_con[5] = {a0.data(), m_con.data(), s_arg.data(), c_arg.data(), flag.data()};
    char* argv_df[5]  = {a0.data(), m_df.data(),  s_arg.data(), c_arg.data(), flag.data()};

    ScopedStdoutCapture cap;
    cmd_cfg_identity(5, argv_cfg);
    std::fflush(stdout);
    cmd_const_identity(5, argv_con);
    std::fflush(stdout);
    cmd_dataflow_identity(5, argv_df);
    std::fflush(stdout);
    return cap.finish();
}

// Binary-safe length-prefixed persistent worker mode (`derecomp.exe worker`).
// Protocol on stdin / duplicated-stdout (little-endian uint32 lengths):
//   Request:  u32 op_len, op | u32 flags | u32 a1_len, a1 | u32 a2_len, a2 | u32 a3_len, a3
//   Response: u32 status     | u32 p1_len, p1 | u32 p2_len, p2
namespace worker_proto {

static bool read_exact(FILE* f, void* dst, size_t n) {
    return n == 0 || std::fread(dst, 1, n, f) == n;
}
static bool read_u32(FILE* f, uint32_t& v) {
    return read_exact(f, &v, 4);
}
static bool read_bytes(FILE* f, std::string& s) {
    uint32_t n = 0;
    if (!read_u32(f, n)) return false;
    s.resize(n);
    return n == 0 || read_exact(f, s.data(), n);
}
static bool write_u32(FILE* f, uint32_t v) {
    return std::fwrite(&v, 1, 4, f) == 4;
}
static bool write_bytes(FILE* f, const std::string& s) {
    uint32_t n = (uint32_t)s.size();
    return write_u32(f, n) && (n == 0 || std::fwrite(s.data(), 1, n, f) == n);
}
static bool send_resp(FILE* f, uint32_t status, const std::string& p1, const std::string& p2) {
    bool ok = write_u32(f, status) && write_bytes(f, p1) && write_bytes(f, p2);
    std::fflush(f);
    return ok;
}

} // namespace worker_proto

static int cmd_worker() {
    // Isolate protocol output from stdout fd 1 so stray printf calls never corrupt framing.
    std::fflush(stdout);
    int proto_fd = _dup(1);
    if (proto_fd < 0) return 1;
    FILE* nul_fp = std::fopen("NUL", "wb");
    if (nul_fp) {
        _dup2(_fileno(nul_fp), 1);
        std::fclose(nul_fp);
    }
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(proto_fd, _O_BINARY);
    FILE* proto_out = _fdopen(proto_fd, "wb");
    if (!proto_out) return 1;

    char self_buf[MAX_PATH];
    DWORD self_len = GetModuleFileNameA(nullptr, self_buf, MAX_PATH);
    const std::string self_exe(self_buf, self_len);

    char tmp_dir[MAX_PATH];
    GetTempPathA(MAX_PATH, tmp_dir);
    uint64_t req_seq = 0;

    std::string op, a1, a2, a3;
    uint32_t flags = 0;
    while (worker_proto::read_bytes(stdin, op)) {
        if (!worker_proto::read_u32(stdin, flags)
            || !worker_proto::read_bytes(stdin, a1)
            || !worker_proto::read_bytes(stdin, a2)
            || !worker_proto::read_bytes(stdin, a3)) {
            break;
        }
        ++req_seq;
        const bool is_u45 = (flags & 1u) != 0;
        const bool ret_bc = (flags & 2u) != 0;
        const bool a1_is_bytes = (flags & 4u) != 0;
        const bool a2_is_bytes = (flags & 8u) != 0;

        if (op == "QUIT") {
            worker_proto::send_resp(proto_out, 0, "BYE", "");
            break;
        }
        if (op == "PING") {
            worker_proto::send_resp(proto_out, 0, "PONG", "");
            continue;
        }
        if (op == "RECOMPILE") {
            // a1 = source text, a2 = optional label
            std::string de_body, err;
            const std::string label = a2.empty() ? "<mem.luau>" : a2;
            bool ok = recompile_source_to_de_bytes(a1, label, is_u45, de_body, err, true);
            worker_proto::send_resp(proto_out, ok ? 0u : 1u, ok ? de_body : std::string(), ok ? std::string() : err);
            continue;
        }
        if (op == "IDENTITY_ALL") {
            // a1 = ref path (or bytes if bit 2 set), a2 = cand path (or bytes if bit 3 set)
            std::string ref_key = a1;
            std::string cand_key = a2;
            std::unique_ptr<ScopedMemFile> ref_mem, cand_mem;
            if (a1_is_bytes) {
                ref_key = "@mem:ref.lua_B";
                ref_mem = std::make_unique<ScopedMemFile>(ref_key, a1);
            }
            if (a2_is_bytes) {
                cand_key = "@mem:cand.lua_B";
                cand_mem = std::make_unique<ScopedMemFile>(cand_key, a2);
            }
            std::string report = identity_all_inproc(ref_key, cand_key, is_u45);
            worker_proto::send_resp(proto_out, 0u, report, "");
            continue;
        }
        if (op == "RECOMPILE_AND_GATE") {
            // a1 = source text, a2 = ref path (or bytes if bit 3 set), a3 = optional label
            std::string de_body, err;
            const std::string label = a3.empty() ? "<mem.luau>" : a3;
            bool ok = recompile_source_to_de_bytes(a1, label, is_u45, de_body, err, true);
            if (!ok) {
                worker_proto::send_resp(proto_out, 1u, "", err);
                continue;
            }
            std::string ref_key = a2;
            std::unique_ptr<ScopedMemFile> ref_mem;
            if (a2_is_bytes) {
                ref_key = "@mem:ref.lua_B";
                ref_mem = std::make_unique<ScopedMemFile>(ref_key, a2);
            }
            ScopedMemFile cand_mem("@mem:cand.lua_B", de_body);
            std::string report = identity_all_inproc(ref_key, "@mem:cand.lua_B", is_u45);
            worker_proto::send_resp(proto_out, 0u, ret_bc ? de_body : std::string(), report);
            continue;
        }
        if (op == "DECOMPILE_AND_GATE") {
            // a1 = stock path; runs isolated decompile-mod-u45/u44 via direct CreateProcessA (no cmd.exe),
            // then compiles and gates 100% in RAM!
            std::string tmp_src = std::string(tmp_dir) + "_drw_"
                + std::to_string((unsigned long long)GetCurrentProcessId()) + "_"
                + std::to_string((unsigned long long)req_seq) + ".luau";
            const std::string dec_cmd = std::string(is_u45 ? "decompile-mod-u45" : "decompile-mod-u44")
                + " \"" + a1 + "\" \"" + tmp_src + "\"";
            std::string dec_out;
            int rc = spawn_exe_direct(self_exe, dec_cmd, &dec_out);
            std::string source = read_file(tmp_src);
            std::error_code ec;
            fs::remove(long_path(tmp_src), ec);
            if (rc != 0 || source.empty()) {
                worker_proto::send_resp(proto_out, 2u, "", "decompile failed: " + dec_out.substr(0, 300));
                continue;
            }
            std::string de_body, err;
            if (!recompile_source_to_de_bytes(source, a1, is_u45, de_body, err, true)) {
                worker_proto::send_resp(proto_out, 3u, "", "recompile failed: " + err);
                continue;
            }
            std::string stock_bytes = read_file(a1);
            ScopedMemFile stock_mem("@mem:stock.lua_B", stock_bytes);
            ScopedMemFile cand_mem("@mem:cand.lua_B", de_body);
            std::string report = identity_all_inproc("@mem:stock.lua_B", "@mem:cand.lua_B", is_u45);
            worker_proto::send_resp(proto_out, 0u, ret_bc ? source : std::string(), report);
            continue;
        }

        worker_proto::send_resp(proto_out, 99u, "", "unknown op: " + op);
    }

    std::fclose(proto_out);
    return 0;
}
