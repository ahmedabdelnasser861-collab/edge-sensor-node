//! Reading from the node link: a serial port / pseudo-terminal, or a
//! virtio-serial port inside the QEMU guest.
//!
//! - Terminals are switched to raw mode (`cfmakeraw`): no line editing, no
//!   echo, no CR/LF translation, so binary frames arrive unchanged. A
//!   virtio-serial port is not a terminal; it is used as is.
//! - Reads wait with `poll()` and a timeout instead of blocking forever, so
//!   the caller can run its periodic work (stale detection) during silence.
//! - When the other side goes away (e.g. the Zephyr node exits and its pty
//!   master closes), Linux reports `EIO`/hang-up. That is returned as an
//!   error so the caller can reopen the device.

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
            // Blocking read returns as soon as at least 1 byte is available;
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

    /// Wait up to `timeout_ms` for data. `Ok(0)` means timeout (no data);
    /// `Err` means the link is gone and the port should be reopened.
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
