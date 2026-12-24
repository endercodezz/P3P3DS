//! Atlus PAK containers of P3P (.bin, .pac, .fpc, ...), in the two layouts the
//! game uses. Long names: per file a 252-byte name, a 32-bit size and the data
//! padded to 64 bytes, then zeros. Counted: a 32-bit file count, then per file a
//! 32-byte name, a 32-bit size and the data, unpadded. All little-endian.
use crate::error::{err, Result};

#[derive(Clone, Copy)]
struct Layout {
    name_size: usize,
    alignment: usize,
    counted: bool,
}

const LONG_NAMES: Layout = Layout {
    name_size: 252,
    alignment: 64,
    counted: false,
};
const COUNTED: Layout = Layout {
    name_size: 32,
    alignment: 1,
    counted: true,
};

struct Entry<'a> {
    raw_name: &'a [u8],
    name: &'a [u8],
    data: &'a [u8],
    /// What followed the data up to the next file: kept for an exact rebuild.
    padding: &'a [u8],
}

struct Pak<'a> {
    layout: Layout,
    entries: Vec<Entry<'a>>,
    tail: &'a [u8],
}

fn is_name(name: &[u8]) -> bool {
    !name.is_empty() && name.iter().all(|&byte| (0x20..=0x7E).contains(&byte))
}

fn align_forward(value: usize, alignment: usize) -> usize {
    value.div_ceil(alignment) * alignment
}

fn le_u32(bytes: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(bytes[at..at + 4].try_into().expect("4 bytes"))
}

fn parse_layout(bytes: &[u8], layout: Layout) -> Option<Pak<'_>> {
    let mut entries = Vec::new();
    let mut position = 0usize;
    let mut remaining = usize::MAX;
    if layout.counted {
        if bytes.len() < 4 {
            return None;
        }
        remaining = le_u32(bytes, 0) as usize;
        if remaining == 0 || remaining > bytes.len() / (layout.name_size + 4) {
            return None;
        }
        position = 4;
    }
    let header = layout.name_size + 4;
    while remaining != 0 && bytes.len() - position >= header {
        let raw_name = &bytes[position..position + layout.name_size];
        let name = &raw_name[..raw_name
            .iter()
            .position(|&byte| byte == 0)
            .unwrap_or(raw_name.len())];
        if name.is_empty() && !layout.counted {
            break;
        }
        let size = le_u32(bytes, position + layout.name_size) as usize;
        let data_start = position + header;
        if !is_name(name) || size > bytes.len() - data_start {
            return None;
        }
        let data_end = data_start + size;
        let next = align_forward(data_end, layout.alignment).min(bytes.len());
        entries.push(Entry {
            raw_name,
            name,
            data: &bytes[data_start..data_end],
            padding: &bytes[data_end..next],
        });
        position = next;
        remaining -= 1;
    }
    if entries.is_empty() || (layout.counted && remaining != 0) {
        return None;
    }
    Some(Pak {
        layout,
        entries,
        tail: &bytes[position..],
    })
}

fn parse(bytes: &[u8]) -> Option<Pak<'_>> {
    parse_layout(bytes, LONG_NAMES).or_else(|| parse_layout(bytes, COUNTED))
}

fn build(pak: &Pak, index: usize, data: &[u8]) -> Result<Vec<u8>> {
    let mut out = Vec::new();
    if pak.layout.counted {
        out.extend_from_slice(&(pak.entries.len() as u32).to_le_bytes());
    }
    for (position, entry) in pak.entries.iter().enumerate() {
        let content = if position == index { data } else { entry.data };
        out.extend_from_slice(entry.raw_name);
        let size = u32::try_from(content.len()).map_err(|_| err!(TooLarge))?;
        out.extend_from_slice(&size.to_le_bytes());
        out.extend_from_slice(content);
        // The game's padding is not always zeros: it stays unless the size changes.
        if content.len() == entry.data.len() {
            out.extend_from_slice(entry.padding);
        } else {
            out.resize(align_forward(out.len(), pak.layout.alignment), 0);
        }
    }
    out.extend_from_slice(pak.tail);
    Ok(out)
}

fn stem(name: &[u8]) -> &[u8] {
    let slash = name
        .iter()
        .rposition(|&byte| byte == b'/')
        .map_or(0, |at| at + 1);
    match name[slash..].iter().rposition(|&byte| byte == b'.') {
        Some(dot) => &name[..slash + dot],
        None => name,
    }
}

