//! Application state and the Elm-style update loop.

use iced::futures::SinkExt;
use iced::{Element, Subscription, Task};
use zengram_core::model::{AuthStep, ChatId, Event, Message as TgMessage};
use zengram_core::{Config, Core, TdError};
use zengram_state::{ListKind, Store};

use crate::view;

/// How many messages to fetch per history page.
const HISTORY_PAGE: i32 = 50;
/// Chats per `loadChats` call; paging continues until TDLib reports the end.
const CHATS_PAGE: i32 = 100;

#[derive(Debug, Clone)]
pub enum Message {
    // From the TDLib bridge.
    CoreReady(Core),
    CoreFailed(String),
    Core(Event),

    // Login.
    PhoneChanged(String),
    CodeChanged(String),
    PasswordChanged(String),
    FirstNameChanged(String),
    LastNameChanged(String),
    SubmitPhone,
    SubmitCode,
    SubmitPassword,
    SubmitRegistration,
    ResendCode,
    AuthDone(Result<(), TdError>),

    // Main window.
    ChatsLoaded(ListKind, Result<(), TdError>),
    ShowList(ListKind),
    SearchChanged(String),
    SelectChat(ChatId),
    LoadOlder,
    HistoryLoaded(ChatId, Result<Vec<TgMessage>, TdError>),
    ComposerChanged(String),
    Send,
    Sent(Result<TgMessage, TdError>),
    LogOut,
    Ignore,
}

#[derive(Default)]
pub struct Login {
    pub phone: String,
    pub code: String,
    pub password: String,
    pub first_name: String,
    pub last_name: String,
    pub busy: bool,
    pub error: Option<String>,
}

#[derive(Default)]
pub struct App {
    pub core: Option<Core>,
    /// Set when the client can't start at all (e.g. no api_id configured).
    pub fatal: Option<String>,
    pub store: Store,
    pub login: Login,
    pub list: ListKind,
    pub search: String,
    pub selected: Option<ChatId>,
    pub composer: String,
    pub loading_history: bool,
    pub error: Option<String>,
}

impl App {
    pub fn boot() -> (Self, Task<Message>) {
        (Self::default(), Task::none())
    }

    pub fn title(&self) -> String {
        match self.selected.and_then(|id| self.store.chat(id)) {
            Some(chat) => format!("{} · Zengram", chat.title),
            None => "Zengram".into(),
        }
    }

    pub fn subscription(&self) -> Subscription<Message> {
        Subscription::run(core_events)
    }

