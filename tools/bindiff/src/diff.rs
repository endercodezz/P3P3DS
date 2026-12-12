//! Positional byte comparison and ELF32 little-endian MIPS/PSP metadata.
use crate::error::{fail, Result};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Range {
    pub start: usize,
    pub end: usize,
}

pub const MAX_RANGES: usize = 256;

#[derive(Debug)]
pub struct ByteDiff {
    pub left_size: usize,
    pub right_size: usize,
    pub changed_bytes: usize,
    pub added_bytes: usize,
    pub removed_bytes: usize,
    pub range_count: usize,
    pub ranges: Vec<Range>,
    pub ranges_truncated: bool,
}

impl ByteDiff {
    pub fn equal(&self) -> bool {
        self.changed_bytes == 0 && self.added_bytes == 0 && self.removed_bytes == 0
    }

    fn push(&mut self, range: Range) {
        self.range_count += 1;
        if self.ranges.len() < MAX_RANGES {
            self.ranges.push(range);
        } else {
            self.ranges_truncated = true;
        }
    }
}

/// Positional comparison; ranges are half-open and include a missing tail.
/// Output stays bounded without stopping the comparison or losing total counts.
pub fn compare(left: &[u8], right: &[u8]) -> ByteDiff {
    let common = left.len().min(right.len());
    let total = left.len().max(right.len());
    let mut result = ByteDiff {
        left_size: left.len(),
        right_size: right.len(),
        changed_bytes: 0,
        added_bytes: right.len() - common,
        removed_bytes: left.len() - common,
        range_count: 0,
        ranges: Vec::new(),
        ranges_truncated: false,
    };
    let mut start: Option<usize> = None;
    for i in 0..total {
        let different = i >= common || left[i] != right[i];
        if i < common && different {
            result.changed_bytes += 1;
        }
        match (different, start) {
            (true, None) => start = Some(i),
            (false, Some(begin)) => {
                result.push(Range {
                    start: begin,
                    end: i,
                });
                start = None;
            }
            _ => {}
        }
    }
    if let Some(begin) = start {
        result.push(Range {
            start: begin,
            end: total,
        });
    }
    result
}