/// Names inside a container can start with `../`: a mod folder leaves that out.
fn without_parents(mut name: &[u8]) -> &[u8] {
    while let Some(rest) = name.strip_prefix(b"../") {
        name = rest;
    }
    name
}

/// The texture `name` (without `.tmx`) of a sprite file: where its bytes are.
/// SPR0: a tag at 8, the texture count at 20, the offset of a table of (type,
/// offset) pairs at 24. A TMX0 texture has its size at 4, its tag at 8 and its
/// name, 28 bytes, at 0x24.
fn sprite_texture(sprite: &[u8], name: &[u8]) -> Option<std::ops::Range<usize>> {
    const TMX_HEADER: usize = 0x40;
    if sprite.len() < 32 || &sprite[8..12] != b"SPR0" {
        return None;
    }
    let count = usize::from(u16::from_le_bytes([sprite[20], sprite[21]]));
    let table = le_u32(sprite, 24) as usize;
    let table = sprite.get(table..table.checked_add(count * 8)?)?;
    for pair in table.as_chunks::<8>().0 {
        let start = le_u32(pair, 4) as usize;
        let header = sprite.get(start..start.checked_add(TMX_HEADER)?)?;
        let end = start.checked_add(le_u32(header, 4) as usize)?;
        if &header[8..12] != b"TMX0" || end < start + TMX_HEADER || end > sprite.len() {
            return None;
        }
        let own = &header[0x24..TMX_HEADER];
        let own = &own[..own.iter().position(|&b| b == 0).unwrap_or(own.len())];
        if !own.is_empty() && own.eq_ignore_ascii_case(name) {
            return Some(start..end);
        }
    }
    None
}

/// A sprite file with one texture replaced in place. Only a texture of the same
/// size fits: the sprites' coordinates and the file's offsets stay as they are.
fn replace_in_sprite(sprite: &[u8], path: &[u8], data: &[u8]) -> Option<Vec<u8>> {
    let dot = path.len().checked_sub(4)?;
    if !path[dot..].eq_ignore_ascii_case(b".tmx") || data.get(8..12) != Some(b"TMX0") {
        return None;
    }
    let place = sprite_texture(sprite, &path[..dot])?;
    if place.len() != data.len() {
        return None;
    }
    let mut out = sprite.to_vec();
    out[place].copy_from_slice(data);
    Some(out)
}

