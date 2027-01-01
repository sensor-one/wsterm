fn main() {
    #[cfg(target_os = "windows")]
    {
        println!("cargo:rerun-if-changed=fosterm.manifest");
        println!("cargo:rustc-link-arg-bin=fosterm=/MANIFEST:EMBED");
        println!(
            "cargo:rustc-link-arg-bin=fosterm=/MANIFESTINPUT:{}",
            std::path::Path::new("fosterm.manifest")
                .canonicalize()
                .expect("fosterm.manifest must exist")
                .display()
        );
    }
}
