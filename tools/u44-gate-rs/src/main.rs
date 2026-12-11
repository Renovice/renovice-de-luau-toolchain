use std::collections::{BTreeMap, HashMap};
use std::env;
use std::fs;
use std::io::{BufReader, BufWriter, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, ChildStdout, Command, Stdio};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::Instant;

struct Args {
    stock: PathBuf,
    exe: PathBuf,
    baseline: PathBuf,
    mode: String,
    list_file: Option<PathBuf>,
    out_tsv: Option<PathBuf>,
    cache_dir: PathBuf,
    no_cache: bool,
    jobs: usize,
    dataflow: bool,
    cfg_debug: bool,
    u45: bool,
}

#[derive(Clone, Default)]
struct BaseRow {
    const_pass: bool,
    cfg_pass: bool,
}

#[derive(Clone, Default)]
struct ModResult {
    module: String,
    stock_hash: String,
    decompile: bool,
    recompile: bool,
    const_pass: bool,
    cfg_pass: bool,
    df_pass: bool,
    cfg_classes: String,
    df_classes: String,
    error: String,
    reject_reasons: BTreeMap<String, usize>,
}

fn default_cache_dir() -> PathBuf {
    if let Ok(local) = env::var("LOCALAPPDATA") {
        PathBuf::from(local).join("renovice-cache").join("gate-v1")
    } else {
        env::temp_dir().join("renovice-cache").join("gate-v1")
    }
}

// Fast dependency-free SHA-256 (FIPS 180-4) for exact content-addressed caching.
fn sha256_hex(data: &[u8]) -> String {
    const K: [u32; 64] = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    ];
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    ];
    let bit_len = (data.len() as u64).wrapping_mul(8);
    let mut buf = Vec::with_capacity(((data.len() + 9 + 63) / 64) * 64);
    buf.extend_from_slice(data);
    buf.push(0x80);
    while (buf.len() % 64) != 56 {
        buf.push(0);
    }
    buf.extend_from_slice(&bit_len.to_be_bytes());
    for chunk in buf.chunks_exact(64) {
        let mut w = [0u32; 64];
        for i in 0..16 {
            w[i] = u32::from_be_bytes([chunk[i * 4], chunk[i * 4 + 1], chunk[i * 4 + 2], chunk[i * 4 + 3]]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }
        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh] = h;
        for i in 0..64 {
            let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
            let ch = (e & f) ^ ((!e) & g);
            let t1 = hh.wrapping_add(s1).wrapping_add(ch).wrapping_add(K[i]).wrapping_add(w[i]);
            let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
            let maj = (a & b) ^ (a & c) ^ (b & c);
            let t2 = s0.wrapping_add(maj);
            hh = g;
            g = f;
            f = e;
            e = d.wrapping_add(t1);
            d = c;
            c = b;
            b = a;
            a = t1.wrapping_add(t2);
        }
        h[0] = h[0].wrapping_add(a);
        h[1] = h[1].wrapping_add(b);
        h[2] = h[2].wrapping_add(c);
        h[3] = h[3].wrapping_add(d);
        h[4] = h[4].wrapping_add(e);
        h[5] = h[5].wrapping_add(f);
        h[6] = h[6].wrapping_add(g);
        h[7] = h[7].wrapping_add(hh);
    }
    let mut out = String::with_capacity(64);
    for v in h {
        use std::fmt::Write as _;
        let _ = write!(out, "{:08x}", v);
    }
    out
}

fn parse_args() -> Args {
    let mut stock = PathBuf::from("work/stock-2026.10.22.13.12");
    let mut exe = PathBuf::from("bin/derecomp.exe");
    let mut baseline = PathBuf::from("work/results-u44-baseline.tsv");
    let mut mode = String::from("all");
    let mut list_file = None;
    let mut out_tsv = None;
    let mut cache_dir = default_cache_dir();
    let mut no_cache = false;
    let mut jobs = thread::available_parallelism().map(|n| n.get()).unwrap_or(8);
    let mut dataflow = false;
    let mut cfg_debug = false;
    let mut u45 = false;

    let mut it = env::args().skip(1);
    while let Some(a) = it.next() {
        match a.as_str() {
            "--stock" => stock = PathBuf::from(it.next().expect("--stock value")),
            "--exe" => exe = PathBuf::from(it.next().expect("--exe value")),
            "--baseline" => baseline = PathBuf::from(it.next().expect("--baseline value")),
            "--mode" => mode = it.next().expect("--mode value"),
            "--list" => list_file = Some(PathBuf::from(it.next().expect("--list value"))),
            "--out-tsv" => out_tsv = Some(PathBuf::from(it.next().expect("--out-tsv value"))),
            "--cache-dir" => cache_dir = PathBuf::from(it.next().expect("--cache-dir value")),
            "--no-cache" => no_cache = true,
            "--jobs" | "-j" => jobs = it.next().expect("--jobs value").parse().expect("jobs usize"),
            "--dataflow" => dataflow = true,
            "--cfg-debug" => cfg_debug = true,
            "--u45" => u45 = true,
            other => panic!("Unknown arg: {}", other),
        }
    }
    Args { stock, exe, baseline, mode, list_file, out_tsv, cache_dir, no_cache, jobs, dataflow, cfg_debug, u45 }
}

