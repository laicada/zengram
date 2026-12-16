//! Client configuration.
//!
//! `api_id` and `api_hash` are personal credentials from <https://my.telegram.org/apps>.
//! They are never compiled into the binary or committed: they are read at runtime,
//! first from the environment (optionally via a gitignored `.env` file), then from
//! `config.toml` in the user's config folder, and finally from values baked in at
//! compile time by CI (GitHub Actions secrets), so the installer works out of the box.

use std::path::{Path, PathBuf};

use directories::ProjectDirs;
use serde::Deserialize;

/// Environment variable names.
pub const ENV_API_ID: &str = "ZENGRAM_API_ID";
pub const ENV_API_HASH: &str = "ZENGRAM_API_HASH";
pub const ENV_TEST_DC: &str = "ZENGRAM_TEST_DC";
pub const ENV_DATA_DIR: &str = "ZENGRAM_DATA_DIR";

#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub struct Config {
    pub api_id: i32,
    pub api_hash: String,
    pub use_test_dc: bool,
    /// Where TDLib keeps its database and downloaded files.
    pub data_dir: PathBuf,
    pub system_language: String,
}

#[derive(Debug, thiserror::Error)]
pub enum ConfigError {
    #[error(
        "не заданы api_id и api_hash. Укажите {ENV_API_ID} и {ENV_API_HASH} в переменных окружения \
         или в файле .env, либо создайте {0}"
    )]
    Missing(String),
    #[error("{ENV_API_ID} должен быть числом, получено «{0}»")]
    BadApiId(String),
    #[error("не удалось прочитать {path}: {source}")]
    Read {
        path: String,
        source: std::io::Error,
    },
    #[error("ошибка в {path}: {source}")]
    Parse {
        path: String,
        source: toml::de::Error,
    },
    #[error("не удалось определить папку с данными пользователя")]
    NoHome,
}

#[derive(Debug, Default, Deserialize)]
struct FileConfig {
    api_id: Option<i32>,
    api_hash: Option<String>,
    use_test_dc: Option<bool>,
    data_dir: Option<PathBuf>,
}

impl Config {
    /// Platform folders, e.g. `%APPDATA%\zengram\Zengram\config` on Windows.
    pub fn project_dirs() -> Option<ProjectDirs> {
        ProjectDirs::from("org", "zengram", "Zengram")
    }

    /// Path of the optional `config.toml`.
    pub fn config_file() -> Option<PathBuf> {
        Self::project_dirs().map(|d| d.config_dir().join("config.toml"))
    }

    /// Loads configuration: environment (and `.env`) first, then `config.toml`.
    pub fn load() -> Result<Self, ConfigError> {
        let _ = dotenvy::dotenv();
        let dirs = Self::project_dirs().ok_or(ConfigError::NoHome)?;
        let file_path = dirs.config_dir().join("config.toml");
        let file = read_file(&file_path)?;

        let api_id = match std::env::var(ENV_API_ID) {
            Ok(raw) if !raw.trim().is_empty() => Some(
                raw.trim()
                    .parse::<i32>()
                    .map_err(|_| ConfigError::BadApiId(raw.clone()))?,
            ),
            _ => file.api_id.filter(|id| *id != 0).or_else(|| {
                // Release builds get the keys from CI secrets at compile time.
                option_env!("ZENGRAM_API_ID").and_then(|v| v.trim().parse().ok())
            }),
        };
        let api_hash = std::env::var(ENV_API_HASH)
            .ok()
            .filter(|s| !s.trim().is_empty())
            .or(file.api_hash.filter(|s| !s.trim().is_empty()))
            .or_else(|| {
                option_env!("ZENGRAM_API_HASH")
                    .filter(|s| !s.trim().is_empty())
                    .map(str::to_owned)
            });

        let (Some(api_id), Some(api_hash)) = (api_id, api_hash) else {
            return Err(ConfigError::Missing(file_path.display().to_string()));
        };

        let use_test_dc = std::env::var(ENV_TEST_DC)
            .map(|v| matches!(v.trim(), "1" | "true" | "yes"))
            .unwrap_or(file.use_test_dc.unwrap_or(false));

        let data_dir = std::env::var_os(ENV_DATA_DIR)
            .map(PathBuf::from)
            .or(file.data_dir)
            .unwrap_or_else(|| dirs.data_local_dir().join("tdlib"));

        Ok(Self {
            api_id,
            api_hash: api_hash.trim().to_owned(),
            use_test_dc,
            data_dir,
            system_language: "ru".into(),
        })
    }
}

fn read_file(path: &Path) -> Result<FileConfig, ConfigError> {
    match std::fs::read_to_string(path) {
        Ok(text) => toml::from_str(&text).map_err(|source| ConfigError::Parse {
            path: path.display().to_string(),
            source,
        }),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(FileConfig::default()),
        Err(source) => Err(ConfigError::Read {
            path: path.display().to_string(),
            source,
        }),
    }
}
