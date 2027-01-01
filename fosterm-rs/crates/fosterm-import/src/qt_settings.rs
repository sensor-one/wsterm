//! Qt 5 QDataStream (big endian) and the Qt 4.0 stream used by QSettings INI.
use base64::{engine::general_purpose::STANDARD, Engine};
use std::{collections::HashMap, path::Path};

type Values = HashMap<String, String>;
struct Reader<'a>(&'a [u8]);
impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Option<&'a [u8]> {
        let bytes = self.0.get(..n)?;
        self.0 = &self.0[n..];
        Some(bytes)
    }

    fn number(&mut self) -> Option<u32> {
        Some(u32::from_be_bytes(self.take(4)?.try_into().ok()?))
    }

    fn bytes(&mut self) -> Option<&'a [u8]> {
        let size = self.number()?;
        self.take(if size == u32::MAX { 0 } else { size as usize })
    }

    fn text(&mut self) -> Option<String> {
        let bytes = self.bytes()?;
        if bytes.len() % 2 != 0 {
            return None;
        }
        let units: Vec<_> = bytes
            .chunks_exact(2)
            .map(|p| u16::from_be_bytes([p[0], p[1]]))
            .collect();
        String::from_utf16(&units).ok()
    }

    fn map(&mut self, null_flag: bool) -> Option<Values> {
        let mut values = Values::new();
        for _ in 0..self.number()? {
            let key = self.text()?;
            let ty = self.number()?;
            if null_flag {
                self.take(1)?;
            }
            match ty {
                1 => {
                    self.take(1)?;
                }
                2 | 3 => {
                    self.take(4)?;
                }
                4..=6 => {
                    self.take(8)?;
                }
                10 => {
                    values.insert(key, self.text()?);
                }
                12 => {
                    self.bytes()?;
                }
                _ => return None, // Unsupported variant: never guess the next field offset.
            }
        }
        Some(values)
    }
}

pub fn terminal(encoded: &str) -> Option<Values> {
    let data = STANDARD.decode(encoded.strip_prefix("1:")?).ok()?;
    let mut stream = Reader(&data);
    for _ in 0..stream.number()? {
        let name = stream.text()?;
        let fields = stream.map(true)?;
        if name == "Winterminal" {
            return Some(fields);
        }
    }
    Some(Values::new())
}

fn ini_variant(raw: &str) -> Option<Vec<u8>> {
    let mut input = raw
        .trim_matches('"')
        .strip_prefix("@Variant(")?
        .strip_suffix(')')?
        .bytes()
        .peekable();
    let mut bytes = Vec::new();
    while let Some(b) = input.next() {
        if b != b'\\' {
            bytes.push(b);
            continue;
        }
        bytes.push(match input.next()? {
            b'0' => 0,
            b'a' => 7,
            b'b' => 8,
            b'f' => 12,
            b'n' => 10,
            b'r' => 13,
            b't' => 9,
            b'v' => 11,
            b'x' => {
                let mut n = (input.next()? as char).to_digit(16)? as u8;
                if let Some(d) = input.peek().and_then(|c| (*c as char).to_digit(16)) {
                    input.next();
                    n = n * 16 + d as u8;
                }
                n
            }
            c => c,
        });
    }
    Some(bytes)
}

fn parse_groups(text: &str) -> Option<Values> {
    let mut section = false;
    for line in text.lines().map(str::trim) {
        if line.starts_with('[') {
            section = line == "[quickCommandBar]";
        }
        if section {
            if let Some(raw) = line.strip_prefix("sessionGroups=") {
                let data = ini_variant(raw.trim())?;
                let mut stream = Reader(&data);
                if stream.number()? != 8 {
                    return None;
                }
                return stream.map(false);
            }
        }
    }
    Some(Values::new())
}

pub fn groups(db: &Path) -> Result<Values, String> {
    for name in ["FOSTerm.cfg", "fosterm.cfg", "woterm.cfg"] {
        let path = db.with_file_name(name);
        match std::fs::read(&path) {
            Ok(data) => {
                return parse_groups(&String::from_utf8_lossy(&data))
                    .ok_or_else(|| format!("{} 快捷命令分组格式无法解析", name))
            }
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => continue,
            Err(e) => return Err(format!("{name}: {e}")),
        }
    }
    Ok(Values::new())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn qt_515_host_info_and_ini() {
        let data = "1:AAAAAQAAABYAVwBpAG4AdABlAHIAbQBpAG4AYQBsAAAABAAAABIAdABlAHgAdABjAG8AZABlAGMAAAAKAAAAAAoAVQBUAEYALQA4AAAAEAB0AGUAcgBtAFQAeQBwAGUAAAAKAAAAAAoAdgB0ADEAMAAwAAAAEABmAG8AbgB0AFMAaQB6AGUAAAACAAAAAAwAAAASAGQAcgBhAGcAUABhAHMAdABlAAAAAQAB";
        assert_eq!(terminal(data).unwrap()["termType"], "vt100");
        assert!(terminal(&data[..30]).is_none());
        let groups = parse_groups(r"[quickCommandBar]
sessionGroups=@Variant(\0\0\0\b\0\0\0\x2\0\0\0\x18\0s\0\x65\0s\0s\0i\0o\0n\0:\0t\0\x65\0s\0t\0\0\0\n\0\0\0\n\0L\0i\0n\0u\0x\0\0\0\x16\0s\0\x65\0s\0s\0i\0o\0n\0:\0\x61\0\x62\0\x63\0\0\0\n\0\0\0\x2~\xc4)").unwrap();
        assert_eq!(groups["session:test"], "Linux");
        assert_eq!(groups["session:abc"], "组");
    }
}
