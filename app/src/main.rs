//! Launcher of the Craft Anything bridge: starts the real program built by
//! CMake (cxx661-server by default, any other toolkit program with
//! CXX661_PROGRAM=name) and hands it every argument unchanged.

use std::env;
use std::ffi::OsString;
use std::path::PathBuf;
use std::process::Command;

fn main() {
    let dir = env::var("CXX661_PROGRAM_DIR").unwrap_or_else(|_| "out/default/bin".to_string());
    let program = env::var("CXX661_PROGRAM").unwrap_or_else(|_| "cxx661-server".to_string());
    let mut path = PathBuf::from(&dir).join(&program);
    if cfg!(windows) {
        path.set_extension("exe");
    }
    if !path.exists() {
        eprintln!("cxx661: {} not found - run `cargo build` first", path.display());
        std::process::exit(1);
    }
    let args: Vec<OsString> = env::args_os().skip(1).collect();
    let mut command = Command::new(&path);
    command.args(&args);
    #[cfg(unix)]
    {
        // replace the launcher with the program: signals and exit status pass through
        use std::os::unix::process::CommandExt;
        let err = command.exec();
        eprintln!("cxx661: cannot start {}: {err}", path.display());
        std::process::exit(1);
    }
    #[cfg(not(unix))]
    {
        let status = command.status().unwrap_or_else(|e| panic!("cannot start {}: {e}", path.display()));
        std::process::exit(status.code().unwrap_or(1));
    }
}
