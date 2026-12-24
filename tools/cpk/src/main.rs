//! p3p-cpk: list, extract and compare CRI CPK archives of P3P, build a bind/
//! folder from a mod, apply xdelta patches and check runner I/O traces.
mod cpk;
mod error;
mod iso;
mod pak;
mod vcdiff;

use cpk::{Archive, File, Source};
use error::{err, fail, Result};
use std::collections::HashMap;
use std::ffi::{OsStr, OsString};
use std::fs;
use std::io::{self, Write as _};
use std::path::{Path, PathBuf};

const USAGE: &str = "\
Usage: p3p-cpk list    <image.iso> <cpk path on image> [substring]
       p3p-cpk list    <file.cpk> [substring]
       p3p-cpk extract <image.iso> <cpk path on image> [substring] <out dir>
       p3p-cpk extract <file.cpk> [substring] <out dir>
       p3p-cpk diff    <mod.cpk|mod dir> <base.cpk>
       p3p-cpk diff    <mod.cpk|mod dir> <image.iso> <cpk path on image>...
       p3p-cpk bind    <out dir> <mod.cpk|mod dir> <base.cpk>
       p3p-cpk bind    <out dir> <mod.cpk|mod dir> <image.iso> <cpk path on image>...
       p3p-cpk patch   <source> <patch.xdelta> <output>
       p3p-cpk check-trace <image.iso> <io-trace.csv> [prefix=hostdir ...]
       p3p-cpk --help | --version
list prints every file: dir/name, offset, stored and extracted size, compressed.
extract writes files under their CPK directories, decompressing CRILAYLA.
Every output path is checked before anything is written; `..`, absolute
paths and names unsafe on Windows are refused. Bytes above ASCII become %XX.
diff prints what a mod does to the base archives, for each of its files: added,
changed or same, comparing extracted content, so a stored and a compressed copy
of the same bytes are the same. A mod dir holds paths like data/init.bin, as a
bind/ folder does. A file missing from the base but under a folder named after
a base file without its extension (data/init/a.tmx, data/init.bin) is
in-container: a mod manager has to build it into that file. Names match without
regard to case; a match that differs in case is marked case-differs. With
several base archives the first that has a file wins.
bind runs diff and writes a folder for the mod chain's bind/: changed files, files
new to the game, and the base containers (nested ones too) with in-container
files put in. Files at the top of a mod dir (Package.xml, a preview picture) are
mod manager data: listed as ignored, not written. A texture (.tmx) inside an .spr
is replaced when it has the size of the game's. A file it can't put in is listed
as unresolved, and exit is 1.
An out dir that holds the bind/ of another mod keeps it: this mod goes on top, and
its in-container files are put into the containers that are already there.
extract refuses an archive whose names would land on the same output file
(names that differ only in case, %XX) or on a folder another file needs.
patch applies a VCDIFF patch as xdelta3 writes it, checking its checksums; patches
with secondary compression are refused. Compare with p3p-bindiff --elf.
check-trace verifies the reads of p3p_pc_bootstrap --io-trace: each read of a
.cpk must be metadata or lie in one file with the same FNV-1a 64. prefix=hostdir
maps traced paths to host files, e.g. ms0:/PSP/P3P=.tmp/mods.
Exit: 0 success, 1 check-trace or diff found differences (for diff: anything but
same), 2 usage/input/output error.
";

/// Everything for stdout: written at the end, also after an error. Names are
/// raw bytes (Shift-JIS in some archives), so this is bytes, not a String.
struct Output(Vec<u8>);

impl Output {
    fn raw(&mut self, bytes: &[u8]) -> &mut Self {
        self.0.extend_from_slice(bytes);
        self
    }

    fn text(&mut self, args: std::fmt::Arguments) -> &mut Self {
        self.0.write_fmt(args).expect("writing to memory");
        self
    }
}

#[cfg(unix)]
fn arg_bytes(arg: &OsStr) -> Vec<u8> {
    use std::os::unix::ffi::OsStrExt;
    arg.as_bytes().to_vec()
}

#[cfg(not(unix))]
fn arg_bytes(arg: &OsStr) -> Vec<u8> {
    arg.to_string_lossy().into_owned().into_bytes()
}

