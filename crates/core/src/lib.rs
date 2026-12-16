//! Zengram core: the bridge between TDLib and the rest of the app.
//!
//! ```no_run
//! # async fn demo() -> Result<(), Box<dyn std::error::Error>> {
//! let config = zengram_core::Config::load()?;
//! let (core, mut events) = zengram_core::start(config);
//! while let Some(event) = events.recv().await {
//!     println!("{event:?}");
//! }
//! # let _ = core; Ok(()) }
//! ```

mod client;
pub mod config;
mod convert;
pub mod model;

pub use client::{Core, TdError, TdResult, start};
pub use config::{Config, ConfigError};
pub use model::*;