fn load_baseline(path: &Path) -> HashMap<String, BaseRow> {
    let mut map = HashMap::new();
    let Ok(text) = fs::read_to_string(path) else { return map; };
    for (idx, line) in text.lines().enumerate() {
        if idx == 0 || line.trim().is_empty() { continue; }
        let cols: Vec<&str> = line.split('\t').collect();
        if cols.len() >= 15 {
            map.insert(cols[0].to_string(), BaseRow {
                const_pass: cols[7] == "PASS",
                cfg_pass: cols[14] == "PASS",
            });
        }
    }
    map
}

fn load_cache(path: &Path) -> HashMap<String, ModResult> {
    let mut map = HashMap::new();
    let Ok(text) = fs::read_to_string(path) else { return map; };
    for (idx, line) in text.lines().enumerate() {
        if idx == 0 || line.trim().is_empty() { continue; }
        let cols: Vec<&str> = line.split('\t').collect();
        if cols.len() >= 10 {
            let key = format!("{}|{}", cols[0], cols[1]);
            map.insert(key, ModResult {
                module: cols[0].to_string(),
                stock_hash: cols[1].to_string(),
                decompile: cols[2] == "true",
                recompile: cols[3] == "true",
                const_pass: cols[4] == "true",
                cfg_pass: cols[5] == "true",
                df_pass: cols[6] == "true",
                cfg_classes: cols[7].to_string(),
                df_classes: cols[8].to_string(),
                error: cols[9].to_string(),
                reject_reasons: BTreeMap::new(),
            });
        }
    }
    map
}

fn save_cache(path: &Path, rows: &[ModResult]) {
    if let Some(parent) = path.parent() {
        let _ = fs::create_dir_all(parent);
    }
    let mut by_key: BTreeMap<String, &ModResult> = BTreeMap::new();
    for r in rows {
        if !r.stock_hash.is_empty() {
            by_key.insert(format!("{}|{}", r.module, r.stock_hash), r);
        }
    }
    let mut buf = String::from("module\tstock_sha256\tdecompile\trecompile\tconst\tcfg\tdf\tcfg_classes\tdf_classes\terror\n");
    for r in by_key.values() {
        buf.push_str(&format!(
            "{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\n",
            r.module, r.stock_hash, r.decompile, r.recompile, r.const_pass, r.cfg_pass, r.df_pass,
            r.cfg_classes, r.df_classes, r.error.replace('\t', " ").replace('\n', " ")
        ));
    }
    let tmp = path.with_extension("tsv.tmp");
    if fs::write(&tmp, &buf).is_ok() {
        let _ = fs::rename(&tmp, path);
    }
}

struct DerecompWorker {
    child: Child,
    stdin: BufWriter<ChildStdin>,
    stdout: BufReader<ChildStdout>,
}