#[cfg(unix)]
fn bytes_path(bytes: &[u8]) -> PathBuf {
    use std::os::unix::ffi::OsStrExt;
    PathBuf::from(OsStr::from_bytes(bytes))
}

#[cfg(not(unix))]
fn bytes_path(bytes: &[u8]) -> PathBuf {
    PathBuf::from(String::from_utf8_lossy(bytes).into_owned())
}

/// A file read whole, refused when it reaches `limit` bytes, like the Zig
/// version's `readFileAlloc(.limited(...))`.
fn read_limited(path: &Path, limit: u64) -> Result<Vec<u8>> {
    let file = fs::File::open(path)?;
    if file.metadata()?.len() >= limit {
        fail!(StreamTooLong);
    }
    let mut data = Vec::new();
    io::Read::read_to_end(&mut &file, &mut data)?;
    if data.len() as u64 >= limit {
        fail!(StreamTooLong);
    }
    Ok(data)
}

fn write_file(root: &Path, path: &str, data: &[u8]) -> Result<()> {
    let target = root.join(path);
    if let Some(parent) = Path::new(path)
        .parent()
        .filter(|parent| !parent.as_os_str().is_empty())
    {
        fs::create_dir_all(root.join(parent))?;
    }
    fs::write(target, data)?;
    Ok(())
}

/// An open host file, narrowed to a CPK when it is an image.
struct Container {
    file: fs::File,
    base: u64,
    size: u64,
    is_cpk: bool,
}

impl Container {
    fn open(path: &Path) -> Result<Container> {
        // Windows opens no folder as a file and Linux opens one: the same answer on both.
        if fs::metadata(path)?.is_dir() {
            fail!(IsDir);
        }
        let file = fs::File::open(path)?;
        let size = file.metadata()?.len();
        let mut container = Container {
            file,
            base: 0,
            size,
            is_cpk: false,
        };
        if size >= 4 {
            let mut magic = [0u8; 4];
            container.source().read(0, &mut magic)?;
            container.is_cpk = &magic == b"CPK ";
        }
        Ok(container)
    }

    fn source(&self) -> Source<'_> {
        Source::new(&self.file, self.base, self.size)
    }

    /// The extent of a CPK on the image, checked against the image's size.
    fn find(&self, path: &[u8]) -> Result<iso::Extent> {
        let extent = iso::find(&self.source(), path)?;
        let end = extent
            .offset
            .checked_add(extent.size)
            .ok_or(err!(OutOfBounds))?;
        if end > self.size {
            fail!(OutOfBounds);
        }
        Ok(extent)
    }
}

fn main() {
    let args: Vec<OsString> = std::env::args_os().collect();
    let mut out = Output(Vec::new());
    let result = dispatch(&mut out, &args);
    let written = write_stdout(&out.0);
    let code = match result.and_then(|code| written.map(|()| code)) {
        Ok(code) => code,
        Err(error) => {
            eprintln!("p3p-cpk: {error}");
            2
        }
    };
    std::process::exit(code.into());
}

#[cfg(windows)]
mod console {
    use std::ffi::c_void;
    #[link(name = "kernel32")]
    extern "system" {
        pub fn WriteFile(
            file: *mut c_void,
            buffer: *const u8,
            size: u32,
            written: *mut u32,
            overlapped: *mut c_void,
        ) -> i32;
        pub fn GetLastError() -> u32;
    }
}

/// Raw bytes to stdout. On Windows WriteFile directly: Rust's console stdout
/// refuses bytes that are not UTF-8, and names in some archives are Shift-JIS.
/// A reader that went away (`| head`) is not an error.
#[cfg(windows)]
fn write_stdout(bytes: &[u8]) -> Result<()> {
    use std::os::windows::io::AsRawHandle;
    let handle = io::stdout().as_raw_handle();
    let mut rest = bytes;
    while !rest.is_empty() {
        let mut written = 0u32;
        let count = rest.len().min(1 << 20) as u32;
        // SAFETY: the handle is this process's stdout and the buffer holds `count` bytes.
        let ok = unsafe {
            console::WriteFile(
                handle.cast(),
                rest.as_ptr(),
                count,
                &mut written,
                std::ptr::null_mut(),
            )
        };
        if ok == 0 {
            const BROKEN_PIPE: u32 = 109;
            const NO_DATA: u32 = 232;
            // SAFETY: reads this thread's last error code.
            let code = unsafe { console::GetLastError() };
            if code == BROKEN_PIPE || code == NO_DATA {
                return Ok(());
            }
            fail!(WriteFailed);
        }
        rest = &rest[written as usize..];
    }
    Ok(())
}

