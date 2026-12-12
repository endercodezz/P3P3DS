//! Minimal ISO9660 path lookup (case-insensitive) for a CPK on a UMD image.
use crate::cpk::Source;
use crate::error::{fail, Result};

pub const SECTOR: u64 = 2048;
const MAX_DIRECTORY_SIZE: u64 = 64 * 1024 * 1024;
const DIRECTORY_FLAG: u8 = 2;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Extent {
    pub offset: u64,
    pub size: u64,
}

fn le_u32(bytes: &[u8]) -> u32 {
    u32::from_le_bytes(bytes[..4].try_into().expect("4 bytes"))
}

fn entry_extent(record: &[u8]) -> Extent {
    Extent {
        offset: le_u32(&record[2..6]) as u64 * SECTOR,
        size: le_u32(&record[10..14]) as u64,
    }
}

fn find_entry<'a>(directory: &'a [u8], name: &[u8]) -> Option<&'a [u8]> {
    let sector = SECTOR as usize;
    let mut offset = 0usize;
    while offset < directory.len() {
        let length = directory[offset] as usize;
        if length == 0 {
            // Records never cross a sector: padding up to the next one.
            offset = (offset / sector + 1) * sector;
            continue;
        }
        if length < 34 || offset + length > directory.len() {
            return None;
        }
        let record = &directory[offset..offset + length];
        let name_length = record[32] as usize;
        if 33 + name_length > length {
            return None;
        }
        let full = &record[33..33 + name_length];
        let stem = &full[..full
            .iter()
            .position(|&byte| byte == b';')
            .unwrap_or(full.len())];
        if stem.eq_ignore_ascii_case(name) {
            return Some(record);
        }
        offset += length;
    }
    None
}

/// `path` like `/PSP_GAME/USRDIR/umd0.cpk`.
pub fn find(source: &Source, path: &[u8]) -> Result<Extent> {
    let mut descriptor = [0u8; SECTOR as usize];
    source.read(16 * SECTOR, &mut descriptor)?;
    if descriptor[0] != 1 || &descriptor[1..6] != b"CD001" {
        fail!(NotIso);
    }
    let mut extent = entry_extent(&descriptor[156..190]);
    let mut is_directory = true;
    for part in path
        .split(|&byte| byte == b'/')
        .filter(|part| !part.is_empty())
    {
        if !is_directory {
            fail!(NotFoundOnImage);
        }
        let directory = source.alloc(extent.offset, extent.size, MAX_DIRECTORY_SIZE)?;
        let Some(record) = find_entry(&directory, part) else {
            fail!(NotFoundOnImage)
        };
        extent = entry_extent(record);
        is_directory = record[25] & DIRECTORY_FLAG != 0;
    }
    if is_directory {
        fail!(NotFoundOnImage);
    }
    Ok(extent)
}