/// Generates a struct of integer fields with its field names in order, for the
/// field-by-field comparison and JSON output the Zig version got by reflection.
macro_rules! fields {
    ($(#[$meta:meta])* pub struct $name:ident { $($field:ident: $kind:ty,)* }) => {
        $(#[$meta])*
        #[derive(Clone, Copy, Debug, PartialEq, Eq)]
        pub struct $name { $(pub $field: $kind,)* }

        impl $name {
            pub fn fields(&self) -> Vec<(&'static str, u64)> {
                vec![$((stringify!($field), self.$field as u64),)*]
            }
        }
    };
}

fields! {
    pub struct Header {
        os_abi: u8,
        abi_version: u8,
        elf_type: u16,
        machine: u16,
        version: u32,
        entry: u32,
        program_offset: u32,
        section_offset: u32,
        flags: u32,
        header_size: u16,
        program_entry_size: u16,
        program_count: u16,
        section_entry_size: u16,
        section_count: u16,
        string_table_index: u16,
    }
}

fields! {
    pub struct Segment {
        kind: u32,
        file_offset: u32,
        virtual_address: u32,
        physical_address: u32,
        file_size: u32,
        memory_size: u32,
        flags: u32,
        alignment: u32,
    }
}

fields! {
    /// A section without its name, which `Section` adds.
    pub struct SectionFields {
        name_offset: u32,
        kind: u32,
        flags: u32,
        virtual_address: u32,
        file_offset: u32,
        size: u32,
        link: u32,
        info: u32,
        alignment: u32,
        entry_size: u32,
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Section<'a> {
    pub name: &'a [u8],
    pub fields: SectionFields,
}

pub struct Elf<'a> {
    pub header: Header,
    pub segments: Vec<Segment>,
    pub sections: Vec<Section<'a>>,
    pub bytes: &'a [u8],
}

fn span(bytes: &[u8], offset: usize, size: usize) -> Result<&[u8]> {
    if offset > bytes.len() || size > bytes.len() - offset {
        fail!(TruncatedElf);
    }
    Ok(&bytes[offset..offset + size])
}

fn u16_at(bytes: &[u8], offset: usize) -> u16 {
    u16::from_le_bytes([bytes[offset], bytes[offset + 1]])
}

fn u32_at(bytes: &[u8], offset: usize) -> u32 {
    u32::from_le_bytes(bytes[offset..offset + 4].try_into().expect("4 bytes"))
}

fn table_span(bytes: &[u8], offset: u32, count: u16, stride: u16) -> Result<()> {
    if count == 0 {
        return Ok(());
    }
    if offset < 52 {
        fail!(InvalidTableOffset);
    }
    let size = count as u64 * stride as u64;
    let Ok(size) = usize::try_from(size) else {
        fail!(TruncatedElf)
    };
    span(bytes, offset as usize, size).map(|_| ())
}

/// Only metadata and file bytes are read. Do not reproduce PSPRecomp's
/// load/relocate/import/Allegrex pipeline here (elf32.hpp::Elf32Image).
pub fn parse_elf(bytes: &[u8]) -> Result<Elf<'_>> {
    if bytes.starts_with(b"~PSP") {
        fail!(EncryptedPsp);
    }
    if bytes.starts_with(b"\x00PBP") {
        fail!(PbpContainer);
    }
    span(bytes, 0, 52)?;
    if &bytes[0..4] != b"\x7fELF" {
        fail!(NotElf);
    }
    if bytes[4] != 1 || bytes[5] != 1 {
        fail!(UnsupportedElfEncoding);
    }
    if bytes[6] != 1 || u32_at(bytes, 20) != 1 {
        fail!(InvalidElfVersion);
    }
    if u16_at(bytes, 18) != 8 {
        fail!(UnsupportedMachine);
    }
    let h = Header {
        os_abi: bytes[7],
        abi_version: bytes[8],
        elf_type: u16_at(bytes, 16),
        machine: u16_at(bytes, 18),
        version: u32_at(bytes, 20),
        entry: u32_at(bytes, 24),
        program_offset: u32_at(bytes, 28),
        section_offset: u32_at(bytes, 32),
        flags: u32_at(bytes, 36),
        header_size: u16_at(bytes, 40),
        program_entry_size: u16_at(bytes, 42),
        program_count: u16_at(bytes, 44),
        section_entry_size: u16_at(bytes, 46),
        section_count: u16_at(bytes, 48),
        string_table_index: u16_at(bytes, 50),
    };
    if h.header_size != 52 {
        fail!(InvalidHeaderSize);
    }
    if h.program_count == 0xffff
        || h.string_table_index == 0xffff
        || (h.section_count == 0 && h.section_offset != 0)
    {
        fail!(ExtendedNumberingUnsupported);
    }
    if (h.program_count > 0 && h.program_entry_size < 32)
        || (h.section_count > 0 && h.section_entry_size < 40)
    {
        fail!(InvalidTableEntrySize);
    }
    table_span(
        bytes,
        h.program_offset,
        h.program_count,
        h.program_entry_size,
    )?;
    table_span(
        bytes,
        h.section_offset,
        h.section_count,
        h.section_entry_size,
    )?;

    let mut segments = Vec::with_capacity(h.program_count as usize);
    for i in 0..h.program_count as usize {
        let p = span(
            bytes,
            h.program_offset as usize + i * h.program_entry_size as usize,
            32,
        )?;
        let s = Segment {
            kind: u32_at(p, 0),
            file_offset: u32_at(p, 4),
            virtual_address: u32_at(p, 8),
            physical_address: u32_at(p, 12),
            file_size: u32_at(p, 16),
            memory_size: u32_at(p, 20),
            flags: u32_at(p, 24),
            alignment: u32_at(p, 28),
        };
        if s.file_size > 0 {
            span(bytes, s.file_offset as usize, s.file_size as usize)?;
        }
        if s.kind == 1 && s.memory_size < s.file_size {
            fail!(InvalidLoadSize);
        }
        if s.virtual_address as u64 + s.memory_size as u64 > 0x1_0000_0000 {
            fail!(AddressOverflow);
        }
        segments.push(s);
    }

    let mut sections = Vec::with_capacity(h.section_count as usize);
    for i in 0..h.section_count as usize {
        let p = span(
            bytes,
            h.section_offset as usize + i * h.section_entry_size as usize,
            40,
        )?;
        let fields = SectionFields {
            name_offset: u32_at(p, 0),
            kind: u32_at(p, 4),
            flags: u32_at(p, 8),
            virtual_address: u32_at(p, 12),
            file_offset: u32_at(p, 16),
            size: u32_at(p, 20),
            link: u32_at(p, 24),
            info: u32_at(p, 28),
            alignment: u32_at(p, 32),
            entry_size: u32_at(p, 36),
        };
        if fields.kind != 8 && fields.size > 0 {
            span(bytes, fields.file_offset as usize, fields.size as usize)?;
        }
        if fields.virtual_address as u64 + fields.size as u64 > 0x1_0000_0000 {
            fail!(AddressOverflow);
        }
        sections.push(Section { name: b"", fields });
    }

    if h.string_table_index != 0 {
        let Some(strings) = sections
            .get(h.string_table_index as usize)
            .map(|s| s.fields)
        else {
            fail!(InvalidStringTable)
        };
        if strings.kind != 3 {
            fail!(InvalidStringTable);
        }
        let names = span(bytes, strings.file_offset as usize, strings.size as usize)?;
        for section in &mut sections {
            let offset = section.fields.name_offset as usize;
            if offset >= names.len() {
                fail!(InvalidSectionName);
            }
            let tail = &names[offset..];
            let Some(end) = tail.iter().position(|&byte| byte == 0) else {
                fail!(InvalidSectionName)
            };
            section.name = &tail[..end];
        }
    } else if sections
        .iter()
        .any(|section| section.fields.name_offset != 0)
    {
        fail!(InvalidSectionName);
    }
    Ok(Elf {
        header: h,
        segments,
        sections,
        bytes,
    })
}

pub struct FieldChange {
    pub field: &'static str,
    pub left: u64,
    pub right: u64,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Status {
    Added,
    Removed,
    Modified,
}

impl Status {
    pub fn name(self) -> &'static str {
        match self {
            Status::Added => "added",
            Status::Removed => "removed",
            Status::Modified => "modified",
        }
    }
}

pub struct EntryChange<T> {
    pub index: usize,
    pub status: Status,
    pub left: Option<T>,
    pub right: Option<T>,
    pub content_equal: Option<bool>,
}

pub struct ElfDiff<'a> {
    pub header: Vec<FieldChange>,
    pub segments: Vec<EntryChange<Segment>>,
    pub sections: Vec<EntryChange<Section<'a>>>,
}