#[cfg(not(windows))]
fn write_stdout(bytes: &[u8]) -> Result<()> {
    let mut stdout = io::stdout().lock();
    match stdout.write_all(bytes).and_then(|()| stdout.flush()) {
        Err(error) if error.kind() != io::ErrorKind::BrokenPipe => Err(error.into()),
        _ => Ok(()),
    }
}

fn dispatch(out: &mut Output, args: &[OsString]) -> Result<u8> {
    if args.len() < 2 {
        fail!(ExpectedCommand);
    }
    let command = args[1].as_os_str();
    let rest = &args[2..];
    match command.to_str() {
        Some("--help") => {
            out.raw(USAGE.as_bytes());
            Ok(0)
        }
        Some("--version") => {
            out.text(format_args!(
                "p3p-cpk {} (Rust)\n",
                env!("CARGO_PKG_VERSION")
            ));
            Ok(0)
        }
        Some("list") => archive_command(out, rest, false),
        Some("extract") => archive_command(out, rest, true),
        Some("diff") => diff_command(out, rest, None),
        Some("bind") => {
            if rest.len() < 3 {
                fail!(ExpectedOutputModAndBase);
            }
            diff_command(out, &rest[1..], Some(Path::new(&rest[0])))
        }
        Some("patch") => patch_command(out, rest),
        Some("check-trace") => check_trace(out, rest),
        _ => fail!(UnknownCommand),
    }
}

fn archive_command(out: &mut Output, args: &[OsString], is_extract: bool) -> Result<u8> {
    let Some(path) = args.first() else {
        fail!(ExpectedPath)
    };
    let mut container = Container::open(Path::new(path))?;
    let mut operands = &args[1..];
    if !container.is_cpk {
        let Some(on_image) = operands.first() else {
            fail!(ExpectedCpkPathOnImage)
        };
        let extent = container.find(&arg_bytes(on_image))?;
        container.base = extent.offset;
        container.size = extent.size;
        operands = &operands[1..];
    }
    let mut out_dir = Path::new("");
    if is_extract {
        let Some((last, rest)) = operands.split_last() else {
            fail!(ExpectedOutputDirectory)
        };
        out_dir = Path::new(last);
        operands = rest;
    }
    if operands.len() > 1 {
        fail!(TooManyArguments);
    }
    let filter = operands
        .first()
        .map(|operand| arg_bytes(operand))
        .unwrap_or_default();

    let source = container.source();
    let archive = Archive::open(&source)?;
    if is_extract {
        return extract_files(out, &source, &archive, &filter, out_dir);
    }
    for file in archive.files.iter().filter(|file| file.matches(&filter)) {
        out.raw(&file.key()).text(format_args!(
            " offset=0x{:X} size=0x{:X} extract=0x{:X} compressed={}\n",
            file.offset,
            file.size,
            file.extract_size,
            u8::from(file.listed_compressed())
        ));
    }
    Ok(0)
}

fn extract_files(
    out: &mut Output,
    source: &Source,
    archive: &Archive,
    filter: &[u8],
    out_dir: &Path,
) -> Result<u8> {
    // Refuse a bad archive before the first byte is written.
    let mut selected = Vec::new();
    let mut paths = Vec::new();
    for file in archive.files.iter().filter(|file| file.matches(filter)) {
        paths.push(cpk::safe_path(&file.dir, &file.name)?);
        selected.push(file);
    }
    refuse_collisions(out, &paths)?;
    fs::create_dir_all(out_dir)?;
    for (file, path) in selected.iter().zip(&paths) {
        let data = cpk::extract(source, file)?;
        write_file(out_dir, path, &data)?;
    }
    out.text(format_args!("extracted {} files\n", selected.len()));
    Ok(0)
}

