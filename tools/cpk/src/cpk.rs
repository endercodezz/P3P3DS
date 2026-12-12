//! CRI CPK archives: @UTF tables, the TOC file list and CRILAYLA decompression.
//! Inputs are community files: every offset is checked, and bad data is an
//! error, never a crash. experiments/cpk-check (CriFsV2Lib) is the independent
//! oracle this tool is compared with.
use crate::error::{err, fail, Result};
use std::fs::File as HostFile;

pub const MAX_TABLE_SIZE: u64 = 256 * 1024 * 1024;
pub const MAX_FILE_SIZE: u64 = 1024 * 1024 * 1024;

/// Random-access bytes: a host file, or a range of one (a CPK on an ISO).
#[derive(Clone, Copy)]
pub struct Source<'a> {
    pub file: &'a HostFile,
    pub base: u64,
    pub size: u64,
}

impl<'a> Source<'a> {
    pub fn new(file: &'a HostFile, base: u64, size: u64) -> Self {
        Source { file, base, size }
    }

    pub fn read(&self, offset: u64, buffer: &mut [u8]) -> Result<()> {
        let end = offset
            .checked_add(buffer.len() as u64)
            .ok_or(err!(OutOfBounds))?;
        if end > self.size {
            fail!(OutOfBounds);
        }
        let at = self.base.checked_add(offset).ok_or(err!(OutOfBounds))?;
        read_exact_at(self.file, buffer, at)
    }

    pub fn alloc(&self, offset: u64, size: u64, limit: u64) -> Result<Vec<u8>> {
        if size > limit || size > self.size {
            fail!(TooLarge);
        }
        let mut buffer = vec![0u8; size as usize];
        self.read(offset, &mut buffer)?;
        Ok(buffer)
    }
}

#[cfg(unix)]
fn read_exact_at(file: &HostFile, buffer: &mut [u8], offset: u64) -> Result<()> {
    use std::os::unix::fs::FileExt;
    file.read_exact_at(buffer, offset).map_err(Into::into)
}

#[cfg(windows)]
fn read_exact_at(file: &HostFile, mut buffer: &mut [u8], mut offset: u64) -> Result<()> {
    use std::os::windows::fs::FileExt;
    while !buffer.is_empty() {
        match file.seek_read(buffer, offset) {
            Ok(0) => fail!(EndOfFile),
            Ok(count) => {
                buffer = &mut buffer[count..];
                offset += count as u64;
            }
            Err(error) if error.kind() == std::io::ErrorKind::Interrupted => {}
            Err(error) => return Err(error.into()),
        }
    }
    Ok(())
}

const HAS_NAME: u8 = 0x10;
const HAS_DEFAULT: u8 = 0x20;
const HAS_ROW_STORAGE: u8 = 0x40;

const KIND_STRING: u8 = 10;

/// Byte size of a column type (the low 4 bits of its flags).
fn kind_size(kind: u8) -> Result<usize> {
    Ok(match kind {
        0 | 1 => 1,                   // u8, i8
        2 | 3 => 2,                   // u16, i16
        4 | 5 | 8 | KIND_STRING => 4, // u32, i32, f32, string
        6 | 7 | 9 | 11 => 8,          // u64, i64, f64, raw
        12 => 16,                     // guid
        _ => fail!(BadColumnType),
    })
}

fn be<const N: usize>(data: &[u8], offset: usize) -> Result<[u8; N]> {
    let end = offset.checked_add(N).ok_or(err!(OutOfBounds))?;
    let bytes = data.get(offset..end).ok_or(err!(OutOfBounds))?;
    Ok(bytes.try_into().expect("slice of N bytes"))
}

fn be_u16(data: &[u8], offset: usize) -> Result<u16> {
    be::<2>(data, offset).map(u16::from_be_bytes)
}

fn be_u32(data: &[u8], offset: usize) -> Result<u32> {
    be::<4>(data, offset).map(u32::from_be_bytes)
}

fn be_u64(data: &[u8], offset: usize) -> Result<u64> {
    be::<8>(data, offset).map(u64::from_be_bytes)
}