impl DerecompWorker {
    fn spawn(exe: &Path) -> Result<Self, String> {
        let mut cmd = Command::new(exe);
        cmd.arg("worker")
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::null());
        let mut child = cmd.spawn().map_err(|e| format!("spawn worker failed: {e}"))?;
        let stdin = BufWriter::new(child.stdin.take().ok_or("no worker stdin")?);
        let stdout = BufReader::new(child.stdout.take().ok_or("no worker stdout")?);
        Ok(Self { child, stdin, stdout })
    }

    fn write_bytes(w: &mut BufWriter<ChildStdin>, b: &[u8]) -> std::io::Result<()> {
        w.write_all(&(b.len() as u32).to_le_bytes())?;
        w.write_all(b)
    }

    fn read_u32(r: &mut BufReader<ChildStdout>) -> std::io::Result<u32> {
        let mut buf = [0u8; 4];
        r.read_exact(&mut buf)?;
        Ok(u32::from_le_bytes(buf))
    }

    fn read_bytes(r: &mut BufReader<ChildStdout>) -> std::io::Result<Vec<u8>> {
        let n = Self::read_u32(r)? as usize;
        let mut buf = vec![0u8; n];
        if n > 0 {
            r.read_exact(&mut buf)?;
        }
        Ok(buf)
    }

    fn call(
        &mut self,
        op: &str,
        flags: u32,
        a1: &[u8],
        a2: &[u8],
        a3: &[u8],
    ) -> Result<(u32, Vec<u8>, Vec<u8>), String> {
        Self::write_bytes(&mut self.stdin, op.as_bytes()).map_err(|e| format!("write op: {e}"))?;
        self.stdin.write_all(&flags.to_le_bytes()).map_err(|e| format!("write flags: {e}"))?;
        Self::write_bytes(&mut self.stdin, a1).map_err(|e| format!("write a1: {e}"))?;
        Self::write_bytes(&mut self.stdin, a2).map_err(|e| format!("write a2: {e}"))?;
        Self::write_bytes(&mut self.stdin, a3).map_err(|e| format!("write a3: {e}"))?;
        self.stdin.flush().map_err(|e| format!("flush: {e}"))?;

        let status = Self::read_u32(&mut self.stdout).map_err(|e| format!("read status: {e}"))?;
        let p1 = Self::read_bytes(&mut self.stdout).map_err(|e| format!("read p1: {e}"))?;
        let p2 = Self::read_bytes(&mut self.stdout).map_err(|e| format!("read p2: {e}"))?;
        Ok((status, p1, p2))
    }
}

impl Drop for DerecompWorker {
    fn drop(&mut self) {
        let _ = self.call("QUIT", 0, b"", b"", b"");
        let _ = self.child.wait();
    }
}

fn parse_identity_report(report: &str, res: &mut ModResult) {
    for line in report.lines() {
        if line.starts_with("CFG_IDENTITY ") {
            res.cfg_pass = line.contains("verdict=PASS");
        } else if line.starts_with("CONST_IDENTITY ") {
            res.const_pass = line.contains("verdict=PASS");
        } else if line.starts_with("DATAFLOW_IDENTITY ") {
            res.df_pass = line.contains("verdict=PASS");
        } else if let Some(rest) = line.strip_prefix("CFG_CLASSES ") {
            res.cfg_classes = rest.trim().to_string();
        } else if let Some(rest) = line.strip_prefix("DF_CLASSES ") {
            res.df_classes = rest.trim().to_string();
        }
    }
}

fn eval_module_worker(
    worker: &mut Option<DerecompWorker>,
    exe: &Path,
    stock_path: &Path,
    stock_hash: String,
    u45: bool,
) -> ModResult {
    let module = stock_path.file_name().unwrap().to_string_lossy().into_owned();
    let mut res = ModResult { module, stock_hash, ..Default::default() };
    let stock_s = stock_path.to_string_lossy().into_owned();
    let flags = if u45 { 1u32 } else { 0u32 };

    for attempt in 0..2 {
        if worker.is_none() {
            match DerecompWorker::spawn(exe) {
                Ok(w) => *worker = Some(w),
                Err(e) => {
                    res.error = e;
                    return res;
                }
            }
        }
        let call_res = worker
            .as_mut()
            .unwrap()
            .call("DECOMPILE_AND_GATE", flags, stock_s.as_bytes(), b"", b"");
        match call_res {
            Ok((0, _p1, p2)) => {
                res.decompile = true;
                res.recompile = true;
                let report = String::from_utf8_lossy(&p2);
                parse_identity_report(&report, &mut res);
                return res;
            }
            Ok((2, _p1, p2)) => {
                res.decompile = false;
                res.error = String::from_utf8_lossy(&p2).into_owned();
                return res;
            }
            Ok((3, _p1, p2)) => {
                res.decompile = true;
                res.recompile = false;
                res.error = String::from_utf8_lossy(&p2).into_owned();
                return res;
            }
            Ok((code, _p1, p2)) => {
                res.error = format!("worker status {}: {}", code, String::from_utf8_lossy(&p2));
                return res;
            }
            Err(e) => {
                *worker = None;
                if attempt == 1 {
                    res.error = format!("worker ipc error: {e}");
                    return res;
                }
            }
        }
    }
    res
}

