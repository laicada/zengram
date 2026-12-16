# Zengram

Минималистичный десктопный клиент Telegram на Rust. Протокол: [TDLib](https://core.telegram.org/tdlib)
через [tdlib-rs](https://crates.io/crates/tdlib-rs), интерфейс: [iced](https://iced.rs) 0.14.
Оформление: концепция «Ночь», почти чёрный фон и багровые акценты.

## Установка (Windows)

Сборка вручную не нужна. Готовые файлы собирает GitHub Actions:

- **Релиз**: вкладка *Releases* → `Zengram-setup-win64.exe` (установщик) или
  `Zengram-portable-win64.zip` (без установки). Релиз создаётся при пуше тега `v*`,
  например `git tag v0.1.0 && git push --tags`.
- **Свежая сборка из main**: вкладка *Actions* → последний запуск *Windows installer* → артефакт
  `Zengram-windows`.

Установщик ставит программу в профиль пользователя, права администратора не нужны.

### Ключи Telegram API

Telegram требует для каждого клиента свои `api_id` и `api_hash`. Их **не хранят в репозитории**:

1. Получите ключи на <https://my.telegram.org/apps>.
2. В репозитории на GitHub: *Settings → Secrets and variables → Actions → New repository secret*,
   добавьте `ZENGRAM_API_ID` и `ZENGRAM_API_HASH`.
3. CI вшивает их в релизную сборку, и установщик работает сразу.

Если сборка сделана без секретов, Zengram покажет экран настройки. Тогда ключи можно задать
переменными окружения `ZENGRAM_API_ID`/`ZENGRAM_API_HASH`, файлом `.env` рядом с программой
или файлом `%APPDATA%\zengram\Zengram\config\config.toml` (см. `config.example.toml`).

## Устройство

```
crates/
  core/   мост к TDLib: отдельный поток td_receive, обновления → события в канал,
          запросы как async fn; конвертация типов TDLib в свои модели
  state/  состояние клиента (чаты, сообщения, пользователи), применяет события; юнит-тесты
  ui/     приложение iced: вход (телефон, код, 2FA, регистрация), список чатов,
          лента и плавающее поле ввода; тема «Ночь»
installer/zengram.iss         скрипт установщика Inno Setup
.github/workflows/windows.yml сборка, тесты, установщик, релиз
```

Данные TDLib (сессия, кэш) лежат в `%LOCALAPPDATA%\zengram\Zengram\data\tdlib`.

## Разработка

Нужен Rust stable (1.88+). TDLib скачивается автоматически при сборке (фича `download-tdlib`).

```sh
cp .env.example .env   # вписать свои ключи
cargo run              # запуск
cargo test --workspace
```

Другие источники TDLib: `--no-default-features --features zengram/local-tdlib`
(с `LOCAL_TDLIB_PATH`) или `zengram/pkg-config`. Проверка типов без TDLib:
`cargo check --workspace --no-default-features --features zengram/docs`.

## Что уже есть

- Вход: телефон, код (с повторной отправкой), облачный пароль, регистрация нового номера
- Список чатов в порядке Telegram, архив, поиск по названию, счётчики непрочитанного и упоминаний
- Лента сообщений: текст, подписи к медиа, служебные сообщения, статусы ✓/✓✓, догрузка истории
- Отправка текста, отметка прочитанного, выход из аккаунта

## Дальше

Медиа (фото, файлы, голосовые), ответы и пересылка, редактирование и удаление, реакции, папки,
уведомления, звонки. Цель: функциональность обычного Telegram в минималистичном интерфейсе.
