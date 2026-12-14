fn main() {
    let qt = pkg_config::Config::new()
        .atleast_version("6.4")
        .cargo_metadata(false)
        .probe("Qt6Widgets")
        .expect("JQt requires Qt 6 development headers and pkg-config (Debian/Ubuntu: qt6-base-dev pkg-config g++)");
    println!("cargo:rerun-if-changed=qt/host.cpp");
    println!("cargo:rerun-if-changed=qt/host.hpp");
    println!("cargo:rerun-if-changed=qt/abi.cpp");
    cc::Build::new().cpp(true).std("c++17")
        .includes(qt.include_paths).file("qt/host.cpp").file("qt/abi.cpp").compile("jqt_host");
    for path in qt.link_paths {
        println!("cargo:rustc-link-search=native={}", path.display());
        // Also resolve indirect Qt dependencies when testing against relocatable SDKs on Linux.
        if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("linux") {
            println!("cargo:rustc-link-arg=-Wl,-rpath-link,{}", path.display());
        }
    }
    for lib in qt.libs {
        println!("cargo:rustc-link-lib={lib}");
    }
}
