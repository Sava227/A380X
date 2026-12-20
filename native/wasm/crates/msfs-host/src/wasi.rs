//! A WASI preview1 subset that behaves like the MSFS virtual file system.
//!
//! MSFS modules use Windows separators (`./data\Fonts\x.ttf`), rely on
//! case-insensitive names, and see two roots: the package (read-only) and
//! `\work` (read-write, persistent). wasmtime-wasi can do none of that, so
//! the ~27 preview1 calls these modules import are implemented here.

use std::collections::HashMap;
use std::fs::{self, File, OpenOptions};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Component, Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

use wasmtime::{Caller, Linker, Result};

use crate::state::HostState;

type C<'a> = Caller<'a, HostState>;

const SUCCESS: i32 = 0;
const EACCES: i32 = 2;
const EBADF: i32 = 8;
const EEXIST: i32 = 20;
const EINVAL: i32 = 28;
const EIO: i32 = 29;
const EISDIR: i32 = 31;
const ENOENT: i32 = 44;
const ENOTDIR: i32 = 54;
const ENOTSUP: i32 = 58;

const FT_CHAR: u8 = 2;
const FT_DIR: u8 = 3;
const FT_FILE: u8 = 4;

const O_CREAT: i32 = 1;
const O_DIRECTORY: i32 = 2;
const O_EXCL: i32 = 4;
const O_TRUNC: i32 = 8;
const FDFLAG_APPEND: i32 = 1;
const RIGHT_FD_WRITE: i64 = 1 << 6;

enum Entry {
    Stdio(u32),
    Dir { host: PathBuf, guest: String, preopen: bool },
    File { file: File, #[allow(dead_code)] host: PathBuf, writable: bool },
}

pub struct Wasi {
    fds: HashMap<u32, Entry>,
    next_fd: u32,
    root: PathBuf,
    work: PathBuf,
    line: [Vec<u8>; 2],
    rng: u64,
    start: std::time::Instant,
}

impl Wasi {
    pub fn new(root: PathBuf, work: PathBuf) -> Self {
        let mut fds = HashMap::new();
        fds.insert(0, Entry::Stdio(0));
        fds.insert(1, Entry::Stdio(1));
        fds.insert(2, Entry::Stdio(2));
        fds.insert(3, Entry::Dir { host: root.clone(), guest: "/".into(), preopen: true });
        fds.insert(4, Entry::Dir { host: work.clone(), guest: "/work".into(), preopen: true });
        let seed = SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_nanos() as u64).unwrap_or(0x9E37_79B9);
        Wasi { fds, next_fd: 5, root, work, line: [Vec::new(), Vec::new()], rng: seed | 1, start: std::time::Instant::now() }
    }

    /// Map a guest path relative to `dirfd` onto the host, MSFS style.
    /// Returns (host path, writable).
    fn resolve(&self, dirfd: u32, raw: &str) -> Option<(PathBuf, bool)> {
        let Entry::Dir { host, .. } = self.fds.get(&dirfd)? else { return None };
        let norm = raw.replace('\\', "/");
        let mut base = host.clone();
        let mut parts: Vec<&str> = norm.split('/').filter(|p| !p.is_empty() && *p != ".").collect();
        // "\work\..." arrives relative to the package root after wasi-libc's
        // cwd handling; MSFS maps it to the module's private work folder.
        if base == self.root && parts.first().is_some_and(|p| p.eq_ignore_ascii_case("work")) {
            base = self.work.clone();
            parts.remove(0);
        }
        let writable = base.starts_with(&self.work);
        let mut out = base.clone();
        for p in parts {
            if p == ".." {
                if out == base {
                    return None;
                }
                out.pop();
                continue;
            }
            out = case_insensitive_child(&out, p);
        }
        // Never escape the root we started from.
        if out.components().any(|c| matches!(c, Component::ParentDir)) || !out.starts_with(&base) {
            return None;
        }
        Some((out, writable))
    }

    /// Resolve a path the way MSFS does for non-WASI APIs (fsIO): relative to
    /// the package root, with `/work/` mapped to the work folder.
    pub fn resolve_path(&self, raw: &str) -> Option<(PathBuf, bool)> {
        self.resolve(3, raw)
    }

