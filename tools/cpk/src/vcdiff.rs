//! VCDIFF (RFC 3284) as xdelta3 writes it, for patches shipped with mods:
//! default code table, no secondary compression. Patches are community files:
//! every length and address is checked.
use crate::error::{err, fail, Result};

pub const MAX_OUTPUT_SIZE: u64 = 1024 * 1024 * 1024;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Kind {
    Noop,
    Add,
    Run,
    Copy,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Op {
    kind: Kind,
    size: u8,
    mode: u8,
}

const NOOP: Op = Op {
    kind: Kind::Noop,
    size: 0,
    mode: 0,
};

const fn op(kind: Kind, size: usize, mode: usize) -> Op {
    Op {
        kind,
        size: size as u8,
        mode: mode as u8,
    }
}

/// RFC 3284 section 5.6.
const CODE_TABLE: [[Op; 2]; 256] = {
    let mut table = [[NOOP; 2]; 256];
    table[0][0] = op(Kind::Run, 0, 0);
    let mut size = 0;
    while size < 18 {
        table[1 + size][0] = op(Kind::Add, size, 0);
        size += 1;
    }
    let mut index = 19;
    let mut mode = 0;
    while mode < 9 {
        table[index][0] = op(Kind::Copy, 0, mode);
        index += 1;
        let mut size = 4;
        while size < 19 {
            table[index][0] = op(Kind::Copy, size, mode);
            index += 1;
            size += 1;
        }
        mode += 1;
    }
    let mut mode = 0;
    while mode < 6 {
        let mut add = 1;
        while add < 5 {
            let mut copy = 4;
            while copy < 7 {
                table[index] = [op(Kind::Add, add, 0), op(Kind::Copy, copy, mode)];
                index += 1;
                copy += 1;
            }
            add += 1;
        }
        mode += 1;
    }
    let mut mode = 6;
    while mode < 9 {
        let mut add = 1;
        while add < 5 {
            table[index] = [op(Kind::Add, add, 0), op(Kind::Copy, 4, mode)];
            index += 1;
            add += 1;
        }
        mode += 1;
    }
    let mut mode = 0;
    while mode < 9 {
        table[index] = [op(Kind::Copy, 4, mode), op(Kind::Add, 1, 0)];
        index += 1;
        mode += 1;
    }
    table
};

struct Reader<'a> {
    data: &'a [u8],
    position: usize,
}

impl<'a> Reader<'a> {
    fn new(data: &'a [u8]) -> Self {
        Reader { data, position: 0 }
    }

    fn byte(&mut self) -> Result<u8> {
        let Some(&value) = self.data.get(self.position) else {
            fail!(TruncatedPatch)
        };
        self.position += 1;
        Ok(value)
    }

    fn take(&mut self, size: u64) -> Result<&'a [u8]> {
        if size > (self.data.len() - self.position) as u64 {
            fail!(TruncatedPatch);
        }
        let start = self.position;
        self.position += size as usize;
        Ok(&self.data[start..self.position])
    }

    /// Big-endian base 128, the high bit of each byte means more follow.
    fn varint(&mut self) -> Result<u64> {
        let mut value: u64 = 0;
        loop {
            let next = self.byte()?;
            if value >> 57 != 0 {
                fail!(BadPatch);
            }
            value = (value << 7) | (next & 0x7F) as u64;
            if next & 0x80 == 0 {
                return Ok(value);
            }
        }
    }
}

struct AddressCache {
    near: [u64; 4],
    next_near: usize,
    same: [u64; 3 * 256],
}

impl AddressCache {
    fn new() -> Self {
        AddressCache {
            near: [0; 4],
            next_near: 0,
            same: [0; 3 * 256],
        }
    }

    fn decode(&mut self, addresses: &mut Reader, here: u64, mode: u8) -> Result<u64> {
        let address = match mode {
            0 => addresses.varint()?,
            1 => here
                .checked_sub(addresses.varint()?)
                .ok_or(err!(BadPatch))?,
            2..=5 => self.near[mode as usize - 2]
                .checked_add(addresses.varint()?)
                .ok_or(err!(BadPatch))?,
            6..=8 => self.same[(mode as usize - 6) * 256 + addresses.byte()? as usize],
            _ => fail!(BadPatch),
        };
        self.near[self.next_near] = address;
        self.next_near = (self.next_near + 1) % self.near.len();
        self.same[(address % self.same.len() as u64) as usize] = address;
        Ok(address)
    }
}

fn adler32(data: &[u8]) -> u32 {
    let (mut a, mut b) = (1u32, 0u32);
    for &value in data {
        a = (a + value as u32) % 65521;
        b = (b + a) % 65521;
    }
    (b << 16) | a
}

struct Window<'a> {
    segment: &'a [u8],
    target: Vec<u8>,
    written: usize,
    data: Reader<'a>,
    instructions: Reader<'a>,
    addresses: Reader<'a>,
    cache: AddressCache,
}

