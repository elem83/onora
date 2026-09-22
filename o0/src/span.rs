use std::collections::HashMap;
use std::num::NonZeroU32;
use std::path::{Path, PathBuf};

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub struct Range {
    pub pos: u32,
    pub len: u32,
}

impl Range {
    pub fn end(self) -> u32 {
        self.pos + self.len
    }

    pub fn is_empty(self) -> bool {
        self.len == 0
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord, Debug)]
pub struct StringId(NonZeroU32);

impl StringId {
    pub fn index(self) -> usize {
        self.0.get() as usize - 1
    }

    fn from_index(i: usize) -> Self {
        debug_assert!(i < u32::MAX as usize);
        Self(NonZeroU32::new(i as u32 + 1).expect("id overflow"))
    }

    pub fn empty() -> Self {
        Self::from_index(0)
    }

    pub fn raw(self) -> u32 {
        self.0.get()
    }

    pub fn from_raw(raw: u32) -> Self {
        Self(NonZeroU32::new(raw).expect("null StringId"))
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord, Debug)]
pub struct FileId(NonZeroU32);

impl FileId {
    pub fn index(self) -> usize {
        self.0.get() as usize - 1
    }

    fn from_index(i: usize) -> Self {
        debug_assert!(i < u32::MAX as usize);
        Self(NonZeroU32::new(i as u32 + 1).expect("id overflow"))
    }

    pub fn raw(self) -> u32 {
        self.0.get()
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub struct Span {
    pub file: FileId,
    pub start: u32,
    pub len: u32,
}

impl Span {
    pub fn new(file: FileId, start: u32, len: u32) -> Self {
        debug_assert!((start as u64) + (len as u64) <= u32::MAX as u64);
        Self { file, start, len }
    }

    pub fn end(self) -> u32 {
        self.start + self.len
    }

    pub fn is_empty(self) -> bool {
        self.len == 0
    }

    pub fn range(self) -> Range {
        Range {
            pos: self.start,
            len: self.len,
        }
    }

    pub fn contains_offset(self, off: u32) -> bool {
        off.wrapping_sub(self.start) < self.len
    }

    pub fn contains(self, other: Span) -> bool {
        self.file == other.file
            && other.start.wrapping_sub(self.start) <= self.len
            && other.len <= self.end().wrapping_sub(other.start)
    }

    pub fn merge(self, other: Span) -> Span {
        debug_assert_eq!(self.file, other.file);
        let start = self.start.min(other.start);
        let end = self.end().max(other.end());
        Span::new(self.file, start, end - start)
    }
}

const _: () = assert!(std::mem::size_of::<Span>() == 12);
const _: () = assert!(std::mem::size_of::<StringId>() == 4);
const _: () = assert!(std::mem::size_of::<FileId>() == 4);
const _: () = assert!(std::mem::size_of::<Option<StringId>>() == 4);
const _: () = assert!(std::mem::size_of::<Option<FileId>>() == 4);

struct FileEntry {
    name: PathBuf,
    src: String,
}

pub struct FileManager {
    files: Vec<FileEntry>,
}

impl Default for FileManager {
    fn default() -> Self {
        Self::new()
    }
}

impl FileManager {
    pub fn new() -> Self {
        Self { files: Vec::new() }
    }

    pub fn load(&mut self, path: impl Into<PathBuf>) -> std::io::Result<FileId> {
        let path = path.into();
        let content = std::fs::read_to_string(&path)?;
        Ok(self.add(path, content))
    }

    pub fn add(&mut self, path: PathBuf, content: String) -> FileId {
        let id = FileId::from_index(self.files.len());
        self.files.push(FileEntry {
            name: path,
            src: content,
        });
        id
    }

    pub fn name(&self, id: FileId) -> &Path {
        &self.files[id.index()].name
    }

    pub fn text(&self, id: FileId) -> &str {
        &self.files[id.index()].src
    }

    pub fn slice(&self, span: Span) -> &str {
        let src = &self.files[span.file.index()].src;
        let (_, rest) = src.split_at(span.start as usize);
        let (out, _) = rest.split_at(span.len as usize);
        out
    }
}

pub struct StringInterner {
    map: HashMap<Box<str>, StringId>,
    vec: Vec<Box<str>>,
}

impl Default for StringInterner {
    fn default() -> Self {
        Self::new()
    }
}

impl StringInterner {
    pub fn new() -> Self {
        let mut this = Self {
            map: HashMap::default(),
            vec: Vec::new(),
        };
        let empty: Box<str> = "".into();
        this.vec.push(empty.clone());
        this.map.insert(empty, StringId::from_index(0));
        this
    }

    pub fn with_capacity(n: usize) -> Self {
        let mut this = Self {
            map: HashMap::with_capacity(n + 1),
            vec: Vec::with_capacity(n + 1),
        };
        let empty: Box<str> = "".into();
        this.vec.push(empty.clone());
        this.map.insert(empty, StringId::from_index(0));
        this
    }

    pub fn len(&self) -> usize {
        self.vec.len()
    }

    pub fn is_empty(&self) -> bool {
        self.vec.len() <= 1
    }

    pub fn intern(&mut self, s: &str) -> StringId {
        if let Some(&id) = self.map.get(s) {
            return id;
        }
        let boxed: Box<str> = s.into();
        let id = StringId::from_index(self.vec.len());
        self.vec.push(boxed.clone());
        self.map.insert(boxed, id);
        id
    }

    pub fn resolve(&self, id: StringId) -> &str {
        &self.vec[id.index()]
    }

    pub fn get(&self, id: StringId) -> Option<&str> {
        self.vec.get(id.index()).map(|s| &**s)
    }
}