/// Output paths that would overwrite each other on Windows or macOS (case is
/// ignored there; `%XX` names meet encoded bytes), or a file where another one
/// needs a folder: listed, then PathCollision, before anything is written.
fn refuse_collisions(out: &mut Output, paths: &[String]) -> Result<()> {
    let mut seen: HashMap<String, &str> = HashMap::new();
    let mut collisions = 0usize;
    for path in paths {
        match seen.entry(path.to_ascii_lowercase()) {
            std::collections::hash_map::Entry::Occupied(first) => {
                out.text(format_args!(
                    "collision {} and {}: the same file\n",
                    first.get(),
                    path
                ));
                collisions += 1;
            }
            std::collections::hash_map::Entry::Vacant(slot) => {
                slot.insert(path);
            }
        }
    }
    for path in paths {
        let lower = path.to_ascii_lowercase();
        for (slash, _) in lower.match_indices('/') {
            if let Some(file) = seen.get(&lower[..slash]) {
                out.text(format_args!(
                    "collision {file} and {path}: a file where a folder is needed\n"
                ));
                collisions += 1;
            }
        }
    }
    if collisions != 0 {
        fail!(PathCollision);
    }
    Ok(())
}

#[derive(Clone)]
struct BaseFile<'a> {
    file: File,
    source: Source<'a>,
}

fn same_content(mod_source: &Source, file: &File, base: &BaseFile) -> Result<bool> {
    // A size of 0 is a TOC without ExtractSize: only the data can tell.
    if file.extract_size != 0
        && base.file.extract_size != 0
        && file.extract_size != base.file.extract_size
    {
        return Ok(false);
    }
    Ok(cpk::extract(mod_source, file)? == cpk::extract(&base.source, &base.file)?)
}

struct Inner {
    /// Lower-case path of the base container, and of the file inside it.
    container: Vec<u8>,
    path: Vec<u8>,
    /// `dir/name` as the mod has it, for the report.
    shown: Vec<u8>,
    data: Vec<u8>,
}

struct Bind<'p> {
    out: &'p Path,
    inner: Vec<Inner>,
    written: u64,
    containers: u64,
    unresolved: u64,
    /// Files new to the game, and mod manager files at the top of a mod dir.
    added: u64,
    ignored: u64,
}

struct Diff<'a, 'p> {
    bind: Option<Bind<'p>>,
    base_files: HashMap<Vec<u8>, BaseFile<'a>>,
    /// The mod is a folder (bind/ layout), not a CPK.
    mod_is_directory: bool,
    /// Lower-case base paths without their extension -> the base file's path.
    stems: HashMap<Vec<u8>, Vec<u8>>,
    files: u64,
    added: u64,
    in_container: u64,
    changed: u64,
    same: u64,
    case_differs: u64,
}

impl Diff<'_, '_> {
    /// The deepest folder of `key` that is named after a base file: that file,
    /// and where in `key` the path inside it starts.
    fn container(&self, key: &[u8]) -> Option<(&[u8], usize)> {
        let mut end = key.len();
        while let Some(slash) = key[..end].iter().rposition(|&byte| byte == b'/') {
            if slash == 0 {
                return None;
            }
            if let Some(found) = self.stems.get(&key[..slash]) {
                return Some((found, slash + 1));
            }
            end = slash;
        }
        None
    }

