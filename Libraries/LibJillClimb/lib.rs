// SPDX-License-Identifier: BSD-2-Clause

//! One-shot, isolated ECMAScript programs for dedicated workers. No browser
//! pointers, GC handles or ambient services cross into the guest.
#![forbid(unsafe_code)]

use std::io;
use std::pin::pin;
use std::sync::Mutex;
use std::task::{Context, Poll, Waker};

use jillclimb::{
    CompileError, CompileOptions, ExecutionError, ExtensionHost, ExtensionId, Fault, Host, HostBinding, HostDispatch,
    HostInput, HostResult, Immediate, Policy, Realm, ValueHandle,
};
use jillclimb_local_storage::implement_storage;

pub const DIRECTIVE: &[u8] = br#""use jillclimb";"#;
pub const MAX_SOURCE_BYTES: usize = 1024 * 1024;
const MAX_MESSAGES: usize = 256;
const MAX_STRING_UNITS: usize = 512 * 1024;
const POST_MESSAGE: ExtensionId = ExtensionId::new(1);

#[derive(Debug, PartialEq)]
pub enum Message {
    Undefined,
    Null,
    Boolean(bool),
    Number(f64),
    String(Vec<u16>),
}

#[derive(Debug, PartialEq)]
pub enum Error {
    Syntax(usize),
    Limit,
    Exception,
    InvalidMessage,
    Engine,
}

#[derive(Default)]
struct Outbox {
    messages: Vec<Message>,
    string_units: usize,
}

#[derive(Default)]
struct Worker(Mutex<Outbox>);

impl Host for Worker {
    type Error = io::Error;

    fn cancelled(&self) -> bool {
        false
    }
}

implement_storage!(Worker);

impl ExtensionHost for Worker {
    async fn extension(request: HostDispatch<'_, Self>) -> io::Result<Option<HostResult<'_, Self>>> {
        let (host, service, call) = request.into_parts();
        if service != POST_MESSAGE {
            return Ok(None);
        }
        let invalid = || io::Error::from(io::ErrorKind::InvalidInput);
        let mut out = host
            .0
            .lock()
            .map_err(|_| io::Error::other("worker output unavailable"))?;
        if out.messages.len() >= MAX_MESSAGES {
            return Err(io::ErrorKind::QuotaExceeded.into());
        }
        let mut args = call.values();
        if args.len() != 1 {
            return Err(invalid());
        }
        let message = match args.next().ok_or_else(invalid)? {
            ValueHandle::Undefined => Message::Undefined,
            ValueHandle::Null => Message::Null,
            ValueHandle::Boolean(b) => Message::Boolean(b),
            ValueHandle::Number(n) => Message::Number(n),
            ValueHandle::String(_) => {
                let units = call.string(HostInput::Argument(0)).map_err(|_| invalid())?;
                if units.len() > MAX_STRING_UNITS - out.string_units {
                    return Err(io::ErrorKind::QuotaExceeded.into());
                }
                out.string_units += units.len();
                Message::String(units.into())
            }
            ValueHandle::Object(_) | ValueHandle::Symbol(_) | ValueHandle::BigInt(_) => return Err(invalid()),
        };
        out.messages.push(message);
        Ok(Some(HostResult::Return(Immediate::Undefined)))
    }
}

// All storage and host operations complete immediately. A pending future
// needs additional fuel or memory. Drop it instead of spinning or refilling.
fn complete<T, E: Into<Error>>(future: impl Future<Output = Result<T, E>>) -> Result<T, Error> {
    match pin!(future).poll(&mut Context::from_waker(Waker::noop())) {
        Poll::Ready(result) => result.map_err(Into::into),
        Poll::Pending => Err(Error::Limit),
    }
}

impl From<CompileError<io::Error>> for Error {
    fn from(error: CompileError<io::Error>) -> Self {
        match error {
            CompileError::Syntax { offset, .. } => Self::Syntax(offset),
            CompileError::Fault(fault) => fault.into(),
        }
    }
}

impl From<ExecutionError<io::Error>> for Error {
    fn from(error: ExecutionError<io::Error>) -> Self {
        match error {
            ExecutionError::Exception(_) => Self::Exception,
            ExecutionError::JobCallLimit => Self::Limit,
            ExecutionError::Busy => Self::Engine,
            ExecutionError::Fault(fault) => fault.into(),
        }
    }
}

impl From<Fault<io::Error>> for Error {
    fn from(fault: Fault<io::Error>) -> Self {
        match fault {
            Fault::Host(error) if error.kind() == io::ErrorKind::InvalidInput => Self::InvalidMessage,
            Fault::Host(error) if error.kind() == io::ErrorKind::QuotaExceeded => Self::Limit,
            Fault::Exhausted(_) | Fault::Capacity => Self::Limit,
            _ => Self::Engine,
        }
    }
}

pub struct Program(jillclimb::Program<Vec<u8>>);

impl Program {
    pub fn compile(source: &str) -> Result<Self, Error> {
        if source.len() > MAX_SOURCE_BYTES {
            return Err(Error::Limit);
        }
        complete(jillclimb::compile(
            &Worker::default(),
            source,
            CompileOptions::default(),
            &Policy::bounded(),
        ))
        .map(Self)
    }

