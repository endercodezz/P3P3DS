use std::{fs, path::PathBuf, process::Command};

fn pack(name: &str, hashes: &str) -> PathBuf {
    let dir = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../build/texpack").join(name);
    fs::create_dir_all(&dir).unwrap();
    fs::write(dir.join("textures.ini"), format!("[options]\nhash=xxh64\n[hashes]\n{hashes}\n")).unwrap();
    dir
}

fn inspect(dir: &std::path::Path, code: i32) -> String {
    let output = Command::new(env!("CARGO_BIN_EXE_p3p-texpack")).arg("inspect").arg(dir).output().unwrap();
    assert_eq!(output.status.code(), Some(code), "{output:?}");
    String::from_utf8(output.stdout).unwrap()
}

#[test]
fn lists_each_mip_and_empty_alias() {
    let dir = pack("aliases", "000000000000000000000001 = a.png|b.png\n000000000000000000000002 =");
    fs::copy("tests/fixtures/pattern_5x3.png", dir.join("a.png")).unwrap();
    fs::copy("tests/fixtures/gray_8x8.png", dir.join("b.png")).unwrap();
    let report = inspect(&dir, 0);
    assert!(report.contains("_0 a.png 5x3 Rgba/Eight"));
    assert!(report.contains("_1 b.png 8x8 Grayscale/Eight"));
    assert!(report.contains("entries=2 files=2 no_replace=1 missing=0"));
}

#[test]
fn lists_mapping_after_commented_header() {
    let dir = pack("header-comment", "");
    fs::copy("tests/fixtures/gray_8x8.png", dir.join("ui.png")).unwrap();
    for comment in ["# UI", "; UI"] {
        let ini = format!("[options]\nhash=xxh64\n[hashes] {comment}\n000000000000000000000001 = ui.png\n");
        fs::write(dir.join("textures.ini"), ini).unwrap();
        assert!(inspect(&dir, 0).contains("_0 ui.png 8x8 Grayscale/Eight"));
    }
}

/// PPSSPP creates textures.ini with a comment after each option, and reads
/// comments, `\#` and quotes in values the same way in every section.
#[test]
fn reads_values_like_ppsspp() {
    let dir = pack("ini-values", "");
    for name in ["ui.png", "a#b.png"] {
        fs::copy("tests/fixtures/gray_8x8.png", dir.join(name)).unwrap();
    }
    let ini = "[options]\nversion = 1\nhash = xxh64             # options available: \"quick\", \"xxh64\"\n\
               ignoreAddress = true    # fewer duplicates\n[hashes]\n\
               000000000000000000000001 = ui.png # menu\n\
               000000000000000000000002 = \"ui.png\"\n\
               000000000000000000000003 = a\\#b.png\n\
               000000000000000000000004 = \"a#b.png\"\n\
               000000000000000000000005 = # keep the original\n\
               000000000000000000000006 = \"../ui.png\" # still unsafe\n";
    fs::write(dir.join("textures.ini"), ini).unwrap();
    let report = inspect(&dir, 0);
    assert!(report.contains("hash=Xxh64 ignoreAddress=true"), "{report}");
    for line in ["1_0 ui.png 8x8", "2_0 ui.png 8x8", "3_0 a#b.png 8x8", "4_0 a#b.png 8x8",
                 "entries=5 files=4 no_replace=1 missing=0", "warnings=1"] {
        assert!(report.contains(line), "{line}: {report}");
    }
}

#[test]
fn reports_missing_and_truncated_files_before_failing() {
    let dir = pack("broken", "000000000000000000000001 = missing.png\n000000000000000000000002 = bad.png");
    let bytes = include_bytes!("fixtures/gray_8x8.png");
    fs::write(dir.join("bad.png"), &bytes[..bytes.len() - 12]).unwrap();
    let report = inspect(&dir, 1);
    assert!(report.contains("missing=1"));
    assert!(report.contains("unreadable=1"));
}

#[test]
fn rejects_broken_sections_and_unsafe_second_alias() {
    for line in ["[broken", "[]", "[hashes] junk # UI", "[hashes]]", "no assignment",
                 "000000000000000000000001 = a.png||b.png",
                 "000000000000000000000001_4294967295 = a.png|b.png"] {
        inspect(&pack("bad-ini", line), 1);
    }
    let report = inspect(&pack("unsafe", "000000000000000000000001 = a.png|/outside.png"), 0);
    assert!(report.contains("entries=0"));
    assert!(report.contains("warnings=1"));
}

#[test]
fn rejects_invalid_ini_encoding_and_nul() {
    inspect(&pack("nul-comment", "# UI\0"), 1);
    let dir = pack("bad-text", "");
    for byte in [0, 0xff] {
        let mut ini = b"[options]\nhash=xxh64\n[hashes]\n000000000000000000000001 = ".to_vec();
        ini.push(byte);
        fs::write(dir.join("textures.ini"), ini).unwrap();
        inspect(&dir, 1);
    }
}

#[cfg(unix)]
#[test]
fn rejects_symlinks_outside_pack() {
    let dir = pack("links", "000000000000000000000001 = linked.png");
    let link = dir.join("linked.png");
    let _ = fs::remove_file(&link);
    std::os::unix::fs::symlink(fs::canonicalize("tests/fixtures/gray_8x8.png").unwrap(), &link).unwrap();
    inspect(&dir, 1);
}