    pub fn view(&self) -> Element<'_, Message> {
        view::root(self)
    }

    fn core(&self) -> Option<Core> {
        self.core.clone()
    }

    /// Runs a core request and maps its result to a message.
    fn request<T, F>(
        &self,
        f: impl FnOnce(Core) -> F,
        done: impl Fn(Result<T, TdError>) -> Message + Send + 'static,
    ) -> Task<Message>
    where
        F: Future<Output = Result<T, TdError>> + Send + 'static,
        T: Send + 'static,
    {
        match self.core() {
            Some(core) => Task::perform(f(core), done),
            None => Task::none(),
        }
    }

    pub fn update(&mut self, message: Message) -> Task<Message> {
        match message {
            Message::CoreReady(core) => {
                self.core = Some(core);
                Task::none()
            }
            Message::CoreFailed(error) => {
                self.fatal = Some(error);
                Task::none()
            }
            Message::Core(event) => self.on_event(event),

            Message::PhoneChanged(v) => edit(&mut self.login.phone, v),
            Message::CodeChanged(v) => edit(&mut self.login.code, v),
            Message::PasswordChanged(v) => edit(&mut self.login.password, v),
            Message::FirstNameChanged(v) => edit(&mut self.login.first_name, v),
            Message::LastNameChanged(v) => edit(&mut self.login.last_name, v),
            Message::SubmitPhone => {
                let phone = self.login.phone.trim().to_owned();
                self.auth_request(move |c| async move { c.submit_phone(phone).await })
            }
            Message::SubmitCode => {
                let code = self.login.code.trim().to_owned();
                self.auth_request(move |c| async move { c.submit_code(code).await })
            }
            Message::SubmitPassword => {
                let password = self.login.password.clone();
                self.auth_request(move |c| async move { c.submit_password(password).await })
            }
            Message::SubmitRegistration => {
                let first = self.login.first_name.trim().to_owned();
                let last = self.login.last_name.trim().to_owned();
                self.auth_request(move |c| async move { c.register(first, last).await })
            }
            Message::ResendCode => self.auth_request(|c| async move { c.resend_code().await }),
            Message::AuthDone(result) => {
                self.login.busy = false;
                self.login.error = result.err().map(|e| human_error(&e));
                Task::none()
            }

            Message::ChatsLoaded(list, result) => match result {
                Ok(()) => self.load_chats(list),
                Err(e) if e.is_not_found() => Task::none(),
                Err(e) => {
                    self.error = Some(human_error(&e));
                    Task::none()
                }
            },
            Message::ShowList(list) => {
                self.list = list;
                if list == ListKind::Archive {
                    self.load_chats(list)
                } else {
                    Task::none()
                }
            }
            Message::SearchChanged(v) => edit(&mut self.search, v),
            Message::SelectChat(chat_id) => self.select_chat(chat_id),
            Message::LoadOlder => match self.selected {
                Some(chat_id) => self.load_history(chat_id),
                None => Task::none(),
            },
            Message::HistoryLoaded(chat_id, result) => {
                self.loading_history = false;
                match result {
                    Ok(page) => {
                        let complete = page.len() < HISTORY_PAGE as usize;
                        let unread: Vec<_> =
                            page.iter().filter(|m| !m.outgoing).map(|m| m.id).collect();
                        self.store.add_history(chat_id, page, complete);
                        self.mark_read(chat_id, unread)
                    }
                    Err(e) => {
                        self.error = Some(human_error(&e));
                        Task::none()
                    }
                }
            }
            Message::ComposerChanged(v) => edit(&mut self.composer, v),
            Message::Send => {
                let text = self.composer.trim().to_owned();
                let Some(chat_id) = self.selected else {
                    return Task::none();
                };
                if text.is_empty() {
                    return Task::none();
                }
                self.composer.clear();
                self.request(
                    move |c| async move { c.send_text(chat_id, text).await },
                    Message::Sent,
                )
            }
            Message::Sent(result) => {
                if let Err(e) = result {
                    self.error = Some(human_error(&e));
                }
                Task::none()
            }
            Message::LogOut => {
                self.request(|c| async move { c.log_out().await }, |_| Message::Ignore)
            }
            Message::Ignore => Task::none(),
        }
    }

    fn auth_request<F>(&mut self, f: impl FnOnce(Core) -> F) -> Task<Message>
    where
        F: Future<Output = Result<(), TdError>> + Send + 'static,
    {
        if self.login.busy {
            return Task::none();
        }
        self.login.busy = true;
        self.login.error = None;
        self.request(f, Message::AuthDone)
    }

    fn on_event(&mut self, event: Event) -> Task<Message> {
        let mut task = Task::none();
        match &event {
            Event::Auth(step) => {
                self.login.busy = false;
                match step {
                    AuthStep::Ready => task = self.load_chats(ListKind::Main),
                    AuthStep::WaitPhone => {
                        self.login.code.clear();
                        self.login.password.clear();
                        self.selected = None;
                    }
                    AuthStep::WaitPassword { .. } => self.login.code.clear(),
                    AuthStep::Closed => {
                        // After log-out TDLib closes; start a fresh client.
                        self.core = None;
                        self.selected = None;
                    }
                    _ => {}
                }
            }
            Event::NewMessage(m) if Some(m.chat_id) == self.selected && !m.outgoing => {
                task = self.mark_read(m.chat_id, vec![m.id]);
            }
            _ => {}
        }
        self.store.apply(event);
        task
    }

    fn load_chats(&self, list: ListKind) -> Task<Message> {
        let archive = list == ListKind::Archive;
        self.request(
            move |c| async move { c.load_chats(CHATS_PAGE, archive).await },
            move |r| Message::ChatsLoaded(list, r),
        )
    }

    fn select_chat(&mut self, chat_id: ChatId) -> Task<Message> {
        if self.selected == Some(chat_id) {
            return Task::none();
        }
        let previous = self.selected.replace(chat_id);
        self.composer.clear();
        self.error = None;

        let close = match previous {
            Some(prev) => self.request(
                move |c| async move { c.close_chat(prev).await },
                |_| Message::Ignore,
            ),
            None => Task::none(),
        };
        let open = self.request(
            move |c| async move { c.open_chat(chat_id).await },
            |_| Message::Ignore,
        );
        let history = if self.store.has_history(chat_id) {
            Task::none()
        } else {
            self.load_history(chat_id)
        };
        Task::batch([close, open, history])
    }

    fn load_history(&mut self, chat_id: ChatId) -> Task<Message> {
        if self.loading_history || self.store.history_complete(chat_id) {
            return Task::none();
        }
        self.loading_history = true;
        let from = self.store.oldest_message_id(chat_id).unwrap_or(0);
        self.request(
            move |c| async move { c.history(chat_id, from, HISTORY_PAGE).await },
            move |r| Message::HistoryLoaded(chat_id, r),
        )
    }

    fn mark_read(&self, chat_id: ChatId, ids: Vec<i64>) -> Task<Message> {
        if ids.is_empty() {
            return Task::none();
        }
        self.request(
            move |c| async move { c.view_messages(chat_id, ids).await },
            |_| Message::Ignore,
        )
    }
}