fn run_cmd_legacy(exe: &Path, args: &[&str], env_cfg_debug: bool) -> (bool, String, String) {
    let mut cmd = Command::new(exe);
    cmd.args(args).stdout(Stdio::piped()).stderr(Stdio::piped());
    if env_cfg_debug {
        cmd.env("RENOVICE_CFG_FOR_DEBUG", "1");
    }
    match cmd.output() {
        Ok(out) => (
            out.status.success(),
            String::from_utf8_lossy(&out.stdout).into_owned(),
            String::from_utf8_lossy(&out.stderr).into_owned(),
        ),
        Err(e) => (false, String::new(), format!("spawn error: {}", e)),
    }
}

fn eval_module_cfg_debug(
    stock_path: &Path,
    stock_hash: String,
    exe: &Path,
    tmp_root: &Path,
    idx: usize,
    u45: bool,
) -> ModResult {
    let module = stock_path.file_name().unwrap().to_string_lossy().into_owned();
    let mut res = ModResult { module, stock_hash, ..Default::default() };
    let work = tmp_root.join(format!("m_{}", idx));
    let _ = fs::create_dir_all(&work);
    let s1 = work.join("s1.luau");
    let b1 = work.join("b1.lua_B");

    let stock_s = stock_path.to_string_lossy().into_owned();
    let s1_s = s1.to_string_lossy().into_owned();
    let b1_s = b1.to_string_lossy().into_owned();
    let dec_cmd = if u45 { "decompile-mod-u45" } else { "decompile-mod-u44" };
    let rec_cmd = if u45 { "recompile-u45" } else { "recompile-u44" };
    let gate_flag = if u45 { "--u45" } else { "--u44" };

    let (ok, _out, err) = run_cmd_legacy(exe, &[dec_cmd, &stock_s, &s1_s], true);
    for line in err.lines() {
        if let Some(pos) = line.find("reason=") {
            let rest = &line[pos + 7..];
            let reason = rest.split_whitespace().next().unwrap_or("");
            if !reason.is_empty() && reason != "NO_LOOPS_OR_GRAPH" {
                let tag = if line.contains("CFG_FOR_RENDER_REJECT") {
                    format!("RENDER:{}", reason)
                } else if line.contains("CFG_DISPATCH_REJECT") {
                    format!("DISPATCH:{}", reason)
                } else {
                    format!("SETUP:{}", reason)
                };
                *res.reject_reasons.entry(tag).or_insert(0) += 1;
            }
        }
    }
    res.decompile = ok && s1.exists();
    if !res.decompile {
        res.error = format!("decompile failed: {}", err.chars().take(200).collect::<String>());
        let _ = fs::remove_dir_all(&work);
        return res;
    }
    let (ok, _out, err) = run_cmd_legacy(exe, &[rec_cmd, &s1_s, &b1_s], false);
    res.recompile = ok && b1.exists();
    if !res.recompile {
        res.error = format!("recompile failed: {}", err.chars().take(200).collect::<String>());
        let _ = fs::remove_dir_all(&work);
        return res;
    }
    let (_, out, _) = run_cmd_legacy(exe, &["identity-all", &stock_s, &b1_s, gate_flag], false);
    parse_identity_report(&out, &mut res);
    let _ = fs::remove_dir_all(&work);
    res
}