/// `size` bytes at `offset`, checked by `parse_elf` unless `size` is 0: an
/// empty entry may point anywhere.
fn file_bytes(bytes: &[u8], offset: u32, size: u32) -> &[u8] {
    if size == 0 {
        return &[];
    }
    &bytes[offset as usize..offset as usize + size as usize]
}

/// A table entry: its file bytes, if it has any in the file.
trait Entry: Copy + PartialEq {
    fn payload<'b>(&self, bytes: &'b [u8]) -> Option<&'b [u8]>;
}

impl Entry for Segment {
    fn payload<'b>(&self, bytes: &'b [u8]) -> Option<&'b [u8]> {
        Some(file_bytes(bytes, self.file_offset, self.file_size))
    }
}

impl Entry for Section<'_> {
    fn payload<'b>(&self, bytes: &'b [u8]) -> Option<&'b [u8]> {
        if self.fields.kind == 8 {
            return None; // SHT_NOBITS has no file payload.
        }
        Some(file_bytes(bytes, self.fields.file_offset, self.fields.size))
    }
}

fn compare_entries<T: Entry>(
    left: &[T],
    right: &[T],
    a_bytes: &[u8],
    b_bytes: &[u8],
) -> Vec<EntryChange<T>> {
    let mut out = Vec::new();
    for i in 0..left.len().max(right.len()) {
        let a = left.get(i).copied();
        let b = right.get(i).copied();
        let mut content_equal = None;
        if let (Some(a), Some(b)) = (a, b) {
            if let (Some(ap), Some(bp)) = (a.payload(a_bytes), b.payload(b_bytes)) {
                content_equal = Some(ap == bp);
            }
            if a == b && content_equal != Some(false) {
                continue;
            }
        }
        let status = match (a, b) {
            (None, _) => Status::Added,
            (_, None) => Status::Removed,
            _ => Status::Modified,
        };
        out.push(EntryChange {
            index: i,
            status,
            left: a,
            right: b,
            content_equal,
        });
    }
    out
}

