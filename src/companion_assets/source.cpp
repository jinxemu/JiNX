// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdio>
#include <system_error>

#include "companion_assets/source.h"

namespace CompanionAssets {

std::optional<std::vector<u8>> ReadHostFile(const std::filesystem::path& path) {
    std::FILE* file = std::fopen(path.string().c_str(), "rb");
    if (file == nullptr) {
        return std::nullopt;
    }
    std::vector<u8> data;
    if (std::fseek(file, 0, SEEK_END) == 0) {
        const long size = std::ftell(file);
        if (size > 0) {
            data.resize(static_cast<std::size_t>(size));
        }
        std::fseek(file, 0, SEEK_SET);
    }
    const std::size_t got = data.empty() ? 0 : std::fread(data.data(), 1, data.size(), file);
    const bool ok = got == data.size() && std::ferror(file) == 0;
    std::fclose(file);
    if (!ok) {
        return std::nullopt;
    }
    return data;
}

DirectorySource::DirectorySource(std::filesystem::path root_) : root{std::move(root_)} {}

std::filesystem::path DirectorySource::PathOf(std::string_view romfs_path) const {
    std::filesystem::path path = root;
    std::size_t start = 0;
    while (start <= romfs_path.size()) {
        const std::size_t slash = romfs_path.find('/', start);
        const auto part = romfs_path.substr(start, slash == std::string_view::npos
                                                       ? std::string_view::npos
                                                       : slash - start);
        if (!part.empty() && part != "." && part != "..") {
            path /= std::string{part};
        }
        if (slash == std::string_view::npos) {
            break;
        }
        start = slash + 1;
    }
    return path;
}

std::optional<std::vector<u8>> DirectorySource::Read(std::string_view romfs_path) {
    std::error_code ec;
    const auto path = PathOf(romfs_path);
    if (!std::filesystem::is_regular_file(path, ec)) {
        return std::nullopt;
    }
    return ReadHostFile(path);
}

std::vector<std::string> DirectorySource::List(std::string_view romfs_dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it{PathOf(romfs_dir), ec}, end; !ec && it != end;
         it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            out.push_back(it->path().filename().string());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool DirectorySource::Exists(std::string_view romfs_path) {
    std::error_code ec;
    return std::filesystem::exists(PathOf(romfs_path), ec);
}

} // namespace CompanionAssets