    pub fn run(&self) -> Result<Vec<Message>, Error> {
        self.run_with(&Policy::bounded())
    }

    fn run_with(&self, policy: &Policy) -> Result<Vec<Message>, Error> {
        let worker = Worker::default();
        let realm = Realm::new(&worker, policy);
        let binding = HostBinding::Function {
            service: POST_MESSAGE,
            arity: 1,
        };
        complete(realm.install(None, "postMessage", binding))?;
        complete(realm.execute_value(&self.0))?;
        while complete(realm.run_next_job())? {}
        if realm.has_unhandled_rejection()? {
            return Err(Error::Exception);
        }
        drop(realm);
        // Only publish output after the entire turn has succeeded.
        Ok(worker.0.into_inner().map_err(|_| Error::Engine)?.messages)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use jillclimb::{Limit, Resource};

    #[test]
    fn isolated_realms_and_jobs() {
        let program = Program::compile(
            r#""use jillclimb";
            globalThis.count = (globalThis.count || 0) + 1;
            Promise.resolve(42).then(n => postMessage(n));
            postMessage(count);
            postMessage(typeof document);
            postMessage("日本語 中文 \ud800");
        "#,
        )
        .unwrap();
        for _ in 0..2 {
            assert_eq!(
                program.run().unwrap(),
                [
                    Message::Number(1.0),
                    Message::String("undefined".encode_utf16().collect()),
                    Message::String("日本語 中文 ".encode_utf16().chain([0xd800]).collect()),
                    Message::Number(42.0),
                ]
            );
        }
    }

    #[test]
    fn primitive_values() {
        let program = Program::compile("postMessage(null);postMessage(false);postMessage(undefined);").unwrap();
        assert_eq!(
            program.run().unwrap(),
            [Message::Null, Message::Boolean(false), Message::Undefined]
        );
    }

    #[test]
    fn failed_turns_never_publish_partial_results() {
        assert!(matches!(Program::compile("let = ;"), Err(Error::Syntax(_))));
        for (source, error) in [
            ("postMessage(1);throw 2", Error::Exception),
            ("Promise.reject(42)", Error::Exception),
            ("postMessage({})", Error::InvalidMessage),
            ("postMessage(1, [])", Error::InvalidMessage),
            ("for (let i=0;i<257;i++) postMessage(i)", Error::Limit),
            ("postMessage('x'.repeat(524289))", Error::Limit),
        ] {
            assert_eq!(Program::compile(source).unwrap().run(), Err(error), "{source}");
        }
    }

    #[test]
    fn quotas_cancel_without_waiting_for_refill() {
        assert!(matches!(
            Program::compile(&" ".repeat(MAX_SOURCE_BYTES + 1)),
            Err(Error::Limit)
        ));
        let program = Program::compile("for (;;) {}").unwrap();
        for (resource, units) in [
            (Resource::MemoryBytes, 0),
            (Resource::Fuel, 0),
            (Resource::Fuel, 10_000),
        ] {
            let mut policy = Policy::bounded();
            policy.set(resource, Limit::Finite(units));
            assert_eq!(program.run_with(&policy), Err(Error::Limit));
        }
    }
}
