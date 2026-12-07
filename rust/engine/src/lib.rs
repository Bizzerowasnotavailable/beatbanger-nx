//! Parity crate for the Beat Banger NX engine.
//!
//! The C engine owns file IO (newlib stdio on the Switch), so this crate takes
//! the already-read bytes and walks the same `.cfg` dialect: `[section]`
//! headers, `key = value`, JSON-ish objects/arrays, quoted strings, comments.
//!
//! It does not build a document tree: it walks the structure and reports the
//! two numbers the C loader produces, chart count and total note count. That is
//! exactly what the `bbforge parity` run compares on the device.

#![no_std]

use core::panic::PanicInfo;

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    loop {}
}

// ---------------------------------------------------------------------------
// parser
// ---------------------------------------------------------------------------

#[derive(Clone, Copy, PartialEq)]
enum Mode {
    Other,
    Data,
    Charts,
    Chart,
    Notes,
    LegacyRows,
}

struct Parser<'a> {
    src: &'a [u8],
    pos: usize,
    depth: u32,
    charts: u32,
    notes: u32,
    legacy_chart: u32,
}

impl<'a> Parser<'a> {
    fn new(src: &'a [u8]) -> Self {
        Parser {
            src,
            pos: 0,
            depth: 0,
            charts: 0,
            notes: 0,
            legacy_chart: 0,
        }
    }

    fn peek(&self) -> Option<u8> {
        self.src.get(self.pos).copied()
    }

    fn bump(&mut self) -> Option<u8> {
        let byte = self.peek();
        if byte.is_some() {
            self.pos += 1;
        }
        byte
    }

    fn skip_space(&mut self) {
        loop {
            match self.peek() {
                Some(b' ') | Some(b'\t') | Some(b'\r') | Some(b'\n') | Some(0x0b) | Some(0x0c) => {
                    self.pos += 1;
                }
                Some(b';') | Some(b'#') => {
                    while let Some(byte) = self.peek() {
                        if byte == b'\n' {
                            break;
                        }
                        self.pos += 1;
                    }
                }
                _ => break,
            }
        }
    }

    fn read_string(&mut self) {
        let Some(quote) = self.bump() else { return };
        while let Some(byte) = self.bump() {
            if byte == b'\\' {
                self.bump();
                continue;
            }
            if byte == quote {
                return;
            }
        }
    }

    fn read_ident(&mut self) -> bool {
        let start = self.pos;
        while let Some(byte) = self.peek() {
            if byte.is_ascii_alphanumeric() || byte == b'_' || byte == b'.' {
                self.pos += 1;
            } else {
                break;
            }
        }
        self.pos > start
    }

    fn read_number(&mut self) {
        while let Some(byte) = self.peek() {
            if byte.is_ascii_digit() || matches!(byte, b'.' | b'e' | b'E' | b'-' | b'+') {
                self.pos += 1;
            } else {
                break;
            }
        }
    }

    /// Consume one value of any shape, reporting nothing.
    fn skip_value(&mut self) -> bool {
        self.skip_space();
        if self.depth > 64 {
            return false;
        }
        self.depth += 1;
        let ok = match self.peek() {
            Some(b'{') => {
                self.pos += 1;
                self.walk_object(Mode::Other)
            }
            Some(b'[') => {
                self.pos += 1;
                self.walk_array(Mode::Other)
            }
            Some(b'"') | Some(b'\'') => {
                self.read_string();
                true
            }
            Some(byte) if byte.is_ascii_digit() || matches!(byte, b'-' | b'+' | b'.') => {
                self.read_number();
                true
            }
            Some(byte) if byte.is_ascii_alphabetic() || byte == b'_' => {
                self.read_ident();
                self.skip_space();
                if self.peek() == Some(b'(') {
                    self.pos += 1;
                    self.walk_call()
                } else {
                    true
                }
            }
            _ => false,
        };
        self.depth -= 1;
        ok
    }

    fn walk_call(&mut self) -> bool {
        loop {
            self.skip_space();
            match self.peek() {
                None => return true,
                Some(b')') => {
                    self.pos += 1;
                    return true;
                }
                Some(b',') => self.pos += 1,
                _ => {
                    if !self.skip_value() {
                        self.pos += 1;
                    }
                }
            }
        }
    }

    fn walk_array(&mut self, mode: Mode) -> bool {
        let mut count: u32 = 0;
        loop {
            self.skip_space();
            match self.peek() {
                None => break,
                Some(b']') => {
                    self.pos += 1;
                    break;
                }
                Some(b',') => {
                    self.pos += 1;
                }
                _ => {
                    let ok = match mode {
                        Mode::Charts => {
                            if self.peek() == Some(b'{') {
                                self.pos += 1;
                                let ok = self.walk_object(Mode::Chart);
                                if ok {
                                    self.charts += 1;
                                }
                                ok
                            } else {
                                self.skip_value()
                            }
                        }
                        Mode::Notes | Mode::LegacyRows => {
                            // One note / one row per element.
                            let ok = self.skip_value();
                            if ok {
                                count += 1;
                            }
                            ok
                        }
                        _ => self.skip_value(),
                    };
                    if !ok {
                        self.pos += 1;
                    }
                }
            }
        }
        match mode {
            Mode::Charts => {}
            Mode::Notes => self.notes += count,
            Mode::LegacyRows => {
                self.legacy_chart = 1;
                self.notes += count;
            }
            _ => {}
        }
        true
    }