fn main() {
    let args = parse_args();
    let t0 = Instant::now();
    let baseline = load_baseline(&args.baseline);

    let exe_bytes = fs::read(&args.exe).expect("read --exe");
    let exe_sha = sha256_hex(&exe_bytes);
    let cache_path = args.cache_dir.join(format!(
        "{}_{}.tsv",
        &exe_sha[..16],
        if args.u45 { "u45" } else { "u44" }
    ));
    let cache: HashMap<String, ModResult> = if !args.no_cache && !args.cfg_debug {
        load_cache(&cache_path)
    } else {
        HashMap::new()
    };

    let mut modules: Vec<PathBuf> = Vec::new();
    if let Some(ref lf) = args.list_file {
        let text = fs::read_to_string(lf).expect("read --list");
        for line in text.lines() {
            let m = line.trim();
            if !m.is_empty() {
                modules.push(args.stock.join(m));
            }
        }
    } else {
        for entry in fs::read_dir(&args.stock).expect("read stock dir") {
            let p = entry.unwrap().path();
            if p.extension().and_then(|e| e.to_str()) == Some("lua_B") {
                let name = p.file_name().unwrap().to_string_lossy().into_owned();
                let include = match args.mode.as_str() {
                    "all" => true,
                    "failing" => baseline.get(&name).map(|b| !b.const_pass || !b.cfg_pass).unwrap_or(true),
                    "const-failing" => baseline.get(&name).map(|b| !b.const_pass).unwrap_or(false),
                    "cfg-failing" => baseline.get(&name).map(|b| !b.cfg_pass).unwrap_or(false),
                    other => panic!("Unknown --mode {}", other),
                };
                if include {
                    modules.push(p);
                }
            }
        }
    }
    modules.sort();
    let total = modules.len();
    eprintln!(
        "u44-gate-rs: running {} modules (mode={}, jobs={}, u45={}, dataflow={}, cache={} [{} entries])",
        total, args.mode, args.jobs, args.u45, args.dataflow,
        if args.no_cache { "OFF" } else { "ON" }, cache.len()
    );

    let tmp_root = env::temp_dir().join(format!("u44_gate_rs_{}", std::process::id()));
    if args.cfg_debug {
        let _ = fs::create_dir_all(&tmp_root);
    }

    let modules = Arc::new(modules);
    let cache = Arc::new(cache);
    let next_idx = Arc::new(AtomicUsize::new(0));
    let done_cnt = Arc::new(AtomicUsize::new(0));
    let cache_hits = Arc::new(AtomicUsize::new(0));
    let results = Arc::new(Mutex::new(Vec::<ModResult>::with_capacity(total)));

    let mut handles = Vec::new();
    for _ in 0..args.jobs.max(1) {
        let modules = Arc::clone(&modules);
        let cache = Arc::clone(&cache);
        let next_idx = Arc::clone(&next_idx);
        let done_cnt = Arc::clone(&done_cnt);
        let cache_hits = Arc::clone(&cache_hits);
        let results = Arc::clone(&results);
        let exe = args.exe.clone();
        let tmp_root = tmp_root.clone();
        let cfg_debug = args.cfg_debug;
        let u45 = args.u45;
        handles.push(thread::spawn(move || {
            let mut worker: Option<DerecompWorker> = None;
            loop {
                let i = next_idx.fetch_add(1, Ordering::Relaxed);
                if i >= modules.len() { break; }
                let stock_path = &modules[i];
                let mod_name = stock_path.file_name().unwrap().to_string_lossy().into_owned();
                let stock_hash = fs::read(stock_path).map(|b| sha256_hex(&b)).unwrap_or_default();
                let cache_key = format!("{}|{}", mod_name, stock_hash);
                let r = if let Some(hit) = cache.get(&cache_key) {
                    cache_hits.fetch_add(1, Ordering::Relaxed);
                    hit.clone()
                } else if cfg_debug {
                    eval_module_cfg_debug(stock_path, stock_hash, &exe, &tmp_root, i, u45)
                } else {
                    eval_module_worker(&mut worker, &exe, stock_path, stock_hash, u45)
                };
                results.lock().unwrap().push(r);
                let d = done_cnt.fetch_add(1, Ordering::Relaxed) + 1;
                if d % 500 == 0 || d == modules.len() {
                    eprintln!("  progress: {}/{} (cache_hits={})", d, modules.len(), cache_hits.load(Ordering::Relaxed));
                }
            }
        }));
    }
    for h in handles { h.join().unwrap(); }
    if args.cfg_debug {
        let _ = fs::remove_dir_all(&tmp_root);
    }

    let res = results.lock().unwrap();
    if !args.cfg_debug {
        let mut merged: HashMap<String, ModResult> = load_cache(&cache_path);
        for r in res.iter() {
            if !r.stock_hash.is_empty() {
                merged.insert(format!("{}|{}", r.module, r.stock_hash), r.clone());
            }
        }
        let all_cached: Vec<ModResult> = merged.into_values().collect();
        save_cache(&cache_path, &all_cached);
    }

    let dec_ok = res.iter().filter(|r| r.decompile).count();
    let rec_ok = res.iter().filter(|r| r.recompile).count();
    let const_ok = res.iter().filter(|r| r.const_pass).count();
    let cfg_ok = res.iter().filter(|r| r.cfg_pass).count();
    let df_ok = res.iter().filter(|r| r.df_pass).count();
    let hits = cache_hits.load(Ordering::Relaxed);

    let mut const_gained = Vec::new();
    let mut const_lost = Vec::new();
    let mut cfg_gained = Vec::new();
    let mut cfg_lost = Vec::new();
    let mut hist: BTreeMap<String, usize> = BTreeMap::new();

    for r in res.iter() {
        if let Some(b) = baseline.get(&r.module) {
            if !b.const_pass && r.const_pass { const_gained.push(r.module.clone()); }
            if b.const_pass && !r.const_pass { const_lost.push(r.module.clone()); }
            if !b.cfg_pass && r.cfg_pass { cfg_gained.push(r.module.clone()); }
            if b.cfg_pass && !r.cfg_pass { cfg_lost.push(r.module.clone()); }
        }
        for (k, v) in &r.reject_reasons {
            *hist.entry(k.clone()).or_insert(0) += *v;
        }
    }

    println!("=== u44-gate-rs summary ({:.2}s, cache_hits={}/{}) ===", t0.elapsed().as_secs_f64(), hits, total);
    println!("total={} decompile={} recompile={} CONST-ID={} CFG-ID={}{}",
        total, dec_ok, rec_ok, const_ok, cfg_ok,
        if args.dataflow { format!(" DATAFLOW={}", df_ok) } else { String::new() });
    let mut failing_mods: Vec<&ModResult> = res
        .iter()
        .filter(|r| !r.decompile || !r.recompile || !r.const_pass || !r.cfg_pass || (args.dataflow && !r.df_pass))
        .collect();
    failing_mods.sort_by(|a, b| a.module.cmp(&b.module));
    println!("failing_any_gate={}", failing_mods.len());
    for f in failing_mods.iter().take(40) {
        println!(
            "  FAIL {} dec={} rec={} const={} cfg={} df={} cfg_cls={} df_cls={} err={}",
            f.module, f.decompile, f.recompile, f.const_pass, f.cfg_pass, f.df_pass,
            f.cfg_classes, f.df_classes, f.error
        );
    }
    if let Some(ref tsv_path) = args.out_tsv {
        let mut sorted: Vec<&ModResult> = res.iter().collect();
        sorted.sort_by(|a, b| a.module.cmp(&b.module));
        let mut buf = String::from("module\tdecompile\trecompile\tconst\tcfg\tdf\tcfg_classes\tdf_classes\terror\n");
        for r in sorted {
            buf.push_str(&format!(
                "{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\n",
                r.module, r.decompile, r.recompile, r.const_pass, r.cfg_pass, r.df_pass,
                r.cfg_classes, r.df_classes, r.error.replace('\t', " ").replace('\n', " ")
            ));
        }
        if let Some(parent) = tsv_path.parent() {
            let _ = fs::create_dir_all(parent);
        }
        fs::write(tsv_path, buf).expect("write --out-tsv");
        println!("wrote {}", tsv_path.display());
    }
    println!("vs baseline: CONST +{} -{} | CFG +{} -{}",
        const_gained.len(), const_lost.len(), cfg_gained.len(), cfg_lost.len());

    if !const_gained.is_empty() {
        const_gained.sort();
        println!("CONST GAINED ({}): {:?}", const_gained.len(), &const_gained[..const_gained.len().min(20)]);
    }
    if !const_lost.is_empty() {
        const_lost.sort();
        println!("CONST LOST ({}): {:?}", const_lost.len(), &const_lost[..const_lost.len().min(20)]);
    }
    if !cfg_gained.is_empty() {
        cfg_gained.sort();
        println!("CFG GAINED ({}): {:?}", cfg_gained.len(), &cfg_gained[..cfg_gained.len().min(25)]);
    }
    if !cfg_lost.is_empty() {
        cfg_lost.sort();
        println!("CFG LOST ({}): {:?}", cfg_lost.len(), &cfg_lost[..cfg_lost.len().min(25)]);
    }
    if !hist.is_empty() {
        let mut pairs: Vec<(usize, String)> = hist.into_iter().map(|(k, v)| (v, k)).collect();
        pairs.sort_by(|a, b| b.0.cmp(&a.0));
        println!("=== CFG_FOR_DEBUG rejection histogram (top 25) ===");
        for (cnt, k) in pairs.into_iter().take(25) {
            println!("  {:6}  {}", cnt, k);
        }
    }
}
