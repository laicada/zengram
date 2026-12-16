fn main() {
    tdlib_rs::build::check_features();
    tdlib_rs::build::set_rerun_if();
    // Picks the build strategy from the enabled tdlib-rs feature
    // (download-tdlib, local-tdlib, pkg-config or docs).
    tdlib_rs::build::build(None);
}
