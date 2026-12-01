use std::ffi::OsStr;
use std::os::unix::ffi::OsStrExt;
use std::{env, ffi::OsString, path::PathBuf, sync::OnceLock};

use rootcause::prelude::*;

static HOME: OnceLock<PathBuf> = OnceLock::new();

/// returns `$HOME` or the user's home directory from `/etc/passwd`,
/// if available after validating that the user own the directory.
pub fn get_home() -> Result<PathBuf, Report> {
    if let Some(home_dir) = HOME.get() {
        return Ok(home_dir.to_path_buf());
    }

    if let Some(home_dir) = env::home_dir() {
        // NOTE: `std::env::home_dir()` can returns an empty `PathBuf` if the information is from
        // from `getpwuid_r`
        if home_dir.as_os_str().is_empty() {
            bail!("Could not determine user's home directory");
        }

        return Ok(HOME.get_or_init(|| home_dir).to_path_buf());
    }

    bail!("cannot determine user's home directory")
}

/// returns `$XDG_CACHE_HOME` or `$CACHE_DIRECTORY` or `$HOME/.cache` in this order.
pub fn get_cache_dir() -> Result<PathBuf, Report> {
    if let Some(cache_dir) = env::var_os("CACHE_DIRECTORY").or_else(|| env::var_os("XDG_CACHE_HOME")) {
        return Ok(PathBuf::from(cache_dir));
    }

    Ok(get_home()?.join(".cache"))
}

/// returns `$XDG_CONFIG_DIR` or `$HOME/.config`.
pub fn get_config_dir() -> Result<PathBuf, Report> {
    if let Some(config_dir) = env::var_os("XDG_CONFIG_HOME") {
        return Ok(PathBuf::from(config_dir));
    }

    Ok(get_home()?.join(".config"))
}

/// returns the directories to search for user configuration files.
pub fn get_config_dirs() -> Result<Vec<PathBuf>, Report> {
    let config_dirs = env::var_os("XDG_CONFIG_DIRS").unwrap_or_else(|| OsString::from("/etc/xdg"));

    let mut dirs: Vec<PathBuf> = config_dirs
        .as_bytes()
        .split(|c| *c == b':')
        .map(OsStr::from_bytes)
        .map(PathBuf::from)
        .collect();

    if let Ok(config_dir) = get_config_dir() {
        dirs.insert(0, config_dir);
    }

    Ok(dirs)
}

/// returns `$XDG_DATA_HOME` or `$HOME/.local/share`.
pub fn get_data_dir() -> Result<PathBuf, Report> {
    if let Some(data_dir) = env::var_os("XDG_DATA_HOME") {
        return Ok(PathBuf::from(data_dir));
    }

    Ok(get_home()?.join(".local/share"))
}

/// returns `$XDG_STATE_HOME` or `$HOME/.local/state`.
pub fn get_state_dir() -> Result<PathBuf, Report> {
    if let Some(state_dir) = env::var_os("XDG_STATE_HOME") {
        return Ok(PathBuf::from(state_dir));
    }

    Ok(get_home()?.join(".local/state"))
}

/// Create `$XDG_STATE_HOME/nix` or `$HOME/.local/state/nix`, and returns the path to it.
/// NOTE: not to be confused with `settings.nixStateDir`
pub fn create_nix_state_dir() -> Result<PathBuf, Report> {
    let dir = get_state_dir()?.join("nix");

    std::fs::create_dir_all(&dir)?;

    Ok(dir)
}