    fn compare(&mut self, out: &mut Output, source: &Source, file: &File) -> Result<()> {
        self.files += 1;
        let lower = file.key().to_ascii_lowercase();
        let Some(found) = self.base_files.get(&lower) else {
            if let Some((container, inner)) = self.container(&lower) {
                let container = container.to_vec();
                self.in_container += 1;
                out.raw(b"in-container ")
                    .raw(&file.key())
                    .raw(b" container=")
                    .raw(&container)
                    .raw(b"\n");
                if let Some(bind) = &mut self.bind {
                    bind.inner.push(Inner {
                        container: container.to_ascii_lowercase(),
                        path: lower[inner..].to_vec(),
                        shown: file.key(),
                        data: cpk::extract(source, file)?,
                    });
                }
            } else {
                self.added += 1;
                out.raw(b"added ")
                    .raw(&file.key())
                    .text(format_args!(" extract=0x{:X}\n", file.extract_size));
                if let Some(bind) = &mut self.bind {
                    if self.mod_is_directory && file.dir.is_empty() {
                        bind.ignored += 1;
                        out.raw(b"ignored ")
                            .raw(&file.name)
                            .raw(b": top of the mod folder (mod manager data)\n");
                    } else {
                        // New to the game: under the mod's own name (#127).
                        let path = cpk::safe_path(&file.dir, &file.name)?;
                        write_file(bind.out, &path, &cpk::extract(source, file)?)?;
                        bind.added += 1;
                    }
                }
            }
            return Ok(());
        };
        let exact = file.dir == found.file.dir && file.name == found.file.name;
        let mark: &[u8] = if exact { b"" } else { b" case-differs" };
        if !exact {
            self.case_differs += 1;
        }
        if same_content(source, file, found)? {
            self.same += 1;
            out.raw(b"same ").raw(&file.key()).raw(mark).raw(b"\n");
        } else {
            self.changed += 1;
            out.raw(b"changed ")
                .raw(&file.key())
                .text(format_args!(
                    " extract=0x{:X} -> 0x{:X}",
                    found.file.extract_size, file.extract_size
                ))
                .raw(mark)
                .raw(b"\n");
            if let Some(bind) = &mut self.bind {
                // Under the base's name: that is the one the game asks for.
                let path = cpk::safe_path(&found.file.dir, &found.file.name)?;
                write_file(bind.out, &path, &cpk::extract(source, file)?)?;
                bind.written += 1;
            }
        }
        Ok(())
    }

    /// A changed container of the mod comes first, then the base's.
    fn load_container(&self, out_dir: &Path, key: &[u8], path: &str) -> Result<Vec<u8>> {
        match read_limited(&out_dir.join(path), cpk::MAX_FILE_SIZE) {
            Err(error::Error("FileNotFound")) => {
                let Some(found) = self.base_files.get(key) else {
                    fail!(ContainerNotFound)
                };
                cpk::extract(&found.source, &found.file)
            }
            other => other,
        }
    }

    fn accepts(&self, out_dir: &Path, key: &[u8], item: &Inner) -> Result<bool> {
        let Some(found) = self.base_files.get(key) else {
            return Ok(false);
        };
        let path = cpk::safe_path(&found.file.dir, &found.file.name)?;
        let bytes = self.load_container(out_dir, key, &path)?;
        Ok(pak::replace(&bytes, &item.path, &item.data)?.is_some())
    }

    /// Game files can share a name and differ in extension, like f021_000.fpc and
    /// f021_000.pac: the folder belongs to the one that holds the file.
    fn pick_container(&self, out_dir: &Path, item: &mut Inner) -> Result<()> {
        if self.accepts(out_dir, &item.container, item)? {
            return Ok(());
        }
        let Some(dot) = item.container.iter().rposition(|&byte| byte == b'.') else {
            return Ok(());
        };
        let extensions: [&[u8]; 6] = [b".pac", b".fpc", b".bin", b".abin", b".pak", b".arc"];
        for extension in extensions {
            let key = [&item.container[..dot], extension].concat();
            if key == item.container {
                continue;
            }
            if self.accepts(out_dir, &key, item)? {
                item.container = key;
                return Ok(());
            }
        }
        Ok(())
    }

    fn finish(&mut self, out: &mut Output) -> Result<u8> {
        let mut bind = self.bind.take().expect("bind mode");
        for item in &mut bind.inner {
            self.pick_container(bind.out, item)?;
        }
        bind.inner.sort_by(|a, b| a.container.cmp(&b.container));
        for group in bind.inner.chunk_by(|a, b| a.container == b.container) {
            let key = &group[0].container;
            let Some(found) = self.base_files.get(key) else {
                fail!(ContainerNotFound)
            };
            let path = cpk::safe_path(&found.file.dir, &found.file.name)?;
            let mut bytes = self.load_container(bind.out, key, &path)?;
            let mut changed = false;
            for item in group {
                if let Some(next) = pak::replace(&bytes, &item.path, &item.data)? {
                    bytes = next;
                    changed = true;
                } else {
                    bind.unresolved += 1;
                    out.raw(b"unresolved ")
                        .raw(&item.shown)
                        .text(format_args!(" container={path}\n"));
                }
            }
            if changed {
                write_file(bind.out, &path, &bytes)?;
                bind.containers += 1;
            }
        }
        out.text(format_args!(
            "bind files={} containers={} unresolved={} added={} ignored={}\n",
            bind.written, bind.containers, bind.unresolved, bind.added, bind.ignored
        ));
        Ok(if bind.unresolved == 0 { 0 } else { 1 })
    }
}

