//! Launcher of the Craft Anything bridge: starts the real program built by
//! CMake (cxx661-editor by default, any other toolkit program with
//! CXX661_PROGRAM=name) and hands it every argument unchanged.
//!
//! The reference picture of the project shows the editor with the sample
//! Definition File, so the editor opens that file when the caller names none.

use std::env;
use std::ffi::OsString;
use std::path::PathBuf;
use std::process::Command;

/// Whether an argument names a Definition File (a free path or `--file`).
fn names_definition_file(arg: &OsString) -> bool {
    let text = arg.to_string_lossy();
    text.ends_with(".xml") || text == "--file" || text == "-file" || text.starts_with("--file=") || text.starts_with("-file=")
}

fn main() {
    let dir = env::var("CXX661_PROGRAM_DIR").unwrap_or_else(|_| "out/default/bin".to_string());
    let program = env::var("CXX661_PROGRAM").ok().filter(|name| !name.is_empty())
        .unwrap_or_else(|| "cxx661-editor".to_string());
    let mut path = PathBuf::from(&dir).join(&program);
    if cfg!(windows) {
        path.set_extension(".exe");
    }
    if !path.exists() {
        eprintln!("cxx661: {} not found - run `cargo build` first", path.display());
        std::process::exit(1);
    }
    let mut args: Vec<OsString> = env::args_os().skip(1).collect();
    // the sample sits with the assets copied next to the program (assets/, see
    // bootstrap.cmake); an older build tree keeps it at the root of the toolkit
    // two or three levels above the programs (out/bin, out/<preset>/bin)
    if program == "cxx661-editor" && !args.iter().any(names_definition_file) {
        let bin = PathBuf::from(&dir);
        let candidates = [
            bin.join("assets/sampleFiles/ARINC_WidgetSet1.xml"),
            bin.join("../../../sampleFiles/ARINC_WidgetSet1.xml"),
            bin.join("../../sampleFiles/ARINC_WidgetSet1.xml"),
            bin.join("../sampleFiles/ARINC_WidgetSet1.xml"),
            bin.join("sampleFiles/ARINC_WidgetSet1.xml"),
        ];
        if let Some(sample) = candidates.iter().find(|candidate| candidate.is_file()) {
            args.push(sample.as_os_str().to_os_string());
        }
    }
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