pub fn compare_elf<'a>(left: &Elf<'a>, right: &Elf<'a>) -> ElfDiff<'a> {
    let header = left
        .header
        .fields()
        .into_iter()
        .zip(right.header.fields())
        .filter(|((_, a), (_, b))| a != b)
        .map(|((field, left), (_, right))| FieldChange { field, left, right })
        .collect();
    ElfDiff {
        header,
        segments: compare_entries(&left.segments, &right.segments, left.bytes, right.bytes),
        sections: compare_entries(&left.sections, &right.sections, left.bytes, right.bytes),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::error::err;

    #[test]
    fn positional_differences_include_missing_tails_and_half_open_ranges() {
        let d = compare(b"abcdef", b"aXcYe!");
        assert_eq!(d.changed_bytes, 3);
        assert_eq!(
            d.ranges,
            [
                Range { start: 1, end: 2 },
                Range { start: 3, end: 4 },
                Range { start: 5, end: 6 }
            ]
        );
        let tail = compare(b"abc", b"aX");
        assert_eq!(tail.changed_bytes, 1);
        assert_eq!(tail.removed_bytes, 1);
        assert_eq!(tail.ranges[0].end, 3);
    }

    #[test]
    fn empty_inputs_and_bounded_report_retain_complete_counts() {
        assert!(compare(b"", b"").equal());
        let left = [0u8; 600];
        let right: Vec<u8> = (0..600).map(|i| (i % 2) as u8).collect();
        let d = compare(&left, &right);
        assert_eq!(d.changed_bytes, 300);
        assert_eq!(d.range_count, 300);
        assert_eq!(d.ranges.len(), 256);
        assert!(d.ranges_truncated);
    }

    fn minimal_elf() -> [u8; 52] {
        let mut b = [0u8; 52];
        b[0..7].copy_from_slice(b"\x7fELF\x01\x01\x01");
        b[16..18].copy_from_slice(&0xffa0u16.to_le_bytes());
        b[18..20].copy_from_slice(&8u16.to_le_bytes());
        b[20..24].copy_from_slice(&1u32.to_le_bytes());
        b[40..42].copy_from_slice(&52u16.to_le_bytes());
        b
    }

    fn error_of(bytes: &[u8]) -> crate::error::Error {
        parse_elf(bytes).err().expect("an error")
    }

    #[test]
    fn prx_without_section_tables_and_every_truncated_header() {
        let bytes = minimal_elf();
        let elf = parse_elf(&bytes).unwrap();
        assert_eq!(elf.header.elf_type, 0xffa0);
        for n in 0..bytes.len() {
            assert_eq!(error_of(&bytes[..n]), err!(TruncatedElf));
        }
        let mut change = bytes;
        change[24..28].copy_from_slice(&0x1234u32.to_le_bytes());
        let other = parse_elf(&change).unwrap();
        let d = compare_elf(&elf, &other);
        assert_eq!(d.header.len(), 1);
        assert_eq!(d.header[0].field, "entry");
    }

    #[test]
    fn table_overflow_invalid_stride_extended_numbering_and_encoding() {
        let mut bytes = minimal_elf();
        bytes[28..32].copy_from_slice(&0xfffffff0u32.to_le_bytes());
        bytes[42..44].copy_from_slice(&32u16.to_le_bytes());
        bytes[44..46].copy_from_slice(&2u16.to_le_bytes());
        assert_eq!(error_of(&bytes), err!(TruncatedElf));
        bytes[42] = 0;
        assert_eq!(error_of(&bytes), err!(InvalidTableEntrySize));
        bytes = minimal_elf();
        bytes[50..52].copy_from_slice(&0xffffu16.to_le_bytes());
        assert_eq!(error_of(&bytes), err!(ExtendedNumberingUnsupported));
        bytes = minimal_elf();
        bytes[5] = 2;
        assert_eq!(error_of(&bytes), err!(UnsupportedElfEncoding));
        assert_eq!(error_of(b"~PSP"), err!(EncryptedPsp));
        assert_eq!(error_of(b"\x00PBP"), err!(PbpContainer));
    }
}