fn le_u32(data: &[u8], offset: usize) -> u32 {
    u32::from_le_bytes(data[offset..offset + 4].try_into().expect("4 bytes"))
}

struct Column<'a> {
    name: &'a [u8],
    kind: u8,
    default_offset: Option<usize>,
    row_offset: Option<usize>,
}

struct Table<'a> {
    data: &'a [u8],
    columns: Vec<Column<'a>>,
    rows_offset: usize,
    strings_offset: usize,
    row_size: usize,
    row_count: usize,
}

impl<'a> Table<'a> {
    fn parse(data: &'a [u8]) -> Result<Table<'a>> {
        if data.len() < 0x20 || &data[0..4] != b"@UTF" {
            fail!(BadTable);
        }
        let rows_offset = be_u16(data, 0x0A)? as usize + 8;
        let strings_offset = be_u32(data, 0x0C)? as usize + 8;
        let column_count = be_u16(data, 0x18)? as usize;
        let row_size = be_u16(data, 0x1A)? as usize;
        let row_count = be_u32(data, 0x1C)? as usize;
        let rows_bytes = row_size.checked_mul(row_count).ok_or(err!(BadTable))?;
        let rows_end = rows_offset.checked_add(rows_bytes).ok_or(err!(BadTable))?;
        if rows_end > data.len() || strings_offset > data.len() {
            fail!(BadTable);
        }
        // Rows of 0 bytes take no room, so the bound above does not limit their
        // count: a 2 KB TOC could list billions of files (#127).
        if row_size == 0 && row_count > 1 {
            fail!(BadTable);
        }

        let mut table = Table {
            data,
            columns: Vec::with_capacity(column_count),
            rows_offset,
            strings_offset,
            row_size,
            row_count,
        };
        let mut cursor = 0x20usize;
        let mut row_offset = 0usize;
        for _ in 0..column_count {
            if cursor >= data.len() {
                fail!(BadTable);
            }
            let flags = data[cursor];
            cursor += 1;
            let kind = flags & 0x0F;
            let size = kind_size(kind)?;
            let mut column = Column {
                name: b"",
                kind,
                default_offset: None,
                row_offset: None,
            };
            if flags & HAS_NAME != 0 {
                column.name = table.string_at(be_u32(data, cursor)?)?;
                cursor += 4;
            }
            if flags & HAS_DEFAULT != 0 {
                if cursor + size > data.len() {
                    fail!(BadTable);
                }
                column.default_offset = Some(cursor);
                cursor += size;
            }
            if flags & HAS_ROW_STORAGE != 0 {
                column.row_offset = Some(row_offset);
                row_offset += size;
            }
            table.columns.push(column);
        }
        if row_offset > row_size {
            fail!(BadTable);
        }
        Ok(table)
    }

    fn string_at(&self, offset: u32) -> Result<&'a [u8]> {
        let start = self
            .strings_offset
            .checked_add(offset as usize)
            .ok_or(err!(BadString))?;
        let data: &'a [u8] = self.data;
        if start >= data.len() {
            fail!(BadString);
        }
        let rest = &data[start..];
        let length = rest
            .iter()
            .position(|&byte| byte == 0)
            .ok_or(err!(BadString))?;
        Ok(&rest[..length])
    }

    fn column(&self, name: &[u8]) -> Option<usize> {
        self.columns.iter().position(|column| column.name == name)
    }

    fn value_offset(&self, column: usize, row: usize) -> Option<usize> {
        let column = &self.columns[column];
        match column.row_offset {
            Some(offset) => Some(self.rows_offset + row * self.row_size + offset),
            None => column.default_offset,
        }
    }

    /// None when the column has neither a row value nor a default.
    fn number(&self, column: usize, row: usize) -> Result<Option<u64>> {
        let Some(offset) = self.value_offset(column, row) else {
            return Ok(None);
        };
        Ok(Some(match self.columns[column].kind {
            0 | 1 => *self.data.get(offset).ok_or(err!(OutOfBounds))? as u64,
            2 | 3 => be_u16(self.data, offset)? as u64,
            4 | 5 => be_u32(self.data, offset)? as u64,
            6 | 7 => be_u64(self.data, offset)?,
            _ => fail!(BadColumnType),
        }))
    }

