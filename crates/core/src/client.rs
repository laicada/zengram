//! The TDLib bridge.
//!
//! TDLib is driven by one dedicated OS thread that blocks in `td_receive`.
//! Updates are converted to [`Event`]s and pushed into an unbounded channel;
//! responses to requests are routed back to the awaiting futures by tdlib-rs.
//! Requests are plain `async fn`s and work on any executor.

use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::thread;

use tdlib_rs::enums::{self, AuthorizationState, ChatList, InputMessageContent, Update};
use tdlib_rs::{functions, types};
use tokio::sync::mpsc::{UnboundedReceiver, UnboundedSender, unbounded_channel};

use crate::config::Config;
use crate::convert;
use crate::model::*;

/// Error returned by TDLib.
#[derive(Clone, Debug, PartialEq, Eq, thiserror::Error)]
#[error("{message} ({code})")]
pub struct TdError {
    pub code: i32,
    pub message: String,
}

impl From<types::Error> for TdError {
    fn from(e: types::Error) -> Self {
        Self {
            code: e.code,
            message: e.message,
        }
    }
}

impl TdError {
    /// TDLib answers 404 to `loadChats` once the whole list is loaded.
    pub fn is_not_found(&self) -> bool {
        self.code == 404
    }
}

pub type TdResult<T> = Result<T, TdError>;

/// Cheap, cloneable handle to a running TDLib client.
#[derive(Clone, Debug)]
pub struct Core {
    client_id: i32,
    running: Arc<AtomicBool>,
}

/// Starts TDLib and returns a handle plus the stream of events.
///
/// Authorization parameters are answered automatically from `config`;
/// the caller only has to react to [`AuthStep`] changes.
pub fn start(config: Config) -> (Core, UnboundedReceiver<Event>) {
    let client_id = tdlib_rs::create_client();
    let running = Arc::new(AtomicBool::new(true));
    let (tx, rx) = unbounded_channel();

    let flag = running.clone();
    thread::Builder::new()
        .name("zengram-tdlib".into())
        .spawn(move || receive_loop(client_id, config, tx, flag))
        .expect("failed to spawn the TDLib thread");

    // TDLib only starts sending updates for a client after its first request.
    spawn_blocking_request(async move {
        if let Err(e) = functions::set_log_verbosity_level(1, client_id).await {
            log::warn!("set_log_verbosity_level: {}", e.message);
        }
    });

    (Core { client_id, running }, rx)
}

fn receive_loop(
    client_id: i32,
    config: Config,
    tx: UnboundedSender<Event>,
    running: Arc<AtomicBool>,
) {
    let config = Arc::new(config);
    while running.load(Ordering::Acquire) {
        let Some((update, id)) = tdlib_rs::receive() else {
            continue;
        };
        if id != client_id {
            continue;
        }
        if let Update::AuthorizationState(u) = &update {
            match u.authorization_state {
                AuthorizationState::WaitTdlibParameters => {
                    let config = config.clone();
                    spawn_blocking_request(async move {
                        if let Err(e) = send_parameters(&config, client_id).await {
                            log::error!("set_tdlib_parameters: {}", e.message);
                        }
                    });
                }
                AuthorizationState::Closed => running.store(false, Ordering::Release),
                _ => {}
            }
        }
        if let Some(event) = convert::event(update)
            && tx.send(event).is_err()
        {
            // Nobody listens any more: shut TDLib down cleanly.
            spawn_blocking_request(async move {
                let _ = functions::close(client_id).await;
            });
        }
    }
    log::info!("TDLib thread stopped");
}

/// Runs a request future to completion on a short-lived thread. Used from the
/// receive thread itself, which must never block on a response.
fn spawn_blocking_request(fut: impl Future<Output = ()> + Send + 'static) {
    thread::spawn(move || futures::executor::block_on(fut));
}

async fn send_parameters(config: &Config, client_id: i32) -> Result<(), types::Error> {
    let db = config.data_dir.join("db");
    let files = config.data_dir.join("files");
    functions::set_tdlib_parameters(
        config.use_test_dc,
        db.to_string_lossy().into_owned(),
        files.to_string_lossy().into_owned(),
        String::new(),
        true,
        true,
        true,
        true,
        config.api_id,
        config.api_hash.clone(),
        config.system_language.clone(),
        "Desktop".into(),
        std::env::consts::OS.into(),
        format!("Zengram {}", env!("CARGO_PKG_VERSION")),
        client_id,
    )
    .await
}