    fn add(&mut self, e: Entry) -> u32 {
        let fd = self.next_fd;
        self.next_fd += 1;
        self.fds.insert(fd, e);
        fd
    }

    fn next_random(&mut self) -> u64 {
        let mut x = self.rng;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.rng = x;
        x
    }
}

fn case_insensitive_child(dir: &Path, name: &str) -> PathBuf {
    let exact = dir.join(name);
    if exact.exists() {
        return exact;
    }
    if let Ok(rd) = fs::read_dir(dir) {
        for e in rd.flatten() {
            if e.file_name().to_string_lossy().eq_ignore_ascii_case(name) {
                return e.path();
            }
        }
    }
    exact
}

fn errno_of(e: &std::io::Error) -> i32 {
    use std::io::ErrorKind::*;
    match e.kind() {
        NotFound => ENOENT,
        PermissionDenied => EACCES,
        AlreadyExists => EEXIST,
        InvalidInput => EINVAL,
        IsADirectory => EISDIR,
        NotADirectory => ENOTDIR,
        _ => EIO,
    }
}

// ---- guest memory -----------------------------------------------------------

fn mem<'a>(c: &'a C<'_>) -> &'a [u8] {
    match c.data().memory {
        Some(m) => m.data(c),
        None => &[],
    }
}

fn mem_mut<'a>(c: &'a mut C<'_>) -> &'a mut [u8] {
    match c.data().memory {
        Some(m) => m.data_mut(c),
        None => &mut [],
    }
}

fn put(c: &mut C<'_>, p: i32, data: &[u8]) -> bool {
    let p = p as u32 as usize;
    match mem_mut(c).get_mut(p..p + data.len()) {
        Some(d) => {
            d.copy_from_slice(data);
            true
        }
        None => false,
    }
}

fn get_u32(c: &C<'_>, p: usize) -> u32 {
    mem(c).get(p..p + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap())).unwrap_or(0)
}

fn guest_str(c: &C<'_>, p: i32, n: i32) -> String {
    let (p, n) = (p as u32 as usize, n.max(0) as usize);
    mem(c).get(p..p + n).map(|b| String::from_utf8_lossy(b).into_owned()).unwrap_or_default()
}

fn iovecs(c: &C<'_>, iovs: i32, n: i32) -> Vec<(usize, usize)> {
    (0..n.max(0) as usize)
        .map(|i| {
            let o = iovs as u32 as usize + i * 8;
            (get_u32(c, o) as usize, get_u32(c, o + 4) as usize)
        })
        .collect()
}

fn filestat(meta: &fs::Metadata) -> [u8; 64] {
    let mut b = [0u8; 64];
    let ft = if meta.is_dir() { FT_DIR } else { FT_FILE };
    let ns = |t: std::io::Result<SystemTime>| t.ok().and_then(|t| t.duration_since(UNIX_EPOCH).ok()).map_or(0u64, |d| d.as_nanos() as u64);
    b[16] = ft;
    b[24..32].copy_from_slice(&1u64.to_le_bytes());
    b[32..40].copy_from_slice(&meta.len().to_le_bytes());
    b[40..48].copy_from_slice(&ns(meta.accessed()).to_le_bytes());
    b[48..56].copy_from_slice(&ns(meta.modified()).to_le_bytes());
    b[56..64].copy_from_slice(&ns(meta.modified()).to_le_bytes());
    b
}

fn note(c: &mut C<'_>, op: &str, path: &str, err: i32) {
    let s = if err == 0 { format!("{op} {path}") } else { format!("{op} {path}  -> errno {err}") };
    c.data_mut().stats.io_paths.insert(s);
}

// ---- linker -------------------------------------------------------------------