    fn string(&self, column: usize, row: usize) -> Result<&'a [u8]> {
        let Some(offset) = self.value_offset(column, row) else {
            return Ok(b"");
        };
        if self.columns[column].kind != KIND_STRING {
            fail!(BadColumnType);
        }
        self.string_at(be_u32(self.data, offset)?)
    }
}

/// Tables may be masked with a byte stream that starts at 0x5F and multiplies by 0x15.
fn unmask(data: &mut [u8]) {
    let mut mask: u8 = 0x5F;
    for byte in data {
        *byte ^= mask;
        mask = mask.wrapping_mul(0x15);
    }
}

/// A chunk is `magic`, 4 bytes of flags, a 64-bit little-endian size, then the table.
fn read_chunk(source: &Source, offset: u64, magic: &[u8; 4]) -> Result<Vec<u8>> {
    let mut header = [0u8; 16];
    source.read(offset, &mut header)?;
    if &header[0..4] != magic {
        fail!(BadChunk);
    }
    let size = u64::from_le_bytes(header[8..16].try_into().expect("8 bytes"));
    let start = offset
        .checked_add(header.len() as u64)
        .ok_or(err!(OutOfBounds))?;
    let mut data = source.alloc(start, size, MAX_TABLE_SIZE)?;
    if data.len() >= 4 && data[0..4] == *b"\x1F\x9E\xF3\xF5" {
        unmask(&mut data);
    }
    Ok(data)
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct File {
    pub dir: Vec<u8>,
    pub name: Vec<u8>,
    /// From the start of the CPK.
    pub offset: u64,
    /// Stored size; `extract_size` is the size the TOC gives after decompression.
    pub size: u64,
    pub extract_size: u64,
}

impl File {
    /// From the TOC alone: `extract` decides by the data, but reading it for every
    /// file of a listing means thousands of seeks across the image.
    pub fn listed_compressed(&self) -> bool {
        self.extract_size != 0 && self.extract_size != self.size
    }

    /// `dir/name`.
    pub fn key(&self) -> Vec<u8> {
        let mut key = Vec::with_capacity(self.dir.len() + 1 + self.name.len());
        key.extend_from_slice(&self.dir);
        key.push(b'/');
        key.extend_from_slice(&self.name);
        key
    }

    /// Case-insensitive substring of `dir/name`.
    pub fn matches(&self, filter: &[u8]) -> bool {
        filter.is_empty() || find_ignore_case(&self.key(), filter)
    }
}

pub fn find_ignore_case(haystack: &[u8], needle: &[u8]) -> bool {
    needle.is_empty()
        || haystack
            .windows(needle.len())
            .any(|window| window.eq_ignore_ascii_case(needle))
}

pub struct Archive {
    pub files: Vec<File>,
}

impl Archive {
    pub fn open(source: &Source) -> Result<Archive> {
        let header_data = read_chunk(source, 0, b"CPK ")?;
        let header = Table::parse(&header_data)?;
        if header.row_count == 0 {
            fail!(BadTable);
        }
        let toc_column = header.column(b"TocOffset").ok_or(err!(NoToc))?;
        let content_column = header.column(b"ContentOffset").ok_or(err!(MissingColumn))?;
        let toc_offset = header.number(toc_column, 0)?.ok_or(err!(NoToc))?;
        let mut content_offset = header
            .number(content_column, 0)?
            .ok_or(err!(MissingColumn))?;
        if toc_offset == 0 {
            fail!(NoToc);
        }
        // File offsets count from the TOC when it comes before the content.
        content_offset = content_offset.min(toc_offset);

        let toc_data = read_chunk(source, toc_offset, b"TOC ")?;
        let toc = Table::parse(&toc_data)?;
        let name = toc.column(b"FileName").ok_or(err!(MissingColumn))?;
        let size = toc.column(b"FileSize").ok_or(err!(MissingColumn))?;
        let offset = toc.column(b"FileOffset").ok_or(err!(MissingColumn))?;
        let dir = toc.column(b"DirName");
        let extract_column = toc.column(b"ExtractSize");

        let mut files = Vec::with_capacity(toc.row_count);
        for row in 0..toc.row_count {
            let dir = match dir {
                Some(column) => toc.string(column, row)?,
                None => b"",
            };
            let name = toc.string(name, row)?;
            let size = toc.number(size, row)?.ok_or(err!(MissingColumn))?;
            let extract_size = match extract_column {
                Some(column) => toc.number(column, row)?.unwrap_or(0),
                None => 0,
            };
            let relative = toc.number(offset, row)?.ok_or(err!(MissingColumn))?;
            let offset = relative
                .checked_add(content_offset)
                .ok_or(err!(OutOfBounds))?;
            let end = offset.checked_add(size).ok_or(err!(OutOfBounds))?;
            if end > source.size && size != 0 {
                fail!(OutOfBounds);
            }
            files.push(File {
                dir: dir.to_vec(),
                name: name.to_vec(),
                offset,
                size,
                extract_size,
            });
        }
        Ok(Archive { files })
    }
}

const LAYLA_PREFIX: usize = 0x100;
const LAYLA_HEADER: usize = 0x10;

fn is_compressed(source: &Source, file: &File) -> Result<bool> {
    if file.size < LAYLA_HEADER as u64 {
        return Ok(false);
    }
    let mut magic = [0u8; 8];
    source.read(file.offset, &mut magic)?;
    Ok(&magic == b"CRILAYLA")
}

/// A file outside any archive, such as one in a `bind/` folder: all of `source`.
pub fn loose_file(source: &Source, dir: &[u8], name: &[u8]) -> Result<File> {
    let mut file = File {
        dir: dir.to_vec(),
        name: name.to_vec(),
        offset: 0,
        size: source.size,
        extract_size: source.size,
    };
    if is_compressed(source, &file)? {
        let mut header = [0u8; LAYLA_HEADER];
        source.read(0, &mut header)?;
        file.extract_size = le_u32(&header, 8) as u64 + LAYLA_PREFIX as u64;
    }
    Ok(file)
}

/// The file's content, decompressed when it is CRILAYLA.
pub fn extract(source: &Source, file: &File) -> Result<Vec<u8>> {
    if file.size == 0 {
        return Ok(Vec::new());
    }
    if !is_compressed(source, file)? {
        return source.alloc(file.offset, file.size, MAX_FILE_SIZE);
    }
    let mut header = [0u8; LAYLA_HEADER];
    source.read(file.offset, &mut header)?;
    // Some archives store a size smaller than the compressed data: trust the data's header.
    let stream_size = le_u32(&header, 12) as u64 + (LAYLA_HEADER + LAYLA_PREFIX) as u64;
    let raw = source.alloc(file.offset, file.size.max(stream_size), MAX_FILE_SIZE)?;
    decompress(&raw)
}

struct BitReader<'a> {
    data: &'a [u8],
    position: usize,
    bits_left: u32,
}

