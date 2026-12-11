use std::collections::{BTreeMap, HashMap};
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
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

fn parse_args() -> Args {
    let mut stock = PathBuf::from("work/stock-2026.10.22.13.12");
    let mut exe = PathBuf::from("bin/derecomp.exe");
    let mut baseline = PathBuf::from("work/results-u44-baseline.tsv");
    let mut mode = String::from("all");
    let mut list_file = None;
    let mut out_tsv = None;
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
            "--jobs" | "-j" => jobs = it.next().expect("--jobs value").parse().expect("jobs usize"),
            "--dataflow" => dataflow = true,
            "--cfg-debug" => cfg_debug = true,
            "--u45" => u45 = true,
            other => panic!("Unknown arg: {}", other),
        }
    }
    Args { stock, exe, baseline, mode, list_file, out_tsv, jobs, dataflow, cfg_debug, u45 }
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

fn run_cmd(exe: &Path, args: &[&str], env_cfg_debug: bool) -> (bool, String, String) {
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

fn eval_module(
    stock_path: &Path,
    exe: &Path,
    tmp_root: &Path,
    idx: usize,
    dataflow: bool,
    cfg_debug: bool,
    u45: bool,
) -> ModResult {
    let module = stock_path.file_name().unwrap().to_string_lossy().into_owned();
    let mut res = ModResult { module: module.clone(), ..Default::default() };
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

    let (ok, _out, err) = run_cmd(exe, &[dec_cmd, &stock_s, &s1_s], cfg_debug);
    if cfg_debug {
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
    }
    res.decompile = ok && s1.exists();
    if !res.decompile {
        res.error = format!("decompile failed: {}", err.chars().take(200).collect::<String>());
        let _ = fs::remove_dir_all(&work);
        return res;
    }

    let (ok, _out, err) = run_cmd(exe, &[rec_cmd, &s1_s, &b1_s], false);
    res.recompile = ok && b1.exists();
    if !res.recompile {
        res.error = format!("recompile failed: {}", err.chars().take(200).collect::<String>());
        let _ = fs::remove_dir_all(&work);
        return res;
    }

    if dataflow {
        let (_, out, _) = run_cmd(exe, &["identity-all", &stock_s, &b1_s, gate_flag], false);
        for line in out.lines() {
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
    } else {
        let (_, out, _) = run_cmd(exe, &["const-identity", &stock_s, &b1_s, gate_flag], false);
        res.const_pass = out.contains("verdict=PASS");

        let (_, out, _) = run_cmd(exe, &["cfg-identity", &stock_s, &b1_s, gate_flag], false);
        res.cfg_pass = out.contains("verdict=PASS");
    }

    let _ = fs::remove_dir_all(&work);
    res
}

fn main() {
    let args = parse_args();
    let t0 = Instant::now();
    let baseline = load_baseline(&args.baseline);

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
    eprintln!("u44-gate-rs: running {} modules (mode={}, jobs={}, dataflow={}, cfg_debug={})",
        total, args.mode, args.jobs, args.dataflow, args.cfg_debug);

    let tmp_root = env::temp_dir().join(format!("u44_gate_rs_{}", std::process::id()));
    let _ = fs::create_dir_all(&tmp_root);

    let modules = Arc::new(modules);
    let next_idx = Arc::new(AtomicUsize::new(0));
    let done_cnt = Arc::new(AtomicUsize::new(0));
    let results = Arc::new(Mutex::new(Vec::<ModResult>::with_capacity(total)));

    let mut handles = Vec::new();
    for _ in 0..args.jobs.max(1) {
        let modules = Arc::clone(&modules);
        let next_idx = Arc::clone(&next_idx);
        let done_cnt = Arc::clone(&done_cnt);
        let results = Arc::clone(&results);
        let exe = args.exe.clone();
        let tmp_root = tmp_root.clone();
        let dataflow = args.dataflow;
        let cfg_debug = args.cfg_debug;
        let u45 = args.u45;
        handles.push(thread::spawn(move || {
            loop {
                let i = next_idx.fetch_add(1, Ordering::Relaxed);
                if i >= modules.len() { break; }
                let r = eval_module(&modules[i], &exe, &tmp_root, i, dataflow, cfg_debug, u45);
                results.lock().unwrap().push(r);
                let d = done_cnt.fetch_add(1, Ordering::Relaxed) + 1;
                if d % 250 == 0 || d == modules.len() {
                    eprintln!("  progress: {}/{}", d, modules.len());
                }
            }
        }));
    }
    for h in handles { h.join().unwrap(); }
    let _ = fs::remove_dir_all(&tmp_root);

    let res = results.lock().unwrap();
    let dec_ok = res.iter().filter(|r| r.decompile).count();
    let rec_ok = res.iter().filter(|r| r.recompile).count();
    let const_ok = res.iter().filter(|r| r.const_pass).count();
    let cfg_ok = res.iter().filter(|r| r.cfg_pass).count();
    let df_ok = res.iter().filter(|r| r.df_pass).count();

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

    println!("=== u44-gate-rs summary ({:.1}s) ===", t0.elapsed().as_secs_f64());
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
