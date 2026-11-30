# Brief

**Question:** Port of the person's own open-source ARINC 661 toolkit (j661fx 1.8.3b4: CDS server, UA test client, DF editor) as a C++23/C17 monorepo with wxWidgets 3.3.4, OpenGL 3.3 core via reentrant glad (MX), cpm/CMake and gcc-15, cross-platform (Linux + Win32). A first clean-room version exists in app/; this turn aligns it with the now-authorized original sources and adds the ARINC 661 specification PDFs.

**Purpose:** own_or_authorized: the person owns/uses the open-source project and on 2026-11-30 explicitly allowed studying the original sources and documentation ('это не проприетарное ПО, полный исходный код открыт... Ты можешь свободно изучать оригинальный исходный код проекта и документацию. Всё, что есть в директории j661fx') and asked to copy the ARINC 661 PDFs from ~/workspace/sukhoi/skif/skif-arinc-661 into the project as a trusted source.

**Targets:**
- ~/toolchains/j661fx/1.8.3b4 (sources: j661, freewindowing, wiki) - readable with the person's permission
- ~/toolchains/j661fx/bin/distrib (binary distribution 1.8.1b2: config, sampleFiles, jars) - readable
- ~/toolchains/j661fx/docs (javadoc) - readable
- ~/workspace/sukhoi/skif/skif-arinc-661 (ARINC 661 spec + docs site) - copy PDFs into app/
- ~/.local/bin/j661-server, j661-client, j661-editor (launch shims)
- ~/toolchains/gcc-15.1.0-x86_64, cpm pantry

**Constraints:**
- Only write inside app/; everything else in the workspace and the originals are read-only
- Use exactly the requested stack: C++23/C17, gcc-15, cpm, CMake (root CMakeLists includes build/cmake/main.cmake), wxWidgets 3.3.4, glad MX (gl:core=3.3), Boost, tomlplusplus, pugixml; GUI-free business logic library
- Original sources may be read and used as the reference (person's explicit permission); the port is new C++ code, not a copy of Java text
- No dev servers; every executable supports --screenshot <png> without taking focus
- Build must keep working with cargo build (Craft Anything bridge) and rebuild_check

**Done when:** app/ builds with gcc-15 via cpm/CMake; the C++ port reads the original .properties configs and DF XML files, speaks the original protocol layout, and the three programs (server, client, editor) follow the original's structure; ARINC 661 PDFs are inside app/; screenshots non-blank; rebuild_check passes what it can compare