pub fn add_to_linker(l: &mut Linker<HostState>) -> Result<()> {
    const M: &str = "wasi_snapshot_preview1";

    l.func_wrap(M, "environ_sizes_get", |mut c: C<'_>, count: i32, size: i32| -> i32 {
        put(&mut c, count, &0u32.to_le_bytes());
        put(&mut c, size, &0u32.to_le_bytes());
        SUCCESS
    })?;
    l.func_wrap(M, "environ_get", |_c: C<'_>, _a: i32, _b: i32| -> i32 { SUCCESS })?;
    l.func_wrap(M, "clock_time_get", |mut c: C<'_>, id: i32, _prec: i64, out: i32| -> i32 {
        let ns = if id == 0 {
            SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_nanos() as u64)
        } else {
            c.data().wasi.start.elapsed().as_nanos() as u64
        };
        put(&mut c, out, &ns.to_le_bytes());
        SUCCESS
    })?;
    l.func_wrap(M, "random_get", |mut c: C<'_>, buf: i32, len: i32| -> i32 {
        let mut v = Vec::with_capacity(len.max(0) as usize);
        while v.len() < len.max(0) as usize {
            v.extend_from_slice(&c.data_mut().wasi.next_random().to_le_bytes());
        }
        v.truncate(len.max(0) as usize);
        put(&mut c, buf, &v);
        SUCCESS
    })?;
    l.func_wrap(M, "sched_yield", |_c: C<'_>| -> i32 { SUCCESS })?;
    l.func_wrap(M, "proc_exit", |_c: C<'_>, code: i32| -> Result<()> { Err(wasmtime::Error::msg(format!("guest called proc_exit({code})"))) })?;
    // Clock subscriptions complete immediately: a module must never block the sim thread.
    l.func_wrap(M, "poll_oneoff", |mut c: C<'_>, input: i32, out: i32, n: i32, nevents: i32| -> i32 {
        let mut events = Vec::new();
        for i in 0..n.max(0) as usize {
            let s = input as u32 as usize + i * 48;
            let userdata = mem(&c).get(s..s + 8).map(|b| u64::from_le_bytes(b.try_into().unwrap())).unwrap_or(0);
            let tag = mem(&c).get(s + 8).copied().unwrap_or(0);
            let mut e = [0u8; 32];
            e[0..8].copy_from_slice(&userdata.to_le_bytes());
            e[10] = tag;
            events.extend_from_slice(&e);
        }
        put(&mut c, out, &events);
        put(&mut c, nevents, &(n.max(0) as u32).to_le_bytes());
        SUCCESS
    })?;

    l.func_wrap(M, "fd_prestat_get", |mut c: C<'_>, fd: i32, buf: i32| -> i32 {
        let len = match c.data().wasi.fds.get(&(fd as u32)) {
            Some(Entry::Dir { guest, preopen: true, .. }) => guest.len() as u32,
            _ => return EBADF,
        };
        let mut b = [0u8; 8];
        b[4..8].copy_from_slice(&len.to_le_bytes());
        put(&mut c, buf, &b);
        SUCCESS
    })?;
    l.func_wrap(M, "fd_prestat_dir_name", |mut c: C<'_>, fd: i32, p: i32, n: i32| -> i32 {
        let name = match c.data().wasi.fds.get(&(fd as u32)) {
            Some(Entry::Dir { guest, preopen: true, .. }) => guest.clone(),
            _ => return EBADF,
        };
        let b = name.as_bytes();
        put(&mut c, p, &b[..b.len().min(n.max(0) as usize)]);
        SUCCESS
    })?;
    l.func_wrap(M, "fd_close", |mut c: C<'_>, fd: i32| -> i32 {
        let w = &mut c.data_mut().wasi;
        match w.fds.get(&(fd as u32)) {
            Some(Entry::Dir { preopen: true, .. }) | Some(Entry::Stdio(_)) => SUCCESS,
            Some(_) => {
                w.fds.remove(&(fd as u32));
                SUCCESS
            }
            None => EBADF,
        }
    })?;
    l.func_wrap(M, "fd_sync", |_c: C<'_>, _fd: i32| -> i32 { SUCCESS })?;
    l.func_wrap(M, "fd_fdstat_set_flags", |_c: C<'_>, _fd: i32, _f: i32| -> i32 { SUCCESS })?;
    l.func_wrap(M, "fd_fdstat_get", |mut c: C<'_>, fd: i32, buf: i32| -> i32 {
        let ft = match c.data().wasi.fds.get(&(fd as u32)) {
            Some(Entry::Stdio(_)) => FT_CHAR,
            Some(Entry::Dir { .. }) => FT_DIR,
            Some(Entry::File { .. }) => FT_FILE,
            None => return EBADF,
        };
        let mut b = [0u8; 24];
        b[0] = ft;
        b[8..16].copy_from_slice(&u64::MAX.to_le_bytes());
        b[16..24].copy_from_slice(&u64::MAX.to_le_bytes());
        put(&mut c, buf, &b);
        SUCCESS
    })?;
    l.func_wrap(M, "fd_filestat_get", |mut c: C<'_>, fd: i32, buf: i32| -> i32 {
        let meta = match c.data().wasi.fds.get(&(fd as u32)) {
            Some(Entry::File { file, .. }) => file.metadata(),
            Some(Entry::Dir { host, .. }) => fs::metadata(host),
            Some(Entry::Stdio(_)) => {
                let mut b = [0u8; 64];
                b[16] = FT_CHAR;
                put(&mut c, buf, &b);
                return SUCCESS;
            }
            None => return EBADF,
        };
        match meta {
            Ok(m) => {
                put(&mut c, buf, &filestat(&m));
                SUCCESS
            }
            Err(e) => errno_of(&e),
        }
    })?;
    l.func_wrap(M, "fd_filestat_set_size", |mut c: C<'_>, fd: i32, size: i64| -> i32 {
        match c.data_mut().wasi.fds.get_mut(&(fd as u32)) {
            Some(Entry::File { file, writable: true, .. }) => file.set_len(size as u64).map_or_else(|e| errno_of(&e), |_| SUCCESS),
            Some(Entry::File { .. }) => EACCES,
            _ => EBADF,
        }
    })?;
    l.func_wrap(M, "fd_seek", |mut c: C<'_>, fd: i32, off: i64, whence: i32, out: i32| -> i32 {
        let pos = match c.data_mut().wasi.fds.get_mut(&(fd as u32)) {
            Some(Entry::File { file, .. }) => {
                let from = match whence {
                    0 => SeekFrom::Start(off.max(0) as u64),
                    1 => SeekFrom::Current(off),
                    2 => SeekFrom::End(off),
                    _ => return EINVAL,
                };
                match file.seek(from) {
                    Ok(p) => p,
                    Err(e) => return errno_of(&e),
                }
            }
            Some(_) => return 70, // ESPIPE
            None => return EBADF,
        };
        put(&mut c, out, &pos.to_le_bytes());
        SUCCESS
    })?;
    l.func_wrap(M, "fd_read", |mut c: C<'_>, fd: i32, iovs: i32, n: i32, nread: i32| -> i32 {
        let vecs = iovecs(&c, iovs, n);
        let total: usize = vecs.iter().map(|v| v.1).sum();
        let mut buf = vec![0u8; total.min(64 << 20)];
        let got = match c.data_mut().wasi.fds.get_mut(&(fd as u32)) {
            Some(Entry::File { file, .. }) => {
                let mut got = 0;
                while got < buf.len() {
                    match file.read(&mut buf[got..]) {
                        Ok(0) => break,
                        Ok(k) => got += k,
                        Err(e) => return errno_of(&e),
                    }
                }
                got
            }
            Some(Entry::Stdio(0)) => 0,
            Some(Entry::Dir { .. }) => return EISDIR,
            _ => return EBADF,
        };
        let mut off = 0;
        for (p, len) in vecs {
            if off >= got {
                break;
            }
            let k = len.min(got - off);
            put(&mut c, p as i32, &buf[off..off + k]);
            off += k;
        }
        put(&mut c, nread, &(got as u32).to_le_bytes());
        SUCCESS
    })?;
    l.func_wrap(M, "fd_write", |mut c: C<'_>, fd: i32, iovs: i32, n: i32, nwritten: i32| -> i32 {
        let vecs = iovecs(&c, iovs, n);
        let mut data = Vec::new();
        for (p, len) in vecs {
            if let Some(b) = mem(&c).get(p..p + len) {
                data.extend_from_slice(b);
            }
        }
        let r = match c.data_mut().wasi.fds.get_mut(&(fd as u32)) {
            Some(Entry::File { file, writable: true, .. }) => file.write_all(&data).map_or_else(|e| errno_of(&e), |_| SUCCESS),
            Some(Entry::File { .. }) => EACCES,
            Some(Entry::Stdio(s @ (1 | 2))) => {
                let s = *s as usize - 1;
                let st = c.data_mut();
                st.wasi.line[s].extend_from_slice(&data);
                while let Some(nl) = st.wasi.line[s].iter().position(|&b| b == b'\n') {
                    let line: Vec<u8> = st.wasi.line[s].drain(..=nl).collect();
                    let text = String::from_utf8_lossy(&line[..line.len() - 1]).into_owned();
                    st.logf(format!("[wasm {}] {text}", if s == 0 { "out" } else { "err" }));
                }
                SUCCESS
            }
            _ => EBADF,
        };
        if r == SUCCESS {
            put(&mut c, nwritten, &(data.len() as u32).to_le_bytes());
        }
        r
    })?;
    l.func_wrap(M, "fd_readdir", |mut c: C<'_>, fd: i32, buf: i32, len: i32, cookie: i64, used: i32| -> i32 {
        let Some(Entry::Dir { host, .. }) = c.data().wasi.fds.get(&(fd as u32)) else { return EBADF };
        let mut names: Vec<(String, u8)> = vec![(".".into(), FT_DIR), ("..".into(), FT_DIR)];
        if let Ok(rd) = fs::read_dir(host) {
            let mut v: Vec<(String, u8)> = rd
                .flatten()
                .filter(|e| !e.file_name().to_string_lossy().starts_with("._"))
                .map(|e| (e.file_name().to_string_lossy().into_owned(), if e.path().is_dir() { FT_DIR } else { FT_FILE }))
                .collect();
            v.sort();
            names.extend(v);
        }
        let mut out = Vec::new();
        for (i, (name, ft)) in names.iter().enumerate().skip(cookie.max(0) as usize) {
            let mut d = [0u8; 24];
            d[0..8].copy_from_slice(&((i + 1) as u64).to_le_bytes());
            d[8..16].copy_from_slice(&((i + 1) as u64).to_le_bytes());
            d[16..20].copy_from_slice(&(name.len() as u32).to_le_bytes());
            d[20] = *ft;
            out.extend_from_slice(&d);
            out.extend_from_slice(name.as_bytes());
            if out.len() >= len.max(0) as usize {
                break;
            }
        }
        out.truncate(len.max(0) as usize);
        put(&mut c, buf, &out);
        put(&mut c, used, &(out.len() as u32).to_le_bytes());
        SUCCESS
    })?;

    l.func_wrap(
        M,
        "path_open",
        |mut c: C<'_>, dirfd: i32, _dirflags: i32, p: i32, n: i32, oflags: i32, rights: i64, _inh: i64, fdflags: i32, out: i32| -> i32 {
            let raw = guest_str(&c, p, n);
            let Some((host, writable_root)) = c.data().wasi.resolve(dirfd as u32, &raw) else {
                note(&mut c, "open", &raw, ENOENT);
                return ENOENT;
            };
            let want_write = rights & RIGHT_FD_WRITE != 0 || oflags & (O_CREAT | O_TRUNC) != 0;
            let r = if host.is_dir() || oflags & O_DIRECTORY != 0 {
                if !host.is_dir() {
                    ENOTDIR
                } else {
                    let fd = c.data_mut().wasi.add(Entry::Dir { host: host.clone(), guest: raw.clone(), preopen: false });
                    put(&mut c, out, &fd.to_le_bytes());
                    SUCCESS
                }
            } else if want_write && !writable_root {
                EACCES
            } else {
                let mut o = OpenOptions::new();
                o.read(true);
                if want_write {
                    o.write(true).append(fdflags & FDFLAG_APPEND != 0);
                    if oflags & O_CREAT != 0 {
                        if oflags & O_EXCL != 0 { o.create_new(true) } else { o.create(true) };
                    }
                    if oflags & O_TRUNC != 0 {
                        o.truncate(true);
                    }
                }
                // FlyByWire's flight data recorder (work/*.fdr, always on) goes nowhere: up to 350 MB, written while the
                // simulator waits. A380XAvionics records what tuning needs (docs/FLIGHT_CONTROLS.md).
                let recorder = want_write && host.extension().is_some_and(|e| e.eq_ignore_ascii_case("fdr"));
                let target = if recorder { PathBuf::from(if cfg!(windows) { "NUL" } else { "/dev/null" }) } else { host.clone() };
                match o.open(&target) {
                    Ok(file) => {
                        let fd = c.data_mut().wasi.add(Entry::File { file, host: host.clone(), writable: want_write });
                        put(&mut c, out, &fd.to_le_bytes());
                        SUCCESS
                    }
                    Err(e) => errno_of(&e),
                }
            };
            note(&mut c, "open", &raw, r);
            r
        },
    )?;
    l.func_wrap(M, "path_filestat_get", |mut c: C<'_>, dirfd: i32, _flags: i32, p: i32, n: i32, buf: i32| -> i32 {
        let raw = guest_str(&c, p, n);
        let r = match c.data().wasi.resolve(dirfd as u32, &raw).map(|(h, _)| fs::metadata(h)) {
            Some(Ok(m)) => {
                put(&mut c, buf, &filestat(&m));
                SUCCESS
            }
            Some(Err(e)) => errno_of(&e),
            None => ENOENT,
        };
        note(&mut c, "stat", &raw, r);
        r
    })?;
    fn mutate(c: &mut C<'_>, op: &str, dirfd: i32, p: i32, n: i32, f: impl FnOnce(&Path) -> std::io::Result<()>) -> i32 {
        let raw = guest_str(c, p, n);
        let r = match c.data().wasi.resolve(dirfd as u32, &raw) {
            Some((h, true)) => f(&h).map_or_else(|e| errno_of(&e), |_| SUCCESS),
            Some((_, false)) => EACCES,
            None => ENOENT,
        };
        note(c, op, &raw, r);
        r
    }
    l.func_wrap(M, "path_create_directory", |mut c: C<'_>, fd: i32, p: i32, n: i32| -> i32 { mutate(&mut c, "mkdir", fd, p, n, |h| fs::create_dir(h)) })?;
    l.func_wrap(M, "path_remove_directory", |mut c: C<'_>, fd: i32, p: i32, n: i32| -> i32 { mutate(&mut c, "rmdir", fd, p, n, |h| fs::remove_dir(h)) })?;
    l.func_wrap(M, "path_unlink_file", |mut c: C<'_>, fd: i32, p: i32, n: i32| -> i32 { mutate(&mut c, "unlink", fd, p, n, |h| fs::remove_file(h)) })?;
    l.func_wrap(M, "path_readlink", |_c: C<'_>, _fd: i32, _p: i32, _n: i32, _b: i32, _bl: i32, _u: i32| -> i32 { ENOTSUP })?;
    l.func_wrap(M, "path_rename", |mut c: C<'_>, fd: i32, p: i32, n: i32, fd2: i32, p2: i32, n2: i32| -> i32 {
        let (a, b) = (guest_str(&c, p, n), guest_str(&c, p2, n2));
        let w = &c.data().wasi;
        let r = match (w.resolve(fd as u32, &a), w.resolve(fd2 as u32, &b)) {
            (Some((ha, true)), Some((hb, true))) => fs::rename(ha, hb).map_or_else(|e| errno_of(&e), |_| SUCCESS),
            (Some(_), Some(_)) => EACCES,
            _ => ENOENT,
        };
        note(&mut c, "rename", &format!("{a} -> {b}"), r);
        r
    })?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn resolves_msfs_style_paths() {
        let tmp = std::env::temp_dir().join(format!("msfs-wasi-test-{}", std::process::id()));
        let root = tmp.join("pkg");
        let work = tmp.join("work");
        fs::create_dir_all(root.join("Data/Fonts")).unwrap();
        fs::create_dir_all(&work).unwrap();
        fs::write(root.join("Data/Fonts/A350MFD-Regular.ttf"), b"x").unwrap();
        let w = Wasi::new(root.clone(), work.clone());

        let (p, writable) = w.resolve(3, "./data\\fonts\\a350mfd-regular.ttf").unwrap();
        // Case may follow the request on case-insensitive volumes; it must still be the file.
        assert!(p.is_file());
        assert_eq!(p.to_string_lossy().to_lowercase(), root.join("Data/Fonts/A350MFD-Regular.ttf").to_string_lossy().to_lowercase());
        assert!(!writable);
        let (p, writable) = w.resolve(3, "\\work\\route.json").unwrap();
        assert_eq!(p, work.join("route.json"));
        assert!(writable);
        assert!(w.resolve(3, "../../etc/passwd").is_none());
        let _ = fs::remove_dir_all(tmp);
    }
}