impl Window<'_> {
    fn apply(&mut self, op: Op) -> Result<()> {
        if op.kind == Kind::Noop {
            return Ok(());
        }
        let size = if op.size != 0 {
            op.size as u64
        } else {
            self.instructions.varint()?
        };
        if size > (self.target.len() - self.written) as u64 {
            fail!(BadPatch);
        }
        let count = size as usize;
        let range = self.written..self.written + count;
        match op.kind {
            Kind::Noop => unreachable!(),
            Kind::Add => self.target[range].copy_from_slice(self.data.take(size)?),
            Kind::Run => {
                let value = self.data.byte()?;
                self.target[range].fill(value);
            }
            Kind::Copy => {
                let segment_len = self.segment.len();
                let here = (segment_len + self.written) as u64;
                let address = self.cache.decode(&mut self.addresses, here, op.mode)?;
                if address >= here {
                    fail!(BadPatch);
                }
                // Byte by byte: a copy may read what it has just written.
                for (from, position) in (address as usize..).zip(range) {
                    if from >= segment_len + position {
                        fail!(BadPatch);
                    }
                    self.target[position] = if from < segment_len {
                        self.segment[from]
                    } else {
                        self.target[from - segment_len]
                    };
                }
            }
        }
        self.written += count;
        Ok(())
    }
}

pub struct Patched {
    pub output: Vec<u8>,
    pub windows: u64,
}

pub fn apply(source: &[u8], patch: &[u8]) -> Result<Patched> {
    let mut input = Reader::new(patch);
    if input.take(4)? != b"\xD6\xC3\xC4\x00" {
        fail!(NotVcdiff);
    }
    let header = input.byte()?;
    if header & 0x03 != 0 {
        fail!(UnsupportedCompression); // secondary compressor, custom code table
    }
    if header & 0x04 != 0 {
        let size = input.varint()?;
        input.take(size)?; // xdelta: file names
    }
    if header & !0x07 != 0 {
        fail!(BadPatch);
    }

    let mut output: Vec<u8> = Vec::new();
    let mut windows: u64 = 0;
    while input.position < patch.len() {
        let indicator = input.byte()?;
        let from_source = indicator & 0x01 != 0;
        let from_target = indicator & 0x02 != 0;
        if (from_source && from_target) || indicator & !0x07 != 0 {
            fail!(BadPatch);
        }
        let mut segment_range = 0..0;
        if from_source || from_target {
            let size = input.varint()?;
            let position = input.varint()?;
            let end = position.checked_add(size).ok_or(err!(BadPatch))?;
            let base_len = if from_source {
                source.len()
            } else {
                output.len()
            };
            if end > base_len as u64 {
                fail!(BadPatch);
            }
            segment_range = position as usize..end as usize;
        }
        input.varint()?; // length of the delta encoding
        let target_size = input.varint()?;
        if target_size > MAX_OUTPUT_SIZE - output.len() as u64 {
            fail!(TooLarge);
        }
        if input.byte()? != 0 {
            fail!(UnsupportedCompression);
        }
        let data_size = input.varint()?;
        let instructions_size = input.varint()?;
        let addresses_size = input.varint()?;
        let checksum = if indicator & 0x04 != 0 {
            Some(u32::from_be_bytes(
                input.take(4)?.try_into().expect("4 bytes"),
            ))
        } else {
            None
        };
        let data = input.take(data_size)?;
        let instructions = input.take(instructions_size)?;
        let addresses = input.take(addresses_size)?;

        let segment = if from_source {
            &source[segment_range]
        } else {
            &output[segment_range]
        };
        let mut window = Window {
            segment,
            target: vec![0; target_size as usize],
            written: 0,
            data: Reader::new(data),
            instructions: Reader::new(instructions),
            addresses: Reader::new(addresses),
            cache: AddressCache::new(),
        };
        while window.instructions.position < instructions.len() {
            let [first, second] = CODE_TABLE[window.instructions.byte()? as usize];
            window.apply(first)?;
            window.apply(second)?;
        }
        if window.written != window.target.len() {
            fail!(BadPatch);
        }
        if checksum.is_some_and(|expected| adler32(&window.target) != expected) {
            fail!(ChecksumMismatch);
        }
        let target = window.target;
        output.extend_from_slice(&target);
        windows += 1;
    }
    Ok(Patched { output, windows })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn default_code_table_landmarks_from_rfc_3284() {
        assert_eq!(CODE_TABLE[0][0].kind, Kind::Run);
        assert_eq!(CODE_TABLE[18][0].size, 17);
        assert_eq!(CODE_TABLE[19][0], op(Kind::Copy, 0, 0));
        assert_eq!(CODE_TABLE[162][0], op(Kind::Copy, 18, 8));
        assert_eq!(CODE_TABLE[163][0], op(Kind::Add, 1, 0));
        assert_eq!(CODE_TABLE[163][1], op(Kind::Copy, 4, 0));
        assert_eq!(CODE_TABLE[234][1], op(Kind::Copy, 6, 5));
        assert_eq!(CODE_TABLE[235][1], op(Kind::Copy, 4, 6));
        assert_eq!(CODE_TABLE[255][0], op(Kind::Copy, 4, 8));
        assert_eq!(CODE_TABLE[255][1], op(Kind::Add, 1, 0));
    }

    #[test]
    fn adler32_of_wikipedia() {
        assert_eq!(adler32(b"Wikipedia"), 0x11E60398);
    }
}
