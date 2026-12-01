# Plan

1. [done] Reading the original toolkit: structure, docs, configs, samples — Sources read with the person's permission
2. [done] Bringing the ARINC 661 specification into the project — ARINC 661 Part 1 Supplement 8 and ARINC 661-5 PDFs are in app/docs
3. [done] Comparing the C++ port with the original and listing the gaps — Widget catalogue regenerated from the reference definitions; protocol, loader and configuration follow the standard
4. [done] Closing the gaps: config, Definition Files, protocol, widget set — Core 15 tests, network 2 tests, renderer with the real widget set, .properties configuration
5. [done] Aligning the three windows with the original layout — Server console + display windows, client tree/message/element panels, editor tabs; grey Swing-like default look
6. [done] Rebuilding with gcc-15, testing, screenshots and the rebuild check — ctest 2/2, cargo build, screenshots of the three programs (off-screen rendering), rebuild_check passed
