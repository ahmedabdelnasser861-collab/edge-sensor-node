//! Publish JSON lines to any number of TCP clients.
//!
//! Protocol: newline-delimited JSON ("JSON lines"), one object per line,
//! server-to-client only. A client receives a `hello` line on connect and
//! then every output from the moment it connected. Try it with
//! `nc <gateway> 5000`.
//!
//! A background thread accepts connections. Sending happens on the caller's
//! thread with a short write timeout per client, so one stuck client cannot
//! block the gateway for long; a client whose write fails is dropped.

use std::io::{self, Write};
use std::net::{SocketAddr, TcpListener, TcpStream, ToSocketAddrs};
use std::sync::{Arc, Mutex, MutexGuard};
use std::thread;
use std::time::Duration;

const WRITE_TIMEOUT: Duration = Duration::from_millis(500);

#[derive(Debug, Clone)]
pub struct Broadcaster {
    clients: Arc<Mutex<Vec<TcpStream>>>,
    local_addr: SocketAddr,
}

impl Broadcaster {
    /// Listen on `addr` (port 0 = any free port) and accept clients in a
    /// background thread. `hello` is sent to each client as its first line.
    pub fn bind<A: ToSocketAddrs>(addr: A, hello: String) -> io::Result<Self> {
        let listener = TcpListener::bind(addr)?;
        let local_addr = listener.local_addr()?;
        let clients: Arc<Mutex<Vec<TcpStream>>> = Arc::default();

        let accepted = Arc::clone(&clients);
        thread::Builder::new()
            .name("tcp-accept".into())
            .spawn(move || {
                for stream in listener.incoming().flatten() {
                    if let Ok(client) = prepare(stream, &hello) {
                        lock(&accepted).push(client);
                    }
                }
            })?;

        Ok(Self {
            clients,
            local_addr,
        })
    }

    pub fn local_addr(&self) -> SocketAddr {
        self.local_addr
    }

    pub fn client_count(&self) -> usize {
        lock(&self.clients).len()
    }

    /// Send one line (a newline is appended) to every client.
    pub fn send(&self, line: &str) {
        let mut msg = String::with_capacity(line.len() + 1);
        msg.push_str(line);
        msg.push('\n');
        lock(&self.clients).retain_mut(|c| c.write_all(msg.as_bytes()).is_ok());
    }
}

fn prepare(mut stream: TcpStream, hello: &str) -> io::Result<TcpStream> {
    stream.set_nodelay(true)?;
    stream.set_write_timeout(Some(WRITE_TIMEOUT))?;
    stream.write_all(hello.as_bytes())?;
    stream.write_all(b"\n")?;
    Ok(stream)
}

/// A panic in another thread while holding the lock must not take the
/// gateway down: the client list is still usable, so ignore poisoning.
fn lock(m: &Mutex<Vec<TcpStream>>) -> MutexGuard<'_, Vec<TcpStream>> {
    m.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}
