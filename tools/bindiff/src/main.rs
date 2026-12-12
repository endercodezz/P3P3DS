//! p3p-bindiff: positional byte comparison of two files and, with `--elf`, of
//! their ELF32 MIPS/PSP headers, segments and sections. Developer tool.
mod diff;
mod error;

use diff::{ByteDiff, ElfDiff, EntryChange, Header, Section, Segment};
use error::{fail, Result};
use std::ffi::OsString;
use std::fs;
use std::io::{self, Write as _};
use std::path::Path;

const USAGE: &str = "\
Usage: p3p-bindiff [--elf] [--json] [--] LEFT RIGHT
       p3p-bindiff --help | --version
Compare files positionally, optionally comparing ELF32 little-endian MIPS/PSP
metadata. Inputs must be smaller than 256 MiB each. Ranges are [start,end).
Exit: 0 identical, 1 different, 2 usage/input/output error.
Only the first 256 byte ranges are listed; counts cover the entire inputs.
--elf requires decrypted ELF/PRX; no decryption or relocation is performed.
Sections and segments are matched by table index, not by function or name.
";

const MAX_INPUT: u64 = 256 * 1024 * 1024;

fn main() {
    let args: Vec<OsString> = std::env::args_os().collect();
    let mut out = Vec::new();
    let code = report(&mut out, &args).and_then(|code| write_stdout(&out).map(|()| code));
    match code {
        Ok(code) => std::process::exit(code.into()),
        Err(error) => {
            eprintln!("p3p-bindiff: {error}");
            std::process::exit(2);
        }
    }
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
    }
}

/// Raw bytes to stdout. On Windows WriteFile directly, which waits on the
/// asynchronous pipes of Git Bash and writes names that are not UTF-8 to a console.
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
            fail!(WriteFailed);
        }
        rest = &rest[written as usize..];
    }
    Ok(())
}

#[cfg(not(windows))]
fn write_stdout(bytes: &[u8]) -> Result<()> {
    let mut stdout = io::stdout().lock();
    stdout.write_all(bytes)?;
    stdout.flush()?;
    Ok(())
}

#[cfg(unix)]
fn arg_bytes(arg: &std::ffi::OsStr) -> Vec<u8> {
    use std::os::unix::ffi::OsStrExt;
    arg.as_bytes().to_vec()
}

#[cfg(not(unix))]
fn arg_bytes(arg: &std::ffi::OsStr) -> Vec<u8> {
    arg.to_string_lossy().into_owned().into_bytes()
}

/// The whole file, refused when it reaches `MAX_INPUT` bytes, like the Zig
/// version's `readFileAlloc(.limited(...))`.
fn read_input(path: &Path) -> Result<Vec<u8>> {
    // Windows opens no folder as a file: ask first, for the Zig version's IsDir.
    if fs::metadata(path)?.is_dir() {
        fail!(IsDir);
    }
    let file = fs::File::open(path)?;
    let metadata = file.metadata()?;
    if metadata.len() >= MAX_INPUT {
        fail!(StreamTooLong);
    }
    let mut data = Vec::new();
    io::Read::read_to_end(&mut &file, &mut data)?;
    if data.len() as u64 >= MAX_INPUT {
        fail!(StreamTooLong);
    }
    Ok(data)
}