fn edit(field: &mut String, value: String) -> Task<Message> {
    *field = value;
    Task::none()
}

/// TDLib error codes → short Russian text.
fn human_error(e: &TdError) -> String {
    match e.message.as_str() {
        "PHONE_NUMBER_INVALID" => "Неверный номер телефона".into(),
        "PHONE_CODE_INVALID" => "Неверный код".into(),
        "PHONE_CODE_EXPIRED" => "Код устарел, запросите новый".into(),
        "PASSWORD_HASH_INVALID" => "Неверный пароль".into(),
        "PHONE_NUMBER_BANNED" => "Этот номер заблокирован в Telegram".into(),
        m if m.starts_with("FLOOD_WAIT") || m.starts_with("Too Many Requests") => {
            "Слишком много попыток, подождите немного".into()
        }
        m => m.to_owned(),
    }
}

/// Starts TDLib and forwards its events into the iced runtime.
///
/// The client lives as long as this subscription. After log-out TDLib closes
/// the client, and the loop below starts a fresh one.
fn core_events() -> impl iced::futures::Stream<Item = Message> {
    iced::stream::channel(
        256,
        async |mut out: iced::futures::channel::mpsc::Sender<Message>| {
            loop {
                let config = match Config::load() {
                    Ok(config) => config,
                    Err(e) => {
                        let _ = out.send(Message::CoreFailed(e.to_string())).await;
                        return;
                    }
                };
                let (core, mut events) = zengram_core::start(config);
                if out.send(Message::CoreReady(core)).await.is_err() {
                    return;
                }
                let mut closed = false;
                while let Some(event) = events.recv().await {
                    closed = matches!(event, Event::Auth(AuthStep::Closed));
                    if out.send(Message::Core(event)).await.is_err() {
                        return;
                    }
                    if closed {
                        break;
                    }
                }
                if !closed {
                    return;
                }
                // Logged out: TDLib closed this client. Start a new one so the
                // login screen appears again.
            }
        },
    )
}