impl BitReader<'_> {
    /// The stream runs backwards from the prefix to the end of the header, MSB first.
    fn take(&mut self, count: u32) -> Result<u16> {
        let mut result: u16 = 0;
        let mut remaining = count;
        while remaining != 0 {
            if self.bits_left == 0 {
                if self.position == LAYLA_HEADER {
                    fail!(TruncatedStream);
                }
                self.position -= 1;
                self.bits_left = 8;
            }
            let now = remaining.min(self.bits_left);
            let shift = self.bits_left - now;
            let mask = (1u16 << now) - 1;
            result = (result << now) | ((self.data[self.position] as u16 >> shift) & mask);
            self.bits_left -= now;
            remaining -= now;
        }
        Ok(result)
    }
}

/// LZSS written from the end of the output; the first 0x100 bytes are stored
/// uncompressed after the stream.
pub fn decompress(data: &[u8]) -> Result<Vec<u8>> {
    if data.len() < LAYLA_HEADER || &data[0..8] != b"CRILAYLA" {
        fail!(BadStream);
    }
    let body_size = le_u32(data, 8) as u64;
    let prefix_offset = le_u32(data, 12) as u64 + LAYLA_HEADER as u64;
    if prefix_offset + LAYLA_PREFIX as u64 > data.len() as u64 {
        fail!(TruncatedStream);
    }
    if body_size + LAYLA_PREFIX as u64 > MAX_FILE_SIZE {
        fail!(TooLarge);
    }

    let start = prefix_offset as usize;
    let mut out = vec![0u8; body_size as usize + LAYLA_PREFIX];
    out[..LAYLA_PREFIX].copy_from_slice(&data[start..start + LAYLA_PREFIX]);

    let mut bits = BitReader {
        data,
        position: start,
        bits_left: 0,
    };
    let mut write = out.len(); // one past the next byte to write
    const WIDTHS: [u32; 4] = [2, 3, 5, 8];
    while write > LAYLA_PREFIX {
        if bits.take(1)? == 0 {
            write -= 1;
            out[write] = bits.take(8)? as u8;
            continue;
        }
        let distance = bits.take(13)? as usize + 3;
        let mut length = 3usize;
        let mut level = 0usize;
        loop {
            let width = WIDTHS[level];
            let value = bits.take(width)?;
            length += value as usize;
            if value != (1u16 << width) - 1 {
                break;
            }
            level = (level + 1).min(WIDTHS.len() - 1);
        }
        if length > write - LAYLA_PREFIX {
            fail!(CorruptStream);
        }
        for _ in 0..length {
            write -= 1;
            let from = write + distance;
            if from >= out.len() {
                fail!(CorruptStream);
            }
            out[write] = out[from];
        }
    }
    Ok(out)
}