fn report(out: &mut Vec<u8>, args: &[OsString]) -> Result<u8> {
    if args.len() == 2 && args[1] == "--help" {
        out.extend_from_slice(USAGE.as_bytes());
        return Ok(0);
    }
    if args.len() == 2 && args[1] == "--version" {
        writeln!(out, "p3p-bindiff {} (Rust)", env!("CARGO_PKG_VERSION"))?;
        return Ok(0);
    }
    let (mut elf_mode, mut json, mut literal) = (false, false, false);
    let mut paths: Vec<&OsString> = Vec::new();
    for arg in &args[1..] {
        if !literal && arg == "--" {
            literal = true;
        } else if !literal && arg == "--elf" {
            if elf_mode {
                fail!(DuplicateOption);
            }
            elf_mode = true;
        } else if !literal && arg == "--json" {
            if json {
                fail!(DuplicateOption);
            }
            json = true;
        } else {
            if !literal && arg_bytes(arg).starts_with(b"-") {
                fail!(UnknownOption);
            }
            if paths.len() == 2 {
                fail!(ExpectedTwoPaths);
            }
            paths.push(arg);
        }
    }
    let [left_path, right_path] = paths[..] else {
        fail!(ExpectedTwoPaths)
    };
    let left = read_input(Path::new(left_path))?;
    let right = read_input(Path::new(right_path))?;
    // Validate both inputs completely before producing any success report.
    let elfs = if elf_mode {
        let a = diff::parse_elf(&left)?;
        let b = diff::parse_elf(&right)?;
        let changes = diff::compare_elf(&a, &b);
        Some((a.header, b.header, changes))
    } else {
        None
    };
    let bytes = diff::compare(&left, &right);
    if json {
        let mut j = Json(out);
        j.raw("{\"schema_version\":1,\"mode\":");
        j.string(if elf_mode { b"elf" } else { b"bytes" });
        j.raw(",\"left\":");
        j.string(&arg_bytes(left_path));
        j.raw(",\"right\":");
        j.string(&arg_bytes(right_path));
        j.raw(",\"equal\":");
        j.bool(bytes.equal());
        j.raw(",\"bytes\":");
        j.bytes(&bytes);
        j.raw(",\"elf\":");
        match &elfs {
            None => j.raw("null"),
            Some((left_header, right_header, changes)) => j.elf(left_header, right_header, changes),
        }
        j.raw("}\n");
    } else {
        text(out, &bytes, elfs.as_ref().map(|(_, _, changes)| changes))?;
    }
    Ok(if bytes.equal() { 0 } else { 1 })
}

fn text(out: &mut Vec<u8>, bytes: &ByteDiff, elf: Option<&ElfDiff>) -> Result<()> {
    writeln!(
        out,
        "{}",
        if bytes.equal() {
            "identical"
        } else {
            "different"
        }
    )?;
    writeln!(
        out,
        "left: {} bytes; right: {} bytes",
        bytes.left_size, bytes.right_size
    )?;
    writeln!(
        out,
        "changed: {}; added: {}; removed: {}",
        bytes.changed_bytes, bytes.added_bytes, bytes.removed_bytes
    )?;
    for range in &bytes.ranges {
        writeln!(out, "range: [0x{:x}, 0x{:x})", range.start, range.end)?;
    }
    if bytes.ranges_truncated {
        writeln!(out, "showing 256 of {} ranges", bytes.range_count)?;
    }
    if let Some(changes) = elf {
        for field in &changes.header {
            writeln!(
                out,
                "ELF {}: 0x{:x} -> 0x{:x}",
                field.field, field.left, field.right
            )?;
        }
        text_entries(out, "segment", &changes.segments, |j, s| j.segment(s))?;
        text_entries(out, "section", &changes.sections, |j, s| j.section(s))?;
    }
    Ok(())
}

fn text_entries<T>(
    out: &mut Vec<u8>,
    kind: &str,
    changes: &[EntryChange<T>],
    entry: impl Fn(&mut Json, &T),
) -> Result<()> {
    for change in changes {
        write!(
            out,
            "ELF {kind}[{}] {}\n  left: ",
            change.index,
            change.status.name()
        )?;
        Json(out).option(change.left.as_ref(), &entry);
        out.extend_from_slice(b"\n  right: ");
        Json(out).option(change.right.as_ref(), &entry);
        out.extend_from_slice(b"\n  content_equal: ");
        Json(out).option(change.content_equal.as_ref(), |j, &value| j.bool(value));
        out.push(b'\n');
    }
    Ok(())
}

/// JSON as Zig's `std.json.Stringify` writes it with default options: compact,
/// fields in declaration order, null optionals written, and a byte string that is
/// not valid UTF-8 written as an array of numbers.
struct Json<'o>(&'o mut Vec<u8>);