/// Every regular file under `root` (symbolic links are not followed), as
/// `/`-separated paths sorted bytewise: the order of a directory listing
/// differs between systems.
fn walk(root: &Path) -> Result<Vec<Vec<u8>>> {
    fn visit(dir: &Path, prefix: &[u8], paths: &mut Vec<Vec<u8>>) -> Result<()> {
        for entry in fs::read_dir(dir)? {
            let entry = entry?;
            let kind = entry.file_type()?;
            let name = arg_bytes(&entry.file_name());
            let path = if prefix.is_empty() {
                name
            } else {
                [prefix, b"/", &name].concat()
            };
            if kind.is_dir() {
                visit(&entry.path(), &path, paths)?;
            } else if kind.is_file() {
                paths.push(path);
            }
        }
        Ok(())
    }
    let mut paths = Vec::new();
    visit(root, b"", &mut paths)?;
    paths.sort();
    Ok(paths)
}

fn diff_command(out: &mut Output, args: &[OsString], bind_dir: Option<&Path>) -> Result<u8> {
    if args.len() < 2 {
        fail!(ExpectedModAndBase);
    }
    let mod_path = Path::new(&args[0]);
    let mod_is_directory = fs::metadata(mod_path)?.is_dir();
    let mod_container = if mod_is_directory {
        None
    } else {
        let container = Container::open(mod_path)?;
        if !container.is_cpk {
            fail!(ModIsNotCpk);
        }
        Some(container)
    };
    let base = Container::open(Path::new(&args[1]))?;
    let paths = &args[2..];
    if base.is_cpk && !paths.is_empty() {
        fail!(TooManyArguments);
    }
    if !base.is_cpk && paths.is_empty() {
        fail!(ExpectedCpkPathOnImage);
    }

    let mut diff = Diff {
        bind: None,
        base_files: HashMap::new(),
        mod_is_directory,
        stems: HashMap::new(),
        files: 0,
        added: 0,
        in_container: 0,
        changed: 0,
        same: 0,
        case_differs: 0,
    };
    for index in 0..paths.len().max(1) {
        let source = match paths.get(index) {
            Some(path) => {
                let extent = base.find(&arg_bytes(path))?;
                Source::new(&base.file, extent.offset, extent.size)
            }
            None => base.source(),
        };
        let archive = Archive::open(&source)?;
        for file in archive.files {
            let lower = file.key().to_ascii_lowercase();
            let dot = lower.iter().rposition(|&byte| byte == b'.');
            // No extension, or a name like `.hidden`, has no stem.
            if let Some(dot) = dot.filter(|&dot| dot > file.dir.len() + 1) {
                diff.stems
                    .entry(lower[..dot].to_vec())
                    .or_insert_with(|| file.key());
            }
            diff.base_files
                .entry(lower)
                .or_insert(BaseFile { file, source });
        }
    }

    if let Some(path) = bind_dir {
        fs::create_dir_all(path)?;
        diff.bind = Some(Bind {
            out: path,
            inner: Vec::new(),
            written: 0,
            containers: 0,
            unresolved: 0,
            added: 0,
            ignored: 0,
        });
    }
    match &mod_container {
        None => {
            for path in walk(mod_path)? {
                let file = fs::File::open(mod_path.join(bytes_path(&path)))?;
                let source = Source::new(&file, 0, file.metadata()?.len());
                let (parent, name) = match path.iter().rposition(|&byte| byte == b'/') {
                    Some(slash) => (&path[..slash], &path[slash + 1..]),
                    None => (&b""[..], &path[..]),
                };
                diff.compare(out, &source, &cpk::loose_file(&source, parent, name)?)?;
            }
        }
        Some(container) => {
            let source = container.source();
            for file in &Archive::open(&source)?.files {
                diff.compare(out, &source, file)?;
            }
        }
    }
    out.text(format_args!(
        "mod files={} added={} in_container={} changed={} same={} case_differs={} base files={}\n",
        diff.files,
        diff.added,
        diff.in_container,
        diff.changed,
        diff.same,
        diff.case_differs,
        diff.base_files.len()
    ));
    if diff.bind.is_some() {
        return diff.finish(out);
    }
    Ok(
        if diff.added == 0 && diff.in_container == 0 && diff.changed == 0 {
            0
        } else {
            1
        },
    )
}