    fn walk_object(&mut self, mode: Mode) -> bool {
        loop {
            self.skip_space();
            match self.peek() {
                None => return true,
                Some(b'}') => {
                    self.pos += 1;
                    return true;
                }
                Some(b',') => {
                    self.pos += 1;
                    continue;
                }
                _ => {}
            }

            let key_start;
            let key_end;
            match self.peek() {
                Some(b'"') | Some(b'\'') => {
                    let quote = self.src[self.pos];
                    self.pos += 1;
                    key_start = self.pos;
                    loop {
                        match self.peek() {
                            None => break,
                            Some(byte) if byte == b'\\' => self.pos += 2,
                            Some(byte) if byte == quote => break,
                            _ => self.pos += 1,
                        }
                    }
                    key_end = self.pos.min(self.src.len());
                    if self.peek() == Some(quote) {
                        self.pos += 1;
                    }
                }
                _ => {
                    key_start = self.pos;
                    if !self.read_ident() {
                        self.pos += 1;
                        continue;
                    }
                    key_end = self.pos;
                }
            }
            let key = &self.src[key_start.min(self.src.len())..key_end];

            self.skip_space();
            if matches!(self.peek(), Some(b':') | Some(b'=')) {
                self.pos += 1;
            }
            self.skip_space();

            let ok = match mode {
                Mode::Data => {
                    if key == b"charts" {
                        if self.peek() == Some(b'[') {
                            self.pos += 1;
                            self.walk_array(Mode::Charts)
                        } else {
                            self.skip_value()
                        }
                    } else if key == b"chart" {
                        if self.peek() == Some(b'[') {
                            self.pos += 1;
                            self.walk_array(Mode::LegacyRows)
                        } else {
                            self.skip_value()
                        }
                    } else {
                        self.skip_value()
                    }
                }
                Mode::Chart => {
                    if key == b"notes" {
                        if self.peek() == Some(b'[') {
                            self.pos += 1;
                            self.walk_array(Mode::Notes)
                        } else {
                            self.skip_value()
                        }
                    } else {
                        self.skip_value()
                    }
                }
                _ => self.skip_value(),
            };
            if !ok {
                self.pos += 1;
            }
        }
    }

    fn run(&mut self) -> bool {
        self.skip_space();
        // A leading '{' is a JSON document; a leading '[' is a [section].
        if self.peek() == Some(b'{') {
            self.pos += 1;
            return self.walk_object(Mode::Data);
        }

        let mut seen_data = false;
        loop {
            self.skip_space();
            if self.pos >= self.src.len() {
                break;
            }
            if self.peek() == Some(b'[') {
                self.pos += 1;
                while let Some(byte) = self.peek() {
                    if byte == b']' || byte == b'\n' {
                        break;
                    }
                    self.pos += 1;
                }
                while let Some(byte) = self.peek() {
                    if byte == b']' {
                        self.pos += 1;
                        break;
                    }
                    self.pos += 1;
                }
                continue;
            }

            let key_start = self.pos;
            let is_quoted = matches!(self.peek(), Some(b'"') | Some(b'\''));
            if is_quoted {
                self.read_string();
            } else if !self.read_ident() {
                self.pos += 1;
                continue;
            }
            let key_end = self.pos;
            let key = &self.src[key_start..key_end.min(self.src.len())];

            self.skip_space();
            if !matches!(self.peek(), Some(b'=') | Some(b':')) {
                continue;
            }
            self.pos += 1;
            self.skip_space();

            if !is_quoted && key == b"data" {
                seen_data = true;
                if self.peek() == Some(b'{') {
                    self.pos += 1;
                    if !self.walk_object(Mode::Data) {
                        return false;
                    }
                } else {
                    self.skip_value();
                }
            } else if !self.skip_value() {
                return false;
            }
        }
        seen_data
    }
}

/// Report chart and note counts for one `.cfg` document.
///
/// Returns 0 on success, -1 when the document could not be walked.
#[no_mangle]
pub extern "C" fn rs_cfg_summary(
    text: *const u8,
    len: usize,
    out_charts: *mut i32,
    out_notes: *mut i32,
) -> i32 {
    if text.is_null() || out_charts.is_null() || out_notes.is_null() {
        return -1;
    }
    let bytes = unsafe { core::slice::from_raw_parts(text, len) };
    let mut parser = Parser::new(bytes);
    // Count chart objects while walking the `charts` array.
    let ok = parser.run();
    if !ok {
        return -1;
    }
    let charts = if parser.charts > 0 {
        parser.charts
    } else if parser.legacy_chart > 0 {
        1
    } else {
        0
    };
    unsafe {
        *out_charts = charts as i32;
        *out_notes = parser.notes as i32;
    }
    0
}