/// `container` with the file at `path` replaced, or None when no file answers to
/// it. A path enters a nested container through a folder named after it, as in
/// mod managers: `panel/a.tmx` for `a.tmx` in `panel.bin`. A sprite file (.spr) is
/// such a container of its textures.
pub fn replace(container: &[u8], path: &[u8], data: &[u8]) -> Result<Option<Vec<u8>>> {
    if let Some(sprite) = replace_in_sprite(container, path, data) {
        return Ok(Some(sprite));
    }
    let Some(pak) = parse(container) else {
        return Ok(None);
    };
    if let Some(index) = pak
        .entries
        .iter()
        .position(|entry| without_parents(entry.name).eq_ignore_ascii_case(path))
    {
        return build(&pak, index, data).map(Some);
    }
    for (index, entry) in pak.entries.iter().enumerate() {
        let prefix = stem(without_parents(entry.name));
        if path.len() <= prefix.len() || path[prefix.len()] != b'/' {
            continue;
        }
        if !path[..prefix.len()].eq_ignore_ascii_case(prefix) {
            continue;
        }
        let Some(inner) = replace(entry.data, &path[prefix.len() + 1..], data)? else {
            continue;
        };
        return build(&pak, index, &inner).map(Some);
    }
    Ok(None)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn long_file(out: &mut Vec<u8>, name: &[u8], data: &[u8]) {
        let mut header = [0u8; 256];
        header[..name.len()].copy_from_slice(name);
        header[252..].copy_from_slice(&(data.len() as u32).to_le_bytes());
        out.extend_from_slice(&header);
        out.extend_from_slice(data);
        out.resize(align_forward(out.len(), 64), 0);
    }

    fn counted_file(out: &mut Vec<u8>, name: &[u8], data: &[u8]) {
        let mut header = [0u8; 36];
        header[..name.len()].copy_from_slice(name);
        header[32..].copy_from_slice(&(data.len() as u32).to_le_bytes());
        out.extend_from_slice(&header);
        out.extend_from_slice(data);
    }

    #[test]
    fn replacing_a_file_with_itself_rebuilds_the_same_bytes() {
        let mut pak = Vec::new();
        long_file(&mut pak, b"a.bf", b"first");
        long_file(&mut pak, b"dir/b.bmd", b"second file");
        pak.extend_from_slice(&[0; 256]);
        let same = replace(&pak, b"DIR/B.BMD", b"second file")
            .unwrap()
            .unwrap();
        assert_eq!(pak, same);
    }

    #[test]
    fn a_new_size_moves_what_follows_and_nested_containers_are_rebuilt() {
        let mut inner = vec![2, 0, 0, 0];
        counted_file(&mut inner, b"x.bin", b"xx");
        counted_file(&mut inner, b"y.bin", b"yy");
        let mut outer = Vec::new();
        long_file(&mut outer, b"panel.bin", &inner);
        long_file(&mut outer, b"last.bin", b"last");

        let out = replace(&outer, b"panel/x.bin", b"longer data")
            .unwrap()
            .unwrap();
        let parsed = parse(&out).unwrap();
        assert_eq!(parsed.entries[1].data, b"last");
        let nested = parse(parsed.entries[0].data).unwrap();
        assert_eq!(nested.entries[0].data, b"longer data");
        assert_eq!(nested.entries[1].data, b"yy");
    }

    fn texture(name: &[u8], size: usize, fill: u8) -> Vec<u8> {
        let mut out = vec![fill; size];
        out[..0x40].fill(0);
        out[4..8].copy_from_slice(&(size as u32).to_le_bytes());
        out[8..12].copy_from_slice(b"TMX0");
        out[0x24..0x24 + name.len()].copy_from_slice(name);
        out
    }

    fn sprite(textures: &[Vec<u8>]) -> Vec<u8> {
        let mut out = vec![0u8; 32 + textures.len() * 8];
        out[8..12].copy_from_slice(b"SPR0");
        out[20..22].copy_from_slice(&(textures.len() as u16).to_le_bytes());
        out[24..28].copy_from_slice(&32u32.to_le_bytes());
        for (index, data) in textures.iter().enumerate() {
            let start = (out.len() as u32).to_le_bytes();
            out[36 + index * 8..40 + index * 8].copy_from_slice(&start);
            out.extend_from_slice(data);
        }
        out
    }

    #[test]
    fn a_texture_of_a_sprite_file_is_replaced_in_place() {
        let textures = [texture(b"menu", 80, 1), texture(b"help", 96, 2)];
        let mut outer = Vec::new();
        long_file(&mut outer, b"../../design/title.spr", &sprite(&textures));
        long_file(&mut outer, b"last.bin", b"last");

        let new = texture(b"help", 96, 3);
        let out = replace(&outer, b"design/title/HELP.tmx", &new)
            .unwrap()
            .unwrap();
        let mut expected = Vec::new();
        let swapped = [textures[0].clone(), new];
        long_file(&mut expected, b"../../design/title.spr", &sprite(&swapped));
        long_file(&mut expected, b"last.bin", b"last");
        assert_eq!(out, expected);
    }

    #[test]
    fn a_sprite_file_refuses_other_sizes_names_and_broken_offsets() {
        let good = sprite(&[texture(b"menu", 80, 1)]);
        let same = texture(b"menu", 80, 2);
        assert!(replace(&good, b"menu.tmx", &same).unwrap().is_some());
        let larger = texture(b"menu", 96, 2);
        assert_eq!(replace(&good, b"menu.tmx", &larger), Ok(None));
        assert_eq!(replace(&good, b"help.tmx", &same), Ok(None));
        assert_eq!(replace(&good, b"menu.bmd", &same), Ok(None));
        assert_eq!(replace(&good, b"menu.tmx", &[0; 80]), Ok(None));
        for at in [24, 36, 44] {
            let mut broken = good.clone();
            broken[at..at + 4].copy_from_slice(&u32::MAX.to_le_bytes());
            assert_eq!(replace(&broken, b"menu.tmx", &same), Ok(None));
        }
        assert_eq!(replace(&good[..100], b"menu.tmx", &same), Ok(None));
    }

    #[test]
    fn paths_without_a_file_and_data_that_is_no_container_give_none() {
        let mut pak = Vec::new();
        long_file(&mut pak, b"a.bf", b"first");
        assert_eq!(replace(&pak, b"b.bf", b"x"), Ok(None));
        assert_eq!(
            replace(b"\x01\x00\x00\x00not a container", b"a", b"x"),
            Ok(None)
        );
        assert_eq!(replace(b"", b"a", b"x"), Ok(None));
    }
}