fn patch_command(out: &mut Output, args: &[OsString]) -> Result<u8> {
    let [source, patch, output] = args else {
        fail!(ExpectedSourcePatchOutput)
    };
    let source = read_limited(Path::new(source), vcdiff::MAX_OUTPUT_SIZE)?;
    let patch = read_limited(Path::new(patch), vcdiff::MAX_OUTPUT_SIZE)?;
    let result = vcdiff::apply(&source, &patch)?;
    fs::write(output, &result.output)?;
    out.text(format_args!(
        "patched {} -> {} bytes, {} windows\n",
        source.len(),
        result.output.len(),
        result.windows
    ));
    Ok(0)
}

struct TracedCpk {
    /// A host file a prefix map points at, or None for a file on the image.
    owned_file: Option<fs::File>,
    base: u64,
    size: u64,
    archive: Archive,
}

fn hash_range(source: &Source, offset: u64, size: u64) -> Result<u64> {
    let mut hash = cpk::FNV_OFFSET;
    let mut buffer = vec![0u8; 65536];
    let mut done = 0u64;
    while done < size {
        let count = (size - done).min(buffer.len() as u64) as usize;
        source.read(offset + done, &mut buffer[..count])?;
        hash = cpk::fnv1a(hash, &buffer[..count]);
        done += count as u64;
    }
    Ok(hash)
}

fn host_path(maps: &[Vec<u8>], path: &[u8]) -> Result<Option<Vec<u8>>> {
    for map in maps {
        let Some(split) = map.iter().position(|&byte| byte == b'=') else {
            fail!(BadPrefixMap)
        };
        let prefix = &map[..split];
        if path.len() < prefix.len() || !path[..prefix.len()].eq_ignore_ascii_case(prefix) {
            continue;
        }
        let mut relative = &path[prefix.len()..];
        while let [b'/', rest @ ..] = relative {
            relative = rest;
        }
        return Ok(Some([&map[split + 1..], b"/", relative].concat()));
    }
    Ok(None)
}

fn open_traced(
    out: &mut Output,
    image: &Container,
    maps: &[Vec<u8>],
    path: &[u8],
) -> Result<TracedCpk> {
    let mut traced = match host_path(maps, path)? {
        Some(host) => {
            let file = fs::File::open(bytes_path(&host))?;
            let size = file.metadata()?.len();
            TracedCpk {
                owned_file: Some(file),
                base: 0,
                size,
                archive: Archive { files: Vec::new() },
            }
        }
        None => {
            let start = path
                .iter()
                .position(|&byte| byte == b':')
                .map_or(0, |colon| colon + 1);
            let extent = iso::find(&image.source(), &path[start..])?;
            TracedCpk {
                owned_file: None,
                base: extent.offset,
                size: extent.size,
                archive: Archive { files: Vec::new() },
            }
        }
    };
    traced.archive = Archive::open(&traced_source(&traced, image))?;
    let first_data = traced
        .archive
        .files
        .iter()
        .map(|file| file.offset)
        .min()
        .unwrap_or(traced.size);
    out.raw(path).text(format_args!(
        ": {} files, first data at 0x{:X}, size 0x{:X}\n",
        traced.archive.files.len(),
        first_data,
        traced.size
    ));
    Ok(traced)
}

fn traced_source<'a>(traced: &'a TracedCpk, image: &'a Container) -> Source<'a> {
    Source::new(
        traced.owned_file.as_ref().unwrap_or(&image.file),
        traced.base,
        traced.size,
    )
}