impl Json<'_> {
    fn raw(&mut self, text: &str) {
        self.0.extend_from_slice(text.as_bytes());
    }

    fn number(&mut self, value: u64) {
        self.raw(&value.to_string());
    }

    fn bool(&mut self, value: bool) {
        self.raw(if value { "true" } else { "false" });
    }

    fn string(&mut self, bytes: &[u8]) {
        if std::str::from_utf8(bytes).is_err() {
            self.0.push(b'[');
            for (index, &byte) in bytes.iter().enumerate() {
                if index != 0 {
                    self.0.push(b',');
                }
                self.number(byte as u64);
            }
            self.0.push(b']');
            return;
        }
        self.0.push(b'"');
        for &byte in bytes {
            match byte {
                b'\\' => self.raw("\\\\"),
                b'"' => self.raw("\\\""),
                0x08 => self.raw("\\b"),
                0x0C => self.raw("\\f"),
                b'\n' => self.raw("\\n"),
                b'\r' => self.raw("\\r"),
                b'\t' => self.raw("\\t"),
                0x00..=0x1F => self.raw(&format!("\\u{byte:04x}")),
                _ => self.0.push(byte),
            }
        }
        self.0.push(b'"');
    }

    fn option<T>(&mut self, value: Option<&T>, write: impl Fn(&mut Json, &T)) {
        match value {
            Some(value) => write(self, value),
            None => self.raw("null"),
        }
    }

    fn fields(&mut self, fields: &[(&str, u64)]) {
        for (index, (name, value)) in fields.iter().enumerate() {
            if index != 0 {
                self.0.push(b',');
            }
            self.raw(&format!("\"{name}\":"));
            self.number(*value);
        }
    }

    fn header(&mut self, header: &Header) {
        self.0.push(b'{');
        self.fields(&header.fields());
        self.0.push(b'}');
    }

    fn segment(&mut self, segment: &Segment) {
        self.0.push(b'{');
        self.fields(&segment.fields());
        self.0.push(b'}');
    }

    fn section(&mut self, section: &Section) {
        self.raw("{\"name\":");
        self.string(section.name);
        self.0.push(b',');
        self.fields(&section.fields.fields());
        self.0.push(b'}');
    }

    fn bytes(&mut self, bytes: &ByteDiff) {
        self.raw("{");
        self.fields(&[
            ("left_size", bytes.left_size as u64),
            ("right_size", bytes.right_size as u64),
            ("changed_bytes", bytes.changed_bytes as u64),
            ("added_bytes", bytes.added_bytes as u64),
            ("removed_bytes", bytes.removed_bytes as u64),
            ("range_count", bytes.range_count as u64),
        ]);
        self.raw(",\"ranges\":[");
        for (index, range) in bytes.ranges.iter().enumerate() {
            if index != 0 {
                self.0.push(b',');
            }
            self.raw(&format!(
                "{{\"start\":{},\"end\":{}}}",
                range.start, range.end
            ));
        }
        self.raw("],\"ranges_truncated\":");
        self.bool(bytes.ranges_truncated);
        self.raw("}");
    }

    fn changes<T>(&mut self, changes: &[EntryChange<T>], entry: impl Fn(&mut Json, &T)) {
        self.0.push(b'[');
        for (index, change) in changes.iter().enumerate() {
            if index != 0 {
                self.0.push(b',');
            }
            self.raw(&format!("{{\"index\":{},\"status\":", change.index));
            self.string(change.status.name().as_bytes());
            self.raw(",\"left\":");
            self.option(change.left.as_ref(), &entry);
            self.raw(",\"right\":");
            self.option(change.right.as_ref(), &entry);
            self.raw(",\"content_equal\":");
            self.option(change.content_equal.as_ref(), |j, &value| j.bool(value));
            self.0.push(b'}');
        }
        self.0.push(b']');
    }

    fn elf(&mut self, left: &Header, right: &Header, changes: &ElfDiff) {
        self.raw("{\"left_header\":");
        self.header(left);
        self.raw(",\"right_header\":");
        self.header(right);
        self.raw(",\"header_changes\":[");
        for (index, field) in changes.header.iter().enumerate() {
            if index != 0 {
                self.0.push(b',');
            }
            self.raw("{\"field\":");
            self.string(field.field.as_bytes());
            self.raw(&format!(
                ",\"left\":{},\"right\":{}}}",
                field.left, field.right
            ));
        }
        self.raw("],\"segment_changes\":");
        self.changes(&changes.segments, |j, s| j.segment(s));
        self.raw(",\"section_changes\":");
        self.changes(&changes.sections, |j, s| j.section(s));
        self.raw("}");
    }
}
