//! One error type for the whole tool. Its name is what the user sees
//! (`p3p-bindiff: TruncatedElf`), so the names match the Zig version's errors.
use std::fmt;
use std::io;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Error(pub &'static str);

pub type Result<T> = std::result::Result<T, Error>;

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.0)
    }
}

impl From<io::Error> for Error {
    fn from(error: io::Error) -> Self {
        use io::ErrorKind::*;
        Error(match error.kind() {
            NotFound => "FileNotFound",
            PermissionDenied => "AccessDenied",
            AlreadyExists => "PathAlreadyExists",
            UnexpectedEof => "EndOfFile",
            IsADirectory => "IsDir",
            NotADirectory => "NotDir",
            InvalidFilename | InvalidInput => "BadPathName",
            StorageFull => "NoSpaceLeft",
            OutOfMemory => "OutOfMemory",
            BrokenPipe => "BrokenPipe",
            ReadOnlyFilesystem => "ReadOnlyFileSystem",
            DirectoryNotEmpty => "DirNotEmpty",
            FileTooLarge => "FileTooBig",
            _ => "Unexpected",
        })
    }
}

/// `return Err(...)` with a name.
macro_rules! fail {
    ($name:ident) => {
        return Err($crate::error::Error(stringify!($name)))
    };
}
pub(crate) use fail;

/// `Error` from a name, for the tests' expected errors.
#[cfg(test)]
macro_rules! err {
    ($name:ident) => {
        $crate::error::Error(stringify!($name))
    };
}
#[cfg(test)]
pub(crate) use err;