/// Like Zig's `std.fmt.parseInt` for the unsigned numbers of a trace.
fn parse_u64(text: &[u8], radix: u32) -> Result<u64> {
    let digits = text.strip_prefix(b"+").unwrap_or(text);
    if digits.is_empty() {
        fail!(InvalidCharacter);
    }
    let mut value: u64 = 0;
    for &byte in digits {
        let Some(digit) = (byte as char).to_digit(radix) else {
            fail!(InvalidCharacter)
        };
        value = value
            .checked_mul(radix as u64)
            .and_then(|value| value.checked_add(digit as u64))
            .ok_or(err!(Overflow))?;
    }
    Ok(value)
}

fn check_trace(out: &mut Output, args: &[OsString]) -> Result<u8> {
    if args.len() < 2 {
        fail!(ExpectedImageAndTrace);
    }
    let image = Container::open(Path::new(&args[0]))?;
    let maps: Vec<Vec<u8>> = args[2..].iter().map(|map| arg_bytes(map)).collect();
    let trace = read_limited(Path::new(&args[1]), cpk::MAX_FILE_SIZE)?;

    let mut opened: HashMap<&[u8], TracedCpk> = HashMap::new();
    let mut per_file: HashMap<Vec<u8>, u32> = HashMap::new();
    let (mut total, mut header, mut matched, mut mismatched, mut unclassified, mut skipped) =
        (0u64, 0u64, 0u64, 0u64, 0u64, 0u64);
    for raw_line in trace.split(|&byte| byte == b'\n').skip(1) {
        let mut line = raw_line;
        while let [rest @ .., b'\r'] = line {
            line = rest;
        }
        let mut fields = line.split(|&byte| byte == b',');
        let (Some(path), Some(offset_text), Some(size_text), Some(hash_text)) =
            (fields.next(), fields.next(), fields.next(), fields.next())
        else {
            continue;
        };
        if path.len() < 4 || !path[path.len() - 4..].eq_ignore_ascii_case(b".cpk") {
            skipped += 1;
            continue;
        }
        let offset = parse_u64(offset_text, 10)?;
        let size = parse_u64(size_text, 10)?;
        let hash = parse_u64(hash_text.strip_prefix(b"0x").unwrap_or(hash_text), 16)?;
        let end = offset.checked_add(size).ok_or(err!(OutOfBounds))?;
        total += 1;

        if !opened.contains_key(path) {
            let traced = open_traced(out, &image, &maps, path)?;
            opened.insert(path, traced);
        }
        let traced = &opened[path];

        let mut overlaps = false;
        let mut hits = Vec::new();
        for file in &traced.archive.files {
            let file_end = file.offset + file.size;
            if offset < file_end && file.offset < end {
                overlaps = true;
            }
            if offset >= file.offset && end <= file_end {
                hits.push(file);
            }
        }
        // Metadata (header, TOC, ITOC/ETOC) is every byte outside file data.
        if !overlaps {
            header += 1;
            continue;
        }
        let [hit] = hits[..] else {
            unclassified += 1;
            if unclassified <= 10 {
                out.raw(b"UNCLASSIFIED ")
                    .raw(path)
                    .text(format_args!(" 0x{offset:X}+0x{size:X}\n"));
            }
            continue;
        };
        let hit_key = hit.key();
        *per_file.entry(hit_key.clone()).or_insert(0) += 1;
        if hash_range(&traced_source(traced, &image), offset, size)? == hash {
            matched += 1;
        } else {
            mismatched += 1;
            if mismatched <= 10 {
                out.raw(b"MISMATCH ")
                    .raw(&hit_key)
                    .text(format_args!(" 0x{offset:X}+0x{size:X}\n"));
            }
        }
    }

    let mut keys: Vec<&Vec<u8>> = per_file.keys().collect();
    keys.sort();
    for key in keys.into_iter().take(20) {
        out.text(format_args!("  read {}x ", per_file[key]))
            .raw(key)
            .raw(b"\n");
    }
    out.text(format_args!(
        "cpk reads={total} header/toc={header} file_matched={matched} mismatched={mismatched} unclassified={unclassified} non_cpk={skipped}\n"
    ));
    Ok(if mismatched == 0 && unclassified == 0 {
        0
    } else {
        1
    })
}