pub const FNV_OFFSET: u64 = 0xCBF29CE484222325;

pub fn fnv1a(hash: u64, data: &[u8]) -> u64 {
    data.iter().fold(hash, |result, &byte| {
        (result ^ byte as u64).wrapping_mul(0x100000001B3)
    })
}

fn is_reserved_name(component: &[u8]) -> bool {
    let stem = &component[..component
        .iter()
        .position(|&byte| byte == b'.')
        .unwrap_or(component.len())];
    if [b"con", b"prn", b"aux", b"nul"]
        .iter()
        .any(|name| stem.eq_ignore_ascii_case(*name))
    {
        return true;
    }
    stem.len() == 4
        && stem[3].is_ascii_digit()
        && (stem[..3].eq_ignore_ascii_case(b"com") || stem[..3].eq_ignore_ascii_case(b"lpt"))
}

/// A relative path for `dir/name` that stays inside the output directory on
/// Windows and Linux, or UnsafePath. Bytes above ASCII (Shift-JIS names)
/// become %XX.
pub fn safe_path(dir: &[u8], name: &[u8]) -> Result<String> {
    let mut out = String::new();
    for (index, part) in [dir, name].into_iter().enumerate() {
        if index == 0 && part.is_empty() {
            continue;
        }
        for component in part.split(|&byte| byte == b'/' || byte == b'\\') {
            if component.is_empty() || is_reserved_name(component) {
                fail!(UnsafePath);
            }
            let last = component[component.len() - 1];
            if last == b'.' || last == b' ' {
                fail!(UnsafePath); // also `.` and `..`
            }
            if !out.is_empty() {
                out.push('/');
            }
            for &byte in component {
                if byte < 0x20 || byte == 0x7F || b"<>:\"|?*".contains(&byte) {
                    fail!(UnsafePath);
                }
                if byte < 0x80 {
                    out.push(byte as char);
                } else {
                    out.push_str(&format!("%{byte:02X}"));
                }
            }
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn literal_and_copy_blocks_decompress_from_the_end() {
        // Written backwards: literals 'c', 'b', 'a', then 3 bytes copied from
        // distance 3, which gives "abcabc" after the prefix.
        let mut stream = vec![0u8; LAYLA_HEADER + 8 + LAYLA_PREFIX];
        stream[0..8].copy_from_slice(b"CRILAYLA");
        stream[8..12].copy_from_slice(&6u32.to_le_bytes());
        stream[12..16].copy_from_slice(&8u32.to_le_bytes());
        for (index, byte) in stream[LAYLA_HEADER + 8..].iter_mut().enumerate() {
            *byte = index as u8;
        }
        let bit_text = "0".to_owned()
            + "01100011"
            + "0"
            + "01100010"
            + "0"
            + "01100001"
            + "1"
            + "0000000000000"
            + "00";
        let mut position = LAYLA_HEADER + 8;
        let mut used = 8;
        for bit in bit_text.bytes() {
            if used == 8 {
                position -= 1;
                used = 0;
            }
            if bit == b'1' {
                stream[position] |= 0x80u8 >> used;
            }
            used += 1;
        }
        let out = decompress(&stream).unwrap();
        assert_eq!(out.len(), LAYLA_PREFIX + 6);
        assert_eq!(&out[LAYLA_PREFIX..], b"abcabc");
        assert_eq!(out[0xFF], 0xFF);
    }

    #[test]
    fn a_short_stream_is_an_error() {
        let mut stream = vec![0xFFu8; LAYLA_HEADER + 1 + LAYLA_PREFIX];
        stream[0..8].copy_from_slice(b"CRILAYLA");
        stream[8..12].copy_from_slice(&6u32.to_le_bytes());
        stream[12..16].copy_from_slice(&1u32.to_le_bytes());
        assert_eq!(decompress(&stream), Err(err!(TruncatedStream)));
        stream[12..16].copy_from_slice(&0x7FFF_FFFFu32.to_le_bytes());
        assert_eq!(decompress(&stream), Err(err!(TruncatedStream)));
    }

    #[test]
    fn unsafe_paths_are_refused() {
        let bad: [(&[u8], &[u8]); 15] = [
            (b"..", b"a"),
            (b"a/../..", b"b"),
            (b"", b"../a"),
            (b"/etc", b"a"),
            (b"C:", b"a"),
            (b"a\\..", b"b"),
            (b"", b""),
            (b"a", b"b/"),
            (b"", b"NUL.txt"),
            (b"", b"com1"),
            (b"", b"a."),
            (b"", b"a b "),
            (b"", b"a\x01"),
            (b"", b"a:b"),
            (b".", b"a"),
        ];
        for (dir, name) in bad {
            assert_eq!(
                safe_path(dir, name),
                Err(err!(UnsafePath)),
                "{dir:?} {name:?}"
            );
        }
    }

    #[test]
    fn safe_paths_keep_their_directories() {
        assert_eq!(
            safe_path(b"data\\battle", b"a.bin").unwrap(),
            "data/battle/a.bin"
        );
        assert_eq!(safe_path(b"", b"\x83\xA0.bin").unwrap(), "%83%A0.bin");
    }

    #[test]
    fn rows_of_no_bytes_cannot_be_counted_in_billions() {
        let mut data = [0u8; 0x40];
        data[0..4].copy_from_slice(b"@UTF");
        data[0x0A..0x0C].copy_from_slice(&0x18u16.to_be_bytes()); // rows at 0x20
        data[0x0C..0x10].copy_from_slice(&0x18u32.to_be_bytes()); // strings at 0x20
        data[0x1C..0x20].copy_from_slice(&0xFFFF_FFFFu32.to_be_bytes());
        assert!(matches!(Table::parse(&data), Err(error) if error == err!(BadTable)));
        data[0x1C..0x20].copy_from_slice(&1u32.to_be_bytes());
        assert!(Table::parse(&data).is_ok());
    }

    #[test]
    fn table_masking_is_its_own_inverse() {
        let mut data = *b"@UTF....";
        unmask(&mut data);
        assert_eq!(&data[0..4], b"\x1F\x9E\xF3\xF5");
        unmask(&mut data);
        assert_eq!(&data, b"@UTF....");
    }

    #[test]
    fn fnv1a_64() {
        assert_eq!(fnv1a(FNV_OFFSET, b"a"), 0xAF63DC4C8601EC8C);
    }
}