impl Core {
    pub fn client_id(&self) -> i32 {
        self.client_id
    }

    /// False once TDLib has closed this client (after log-out or `close`).
    pub fn is_running(&self) -> bool {
        self.running.load(Ordering::Acquire)
    }

    // ── Authorization ────────────────────────────────────────────────────

    pub async fn submit_phone(&self, phone: String) -> TdResult<()> {
        Ok(functions::set_authentication_phone_number(phone, None, self.client_id).await?)
    }

    pub async fn submit_code(&self, code: String) -> TdResult<()> {
        Ok(functions::check_authentication_code(code, self.client_id).await?)
    }

    pub async fn submit_password(&self, password: String) -> TdResult<()> {
        Ok(functions::check_authentication_password(password, self.client_id).await?)
    }

    pub async fn resend_code(&self) -> TdResult<()> {
        Ok(functions::resend_authentication_code(None, self.client_id).await?)
    }

    pub async fn register(&self, first_name: String, last_name: String) -> TdResult<()> {
        Ok(functions::register_user(first_name, last_name, false, self.client_id).await?)
    }

    pub async fn log_out(&self) -> TdResult<()> {
        Ok(functions::log_out(self.client_id).await?)
    }

    pub async fn close(&self) -> TdResult<()> {
        Ok(functions::close(self.client_id).await?)
    }

    // ── Chats and messages ───────────────────────────────────────────────

    /// Asks TDLib to load the next page of the main chat list. Chats arrive as
    /// [`Event::NewChat`]/[`Event::ChatPosition`]. Returns a 404 error when
    /// everything is loaded.
    pub async fn load_chats(&self, limit: i32, archive: bool) -> TdResult<()> {
        let list = if archive {
            ChatList::Archive
        } else {
            ChatList::Main
        };
        Ok(functions::load_chats(Some(list), limit, self.client_id).await?)
    }

    pub async fn open_chat(&self, chat_id: ChatId) -> TdResult<()> {
        Ok(functions::open_chat(chat_id, self.client_id).await?)
    }

    pub async fn close_chat(&self, chat_id: ChatId) -> TdResult<()> {
        Ok(functions::close_chat(chat_id, self.client_id).await?)
    }

    /// Messages older than `from_message_id` (0 = newest), newest first.
    ///
    /// TDLib may return fewer messages than asked, especially on the first
    /// call for a chat, so this keeps asking until `limit` or the start of the
    /// chat is reached.
    pub async fn history(
        &self,
        chat_id: ChatId,
        from_message_id: MessageId,
        limit: i32,
    ) -> TdResult<Vec<Message>> {
        let mut out: Vec<Message> = Vec::new();
        let mut from = from_message_id;
        // Bounded: a few round-trips are enough to fill the first screen.
        for _ in 0..5 {
            if out.len() as i32 >= limit {
                break;
            }
            let enums::Messages::Messages(page) = functions::get_chat_history(
                chat_id,
                from,
                0,
                limit - out.len() as i32,
                false,
                self.client_id,
            )
            .await?;
            // Whether `from` itself is included has varied between TDLib
            // versions, so drop anything not strictly older.
            let batch: Vec<Message> = page
                .messages
                .iter()
                .flatten()
                .filter(|m| from == 0 || m.id < from)
                .map(convert::message)
                .collect();
            let Some(oldest) = batch.last() else { break };
            from = oldest.id;
            out.extend(batch);
        }
        Ok(out)
    }

    pub async fn send_text(&self, chat_id: ChatId, text: String) -> TdResult<Message> {
        let content = InputMessageContent::InputMessageText(types::InputMessageText {
            text: types::FormattedText {
                text,
                entities: Vec::new(),
            },
            link_preview_options: None,
            clear_draft: true,
        });
        let enums::Message::Message(m) =
            functions::send_message(chat_id, None, None, None, content, self.client_id).await?;
        Ok(convert::message(&m))
    }

    /// Marks messages as read.
    pub async fn view_messages(&self, chat_id: ChatId, ids: Vec<MessageId>) -> TdResult<()> {
        Ok(functions::view_messages(chat_id, ids, None, true, self.client_id).await?)
    }
}
