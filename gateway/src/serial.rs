//! Serial input: raw mode on ttys, read with a timeout.

use std::fs::{File, OpenOptions};
use std::io::{self, Read};
use std::os::fd::AsFd;
use std::os::unix::fs::OpenOptionsExt;
use std::path::Path;

use nix::poll::{PollFd, PollFlags, poll};
use nix::sys::termios::{SetArg, SpecialCharacterIndices, cfmakeraw, tcgetattr, tcsetattr};
use nix::unistd::isatty;

#[derive(Debug)]
pub struct SerialPort {
    file: File,
    is_tty: bool,
}

impl SerialPort {
    /// Open `path` read-only, without making it our controlling terminal.
    pub fn open(path: &Path) -> io::Result<Self> {
        let file = OpenOptions::new()
            .read(true)
            .custom_flags(nix::libc::O_NOCTTY)
            .open(path)?;
        let is_tty = isatty(&file).unwrap_or(false);
        if is_tty {
            let mut t = tcgetattr(&file)?;
            cfmakeraw(&mut t);
            // read() returns as soon as 1 byte is there; poll() does the timeout.
            // the timeout is handled by poll().
            t.control_chars[SpecialCharacterIndices::VMIN as usize] = 1;
            t.control_chars[SpecialCharacterIndices::VTIME as usize] = 0;
            tcsetattr(&file, SetArg::TCSANOW, &t)?;
        }
        Ok(Self { file, is_tty })
    }

    pub fn is_tty(&self) -> bool {
        self.is_tty
    }

    /// Wait up to `timeout_ms` for data. Ok(0) = timeout, Err = link gone.
    pub fn read_timeout(&mut self, buf: &mut [u8], timeout_ms: u16) -> io::Result<usize> {
        let ready = {
            let mut fds = [PollFd::new(self.file.as_fd(), PollFlags::POLLIN)];
            if poll(&mut fds, timeout_ms)? == 0 {
                return Ok(0);
            }
            fds[0].revents().unwrap_or(PollFlags::empty())
        };

        if ready.contains(PollFlags::POLLIN) {
            return match self.file.read(buf)? {
                0 => Err(io::Error::new(io::ErrorKind::UnexpectedEof, "link closed")),
                n => Ok(n),
            };
        }
        if ready.intersects(PollFlags::POLLHUP | PollFlags::POLLERR | PollFlags::POLLNVAL) {
            return Err(io::Error::new(io::ErrorKind::BrokenPipe, "link hung up"));
        }
        Ok(0)
    }
}
