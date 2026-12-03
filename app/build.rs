//! Runs the CMake build of the toolkit and tells the launcher where the
//! programs were put. Nothing is compiled by cargo itself.

use std::env;
use std::path::{Path, PathBuf};
use std::process::Command;

fn toolchain() -> Option<(PathBuf, PathBuf)> {
    if let Ok(root) = env::var("CXX661_GCC_ROOT") {
        let root = PathBuf::from(root);
        let cc = root.join("bin").join("gcc");
        let cxx = root.join("bin").join("g++");
        if cc.exists() && cxx.exists() {
            return Some((cc, cxx));
        }
    }
    // the toolchains directory used on this machine (gcc-15.1.0)
    let home = env::var("HOME").ok()?;
    for dir in ["gcc-15.1.0-x86_64", "gcc-15", "gcc-15.1.0"] {
        let root = Path::new(&home).join("toolchains").join(dir);
        let cc = root.join("bin").join("gcc");
        let cxx = root.join("bin").join("g++");
        if cc.exists() && cxx.exists() {
            return Some((cc, cxx));
        }
    }
    None
}

fn run(command: &mut Command) {
    let displayed = format!("{:?}", command);
    let status = command.status().unwrap_or_else(|e| panic!("cannot run {displayed}: {e}"));
    if !status.success() {
        panic!("{displayed} failed with {status}");
    }
}

fn main() {
    let manifest = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("CARGO_MANIFEST_DIR"));
    // Always a Release CMake build: the toolkit is the same for every cargo
    // profile, and one build directory keeps the (long) third-party build.
    let build_type = "Release";
    let build_dir = manifest.join("out").join("default");

    let mut configure = Command::new("cmake");
    configure.args(["-S", manifest.to_str().unwrap(), "-B", build_dir.to_str().unwrap(), "-G", "Ninja"])
        .arg(format!("-DCMAKE_BUILD_TYPE={build_type}"));
    if let Some((cc, cxx)) = toolchain() {
        configure.arg(format!("-DCMAKE_C_COMPILER={}", cc.display()))
            .arg(format!("-DCMAKE_CXX_COMPILER={}", cxx.display()));
    }
    run(&mut configure);

    let jobs = env::var("NUM_JOBS").unwrap_or_else(|_| "4".to_string());
    run(Command::new("cmake").args(["--build", build_dir.to_str().unwrap(), "-j", &jobs]));

    println!("cargo:rustc-env=CXX661_PROGRAM_DIR={}", build_dir.join("bin").display());
    println!("cargo:rerun-if-changed=CMakeLists.txt");
    println!("cargo:rerun-if-changed=build/cmake");
    println!("cargo:rerun-if-changed=projects");
    println!("cargo:rerun-if-env-changed=CXX661_GCC_ROOT");
}
