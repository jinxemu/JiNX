// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "common/fs/jinx_migration.h"

namespace fs = std::filesystem;
namespace JM = Common::FS::JinxMigration;

namespace {

fs::path TempRoot(const char* name) {
    static int counter = 0;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() /
                   ("jm-test-" + std::string{name} + "-" + std::to_string(stamp) + "-" +
                    std::to_string(counter++));
    fs::remove_all(dir);
    fs::create_directories(dir);
    return fs::canonical(dir); // macOS: /var is a link to /private/var
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << text;
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

struct Homes {
    fs::path root, data, config, cache;
    explicit Homes(const char* name)
        : root{TempRoot(name)}, data{root / "share"}, config{root / "config"},
          cache{root / "cache"} {
        fs::create_directories(data);
        fs::create_directories(config);
        fs::create_directories(cache);
    }
    ~Homes() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    std::vector<std::string> Run() const {
        return JM::Run(data, config, cache);
    }
};

} // namespace

TEST_CASE("JinxMigration: the old folders move to the JiNX names", "[jinx_migration]") {
    const Homes h{"move"};
    Write(h.data / "edinx" / "nand" / "system" / "save.bin", "save");
    Write(h.data / "edinx" / "log" / "edinx-touch.txt", "log");
    Write(h.data / "edinx" / "log" / "edinx-touch.txt.old", "older log");
    Write(h.data / "edinx" / "steam-shortcuts" / "12345.json", "{}");
    fs::create_directory_symlink(h.root / "elsewhere", h.data / "edinx" / "sdmc");
    Write(h.config / "edinx" / "edinx-touch.ini", "[library]\nview=grid\n");
    Write(h.config / "edinx" / "qt-config.ini",
          "nand_directory=" + (h.data / "edinx" / "nand").string() + "/\n" +
              "dump_directory=" + (h.data / "edinx").string() + "\n" +
              "other=" + (h.data / "edinxish").string() + "\n");
    Write(h.cache / "edinx" / "edinx" / "qmlcache" / "a.qmlc", "qml");
    Write(h.cache / "edinx" / "shader" / "s.bin", "shader");

    const auto log = h.Run();
    CHECK_FALSE(log.empty());
    CHECK_FALSE(fs::exists(h.data / "edinx"));
    CHECK_FALSE(fs::exists(h.config / "edinx"));
    CHECK_FALSE(fs::exists(h.cache / "edinx"));
    CHECK(Read(h.data / "JiNX" / "nand" / "system" / "save.bin") == "save");
    CHECK(Read(h.data / "JiNX" / "steam-shortcuts" / "12345.json") == "{}");
    CHECK(fs::is_symlink(h.data / "JiNX" / "sdmc"));
    CHECK(Read(h.data / "JiNX" / "log" / "JiNX-ui.txt") == "log");
    CHECK(Read(h.data / "JiNX" / "log" / "JiNX-ui.txt.old") == "older log");
    CHECK_FALSE(fs::exists(h.data / "JiNX" / "log" / "edinx-touch.txt"));
    CHECK(Read(h.config / "JiNX" / "JiNX.ini") == "[library]\nview=grid\n");
    CHECK_FALSE(fs::exists(h.config / "JiNX" / "edinx-touch.ini"));
    // Settings that named the old folders name the new ones; a longer name is left alone
    CHECK(Read(h.config / "JiNX" / "qt-config.ini") ==
          "nand_directory=" + (h.data / "JiNX" / "nand").string() + "/\n" +
              "dump_directory=" + (h.data / "JiNX").string() + "\n" +
              "other=" + (h.data / "edinxish").string() + "\n");
    CHECK(Read(h.cache / "JiNX" / "JiNX" / "qmlcache" / "a.qmlc") == "qml");
    CHECK(Read(h.cache / "JiNX" / "shader" / "s.bin") == "shader");

    // Once only
    CHECK(h.Run().empty());
}

TEST_CASE("JinxMigration: nothing to move, nothing made", "[jinx_migration]") {
    const Homes h{"none"};
    CHECK(h.Run().empty());
    CHECK_FALSE(fs::exists(h.data / "JiNX"));
    CHECK_FALSE(fs::exists(h.config / "JiNX"));
    CHECK_FALSE(fs::exists(h.cache / "JiNX"));
}

TEST_CASE("JinxMigration: a JiNX folder that exists already is never overwritten",
          "[jinx_migration]") {
    const Homes h{"both"};
    Write(h.data / "edinx" / "nand" / "old.bin", "old");
    Write(h.data / "edinx" / "steam-shortcuts" / "1.json", "state");
    Write(h.data / "JiNX" / "nand" / "new.bin", "new");
    Write(h.config / "edinx" / "edinx-touch.ini", "prefs");
    Write(h.config / "JiNX" / "qt-config.ini", "x=1\n");

    const auto log = h.Run();
    CHECK_FALSE(log.empty());
    // The old data folder stays; only its Steam shortcuts state and the preferences move
    CHECK(Read(h.data / "edinx" / "nand" / "old.bin") == "old");
    CHECK_FALSE(fs::exists(h.data / "JiNX" / "nand" / "old.bin"));
    CHECK(Read(h.data / "JiNX" / "steam-shortcuts" / "1.json") == "state");
    CHECK_FALSE(fs::exists(h.data / "edinx" / "steam-shortcuts"));
    CHECK(Read(h.config / "JiNX" / "JiNX.ini") == "prefs");
    CHECK(Read(h.config / "JiNX" / "qt-config.ini") == "x=1\n");
}

TEST_CASE("JinxMigration: a move file by file leaves no second copy and goes on after a stop",
          "[jinx_migration]") {
    const Homes h{"files"};
    Write(h.root / "from" / "a" / "1.bin", "one");
    Write(h.root / "from" / "b.bin", "two");
    fs::create_symlink("b.bin", h.root / "from" / "link");
    std::string error;
    REQUIRE(JM::MoveByFiles(h.root / "from", h.root / "to", error));
    CHECK(error.empty());
    CHECK_FALSE(fs::exists(h.root / "from"));
    CHECK(Read(h.root / "to" / "a" / "1.bin") == "one");
    CHECK(fs::read_symlink(h.root / "to" / "link") == "b.bin");

    // A move to another filesystem that stopped half way: part already in JiNX.moving
    Write(h.data / "edinx" / "keys" / "k.txt", "k");
    Write(h.data / "edinx" / "nand" / "n.bin", "n");
    Write(h.data / "JiNX.moving" / "keys" / "k.txt", "k");
    fs::remove_all(h.data / "edinx" / "keys");
    const auto log = h.Run();
    CHECK_FALSE(log.empty());
    CHECK_FALSE(fs::exists(h.data / "edinx"));
    CHECK_FALSE(fs::exists(h.data / "JiNX.moving"));
    CHECK(Read(h.data / "JiNX" / "keys" / "k.txt") == "k");
    CHECK(Read(h.data / "JiNX" / "nand" / "n.bin") == "n");
}

TEST_CASE("JinxMigration: a symlinked old folder is moved as the link", "[jinx_migration]") {
    const Homes h{"link"};
    Write(h.root / "sdcard" / "edinx-data" / "nand" / "n.bin", "n");
    fs::create_directory_symlink(h.root / "sdcard" / "edinx-data", h.data / "edinx");
    CHECK_FALSE(h.Run().empty());
    CHECK(fs::is_symlink(h.data / "JiNX"));
    CHECK(Read(h.data / "JiNX" / "nand" / "n.bin") == "n");
    CHECK(fs::exists(h.root / "sdcard" / "edinx-data" / "nand" / "n.bin"));
}
